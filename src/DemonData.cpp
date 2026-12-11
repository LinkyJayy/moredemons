#include "DemonData.hpp"

#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <cmath>

using namespace geode::prelude;

namespace {
    // GJGameLevel::m_demonDifficulty values
    constexpr int DEMON_EASY = 3;
    constexpr int DEMON_EXTREME = 6;

    constexpr int ULTIMATE_MAX_POSITION = 150;
    constexpr int SUPREME_MAX_POSITION = 250;
    constexpr int CHAOTIC_MAX_POSITION = 300;

    constexpr auto AREDL_URL = "https://api.aredl.net/v2/api/aredl/levels";
    constexpr auto GDDL_URL = "https://gdladder.com/api/levels/{}";

    // ---- AREDL ----
    enum class LoadState { NotStarted, Loading, Loaded, Failed };

    LoadState g_aredlState = LoadState::NotStarted;
    // level ID -> list position, only for levels in the top CHAOTIC_MAX_POSITION
    std::unordered_map<int, int> g_aredlPositions;
    std::vector<std::function<void()>> g_aredlWaiters;

    // ---- GDDL ----
    // level ID -> rounded tier (0 when the level has no rating)
    std::unordered_map<int, int> g_gddlTiers;
    std::unordered_map<int, std::vector<std::function<void()>>> g_gddlWaiters;

    bool settingOn(char const* key) {
        return Mod::get()->getSettingValue<bool>(key);
    }

    bool isEasyDemon(GJGameLevel* level) {
        return level->m_demon.value() > 0 && level->m_demonDifficulty == DEMON_EASY;
    }

    bool isExtremeDemon(GJGameLevel* level) {
        return level->m_demon.value() > 0 && level->m_demonDifficulty == DEMON_EXTREME;
    }

    bool isEligible(GJGameLevel* level) {
        if (!level) return false;
        // Both lists only rank classic (non-platformer) online levels.
        if (level->m_levelID.value() <= 0 || level->isPlatformer()) return false;
        return isEasyDemon(level) || isExtremeDemon(level);
    }

    void loadCachedAREDL() {
        auto cached = Mod::get()->getSavedValue<matjson::Value>("aredl-cache");
        if (!cached.isObject()) return;
        for (auto& value : cached) {
            auto key = value.getKey();
            if (!key) continue;
            auto id = numFromString<int>(*key);
            auto pos = value.asInt();
            if (id && pos) g_aredlPositions[id.unwrap()] = static_cast<int>(pos.unwrap());
        }
    }

    void saveCachedAREDL() {
        auto obj = matjson::Value::object();
        for (auto& [id, pos] : g_aredlPositions) {
            obj[fmt::to_string(id)] = pos;
        }
        Mod::get()->setSavedValue("aredl-cache", obj);
    }

    void finishAREDL(LoadState state) {
        g_aredlState = state;
        auto waiters = std::move(g_aredlWaiters);
        g_aredlWaiters.clear();
        for (auto& waiter : waiters) waiter();
    }

    void onAREDLResponse(web::WebResponse res) {
        if (!res.ok()) {
            log::warn("Failed to download the AREDL (HTTP {}), using cached data", res.code());
            return finishAREDL(LoadState::Failed);
        }

        auto json = res.json();
        if (!json || !json.unwrap().isArray()) {
            log::warn("Unexpected AREDL response, using cached data");
            return finishAREDL(LoadState::Failed);
        }

        std::unordered_map<int, int> positions;
        for (auto& entry : json.unwrap()) {
            // legacy levels are no longer on the main list
            if (auto legacy = entry.get<bool>("legacy"); legacy && legacy.unwrap()) continue;
            if (auto status = entry.get<std::string>("status"); status && status.unwrap() == "Legacy") continue;

            auto id = entry.get<int>("level_id");
            auto pos = entry.get<int>("position");
            if (!id || !pos) continue;

            int position = pos.unwrap();
            if (position < 1 || position > CHAOTIC_MAX_POSITION) continue;

            // a level can appear twice (solo and 2-player); keep its best position
            auto [it, inserted] = positions.try_emplace(id.unwrap(), position);
            if (!inserted) it->second = std::min(it->second, position);
        }

        g_aredlPositions = std::move(positions);
        saveCachedAREDL();
        log::info("Loaded {} AREDL top {} levels", g_aredlPositions.size(), CHAOTIC_MAX_POSITION);
        finishAREDL(LoadState::Loaded);
    }

    int tierFromGDDL(matjson::Value const& json) {
        // "Rating" is the community rating (a decimal, the tier is that value rounded).
        // Levels without enough ratings have it set to null and only have "DefaultRating".
        if (auto rating = json.get<double>("Rating")) {
            return static_cast<int>(std::lround(rating.unwrap()));
        }
        if (auto rating = json.get<double>("DefaultRating")) {
            return static_cast<int>(std::lround(rating.unwrap()));
        }
        return 0;
    }

    void onGDDLResponse(int levelID, web::WebResponse res) {
        if (res.ok()) {
            auto json = res.json();
            g_gddlTiers[levelID] = json ? tierFromGDDL(json.unwrap()) : 0;
            log::debug("GDDL tier of level {}: {}", levelID, g_gddlTiers[levelID]);
        }
        else if (res.code() == 404) {
            // not on the GDDL
            g_gddlTiers[levelID] = 0;
        }
        else {
            // Don't remember failures, so the next time the level is shown it is tried again.
            log::warn("Failed to get GDDL rating of level {} (HTTP {})", levelID, res.code());
        }

        auto it = g_gddlWaiters.find(levelID);
        if (it == g_gddlWaiters.end()) return;
        auto waiters = std::move(it->second);
        g_gddlWaiters.erase(it);
        for (auto& waiter : waiters) waiter();
    }

    std::string userAgent() {
        return fmt::format(
            "{}/{}; Geometry Dash/{}; Geode/{}; {}",
            Mod::get()->getID(), Mod::get()->getVersion().toVString(),
            GEODE_GD_VERSION_STRING, Loader::get()->getVersion().toVString(), GEODE_PLATFORM_NAME
        );
    }

    void requestGDDL(int levelID, std::function<void()> done) {
        auto& waiters = g_gddlWaiters[levelID];
        waiters.push_back(std::move(done));
        if (waiters.size() > 1) return; // request already in flight

        auto req = web::WebRequest();
        req.header("User-Agent", userAgent());
        req.timeout(asp::Duration::fromSecs(15));
        async::spawn(
            req.get(fmt::format(GDDL_URL, levelID)),
            [levelID](web::WebResponse res) { onGDDLResponse(levelID, std::move(res)); }
        );
    }

    char const* scaleSetting(MoreDemonTier tier) {
        switch (tier) {
            case MoreDemonTier::Simple: return "simple-scale";
            case MoreDemonTier::Chaotic: return "chaotic-scale";
            case MoreDemonTier::Supreme: return "supreme-scale";
            case MoreDemonTier::Ultimate: return "ultimate-scale";
            default: return nullptr;
        }
    }

    std::string spriteName(MoreDemonTier tier) {
        bool fullName = Mod::get()->getSettingValue<std::string>("icon-style") != "Demon";
        char const* base = "";
        switch (tier) {
            case MoreDemonTier::Simple: base = "simpleDemon"; break;
            case MoreDemonTier::Chaotic: base = "chaoticDemon"; break;
            case MoreDemonTier::Supreme: base = "supremeDemon"; break;
            case MoreDemonTier::Ultimate: base = "ultimateDemon"; break;
            default: return "";
        }
        return fmt::format("{}/{}{}.png", Mod::get()->getID(), base, fullName ? "Text" : "SmallText");
    }
}

void more_demons::loadAREDL() {
    if (g_aredlState != LoadState::NotStarted) return;
    g_aredlState = LoadState::Loading;
    loadCachedAREDL();

    async::spawn(
        web::WebRequest().timeout(asp::Duration::fromSecs(30)).get(AREDL_URL),
        [](web::WebResponse res) { onAREDLResponse(std::move(res)); }
    );
}

std::optional<MoreDemonTier> more_demons::getTier(GJGameLevel* level) {
    if (!isEligible(level)) return MoreDemonTier::None;
    int levelID = level->m_levelID.value();

    if (isExtremeDemon(level)) {
        // Before the fresh list arrives, the cached list is good enough to show something.
        if (g_aredlState == LoadState::Loading && g_aredlPositions.empty()) return std::nullopt;

        auto it = g_aredlPositions.find(levelID);
        if (it == g_aredlPositions.end()) return MoreDemonTier::None;
        int pos = it->second;
        if (pos <= ULTIMATE_MAX_POSITION && settingOn("enable-ultimate")) return MoreDemonTier::Ultimate;
        if (pos <= SUPREME_MAX_POSITION && settingOn("enable-supreme")) return MoreDemonTier::Supreme;
        if (pos <= CHAOTIC_MAX_POSITION && settingOn("enable-chaotic")) return MoreDemonTier::Chaotic;
        return MoreDemonTier::None;
    }

    // easy demon
    if (!settingOn("enable-simple")) return MoreDemonTier::None;
    auto it = g_gddlTiers.find(levelID);
    if (it == g_gddlTiers.end()) return std::nullopt;
    return it->second == 1 ? MoreDemonTier::Simple : MoreDemonTier::None;
}

void more_demons::requestTier(GJGameLevel* level, std::function<void(MoreDemonTier)> callback) {
    if (auto tier = getTier(level)) {
        // Cached AREDL data may be stale; refresh the icon once the new list arrives.
        if (g_aredlState == LoadState::Loading && isEligible(level) && isExtremeDemon(level)) {
            g_aredlWaiters.push_back([level = Ref(level), callback] {
                callback(getTier(level).value_or(MoreDemonTier::None));
            });
        }
        return callback(*tier);
    }

    auto resolve = [level = Ref(level), callback = std::move(callback)] {
        callback(getTier(level).value_or(MoreDemonTier::None));
    };

    if (isExtremeDemon(level)) {
        loadAREDL();
        g_aredlWaiters.push_back(std::move(resolve));
    }
    else {
        requestGDDL(level->m_levelID.value(), std::move(resolve));
    }
}

void more_demons::applyTier(GJDifficultySprite* sprite, MoreDemonTier tier) {
    if (!sprite) return;

    if (auto old = sprite->getChildByID("icon"_spr)) old->removeFromParent();

    if (tier == MoreDemonTier::None) {
        sprite->setOpacity(255);
        return;
    }

    auto icon = CCSprite::create(spriteName(tier).c_str());
    if (!icon) {
        sprite->setOpacity(255);
        return;
    }

    // Hide the original face but keep its children (e.g. the featured/epic glow) visible.
    sprite->setCascadeOpacityEnabled(false);
    sprite->setOpacity(0);

    // Fit the new icon inside the box of the original one.
    auto box = sprite->getContentSize();
    auto size = icon->getContentSize();
    float scale = 1.f;
    if (size.width > 0 && size.height > 0 && box.width > 0 && box.height > 0) {
        scale = std::min(box.width / size.width, box.height / size.height);
    }
    scale *= static_cast<float>(Mod::get()->getSettingValue<double>(scaleSetting(tier)));

    icon->setScale(scale);
    icon->setPosition(ccp(box.width / 2.f, box.height / 2.f));
    icon->setID("icon"_spr);
    sprite->addChild(icon, 1);
}

$on_mod(Loaded) {
    more_demons::loadAREDL();
}
