#include "DemonData.hpp"
#include "Difficulties.hpp"

#include <asp/fs.hpp>
#include <chrono>

#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <cmath>

using namespace geode::prelude;

namespace {
    // Height of the face's centre in the icon images, measured from the bottom (0) to the
    // top (1). Full-name icons are 246 px tall with the face centred 100 px from the top;
    // "Demon" icons are 190 px tall with the face centred 72 px from the top.
    constexpr float FULL_FACE_CENTER_Y = 1.f - 100.f / 246.f;
    constexpr float SMALL_FACE_CENTER_Y = 1.f - 72.f / 190.f;
    // Empty space below the name in the icon images: none in the full-name ones, 9 of 190 px
    // in the "Demon" ones.
    constexpr float FULL_BOTTOM_MARGIN = 0.f;
    constexpr float SMALL_BOTTOM_MARGIN = 9.f / 190.f;

    constexpr auto AREDL_URL = "https://api.aredl.net/v2/api/aredl/levels";
    constexpr auto GDDL_URL = "https://gdladder.com/api/levels/{}";

    // ---- AREDL ----
    enum class LoadState { NotStarted, Loading, Loaded, Failed };

    LoadState g_aredlState = LoadState::NotStarted;
    // level ID -> list position
    std::unordered_map<int, int> g_aredlPositions;
    std::vector<std::function<void()>> g_aredlWaiters;

    // ---- GDDL ----
    // level ID -> rounded tier (0 when the level has no rating)
    std::unordered_map<int, int> g_gddlTiers;
    std::unordered_map<int, std::vector<std::function<void()>>> g_gddlWaiters;
    // level ID -> when the last GDDL lookup failed; such levels count as unrated for a minute
    std::unordered_map<int, std::chrono::steady_clock::time_point> g_gddlFailures;
    constexpr auto GDDL_RETRY_AFTER = std::chrono::minutes(1);

    bool isEligible(GJGameLevel* level) {
        if (!level) return false;
        // Both lists only rank rated, classic (non-platformer) online demons.
        return level->m_levelID.value() > 0 && !level->isPlatformer() && level->m_demon.value() > 0;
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
            if (position < 1) continue;

            // a level can appear twice (solo and 2-player); keep its best position
            auto [it, inserted] = positions.try_emplace(id.unwrap(), position);
            if (!inserted) it->second = std::min(it->second, position);
        }

        g_aredlPositions = std::move(positions);
        saveCachedAREDL();
        log::info("Loaded {} AREDL levels", g_aredlPositions.size());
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
            g_gddlFailures.erase(levelID);
            log::debug("GDDL tier of level {}: {}", levelID, g_gddlTiers[levelID]);
        }
        else if (res.code() == 404) {
            // not on the GDDL
            g_gddlTiers[levelID] = 0;
        }
        else {
            // Don't remember the tier, so the lookup is tried again later.
            g_gddlFailures[levelID] = std::chrono::steady_clock::now();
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


namespace {
    struct Resolution {
        // true while data needed to decide is still being downloaded
        bool needsAREDL = false;
        bool needsGDDL = false;
        std::optional<Difficulty> match;

        bool pending() const { return needsAREDL || needsGDDL; }
    };

    bool appliesTo(Difficulty const& d, GJGameLevel* level) {
        if (!d.enabled) return false;
        if (d.demonDifficulty >= 0 && level->m_demonDifficulty != d.demonDifficulty) return false;
        return !d.spritePath(true).empty();
    }

    // Lower is better: custom difficulties beat built-in ones, AREDL beats GDDL,
    // then the narrowest range wins.
    std::tuple<int, int, int> priority(Difficulty const& d) {
        return { d.builtIn ? 1 : 0, d.source == DifficultySource::AREDL ? 0 : 1, d.max - d.min };
    }

    Resolution resolve(GJGameLevel* level) {
        Resolution ret;
        if (!isEligible(level)) return ret;
        int levelID = level->m_levelID.value();

        std::vector<Difficulty> candidates;
        for (auto& d : more_demons::allDifficulties()) {
            if (appliesTo(d, level)) candidates.push_back(std::move(d));
        }
        if (candidates.empty()) return ret;

        bool usesAREDL = false, usesGDDL = false;
        for (auto const& d : candidates) {
            (d.source == DifficultySource::AREDL ? usesAREDL : usesGDDL) = true;
        }

        std::optional<int> position;
        if (usesAREDL) {
            // Before the fresh list arrives, the cached list is good enough to show something.
            if (g_aredlState == LoadState::NotStarted ||
                (g_aredlState == LoadState::Loading && g_aredlPositions.empty())) {
                ret.needsAREDL = true;
            }
            else if (auto it = g_aredlPositions.find(levelID); it != g_aredlPositions.end()) {
                position = it->second;
            }
        }

        std::optional<int> tier;
        if (usesGDDL) {
            if (auto it = g_gddlTiers.find(levelID); it != g_gddlTiers.end()) {
                if (it->second > 0) tier = it->second;
            }
            else {
                auto failed = g_gddlFailures.find(levelID);
                bool recentlyFailed = failed != g_gddlFailures.end() &&
                    std::chrono::steady_clock::now() - failed->second < GDDL_RETRY_AFTER;
                if (!recentlyFailed) ret.needsGDDL = true;
            }
        }

        if (ret.pending()) return ret;

        for (auto& d : candidates) {
            auto value = d.source == DifficultySource::AREDL ? position : tier;
            if (!value || *value < d.min || *value > d.max) continue;
            if (!ret.match || priority(d) < priority(*ret.match)) ret.match = std::move(d);
        }
        return ret;
    }
}

void more_demons::requestDifficulty(GJGameLevel* level, std::function<void(std::optional<Difficulty> const&)> callback) {
    auto res = resolve(level);

    if (res.needsAREDL) {
        loadAREDL();
        g_aredlWaiters.push_back([level = Ref(level), callback = std::move(callback)] {
            requestDifficulty(level, callback);
        });
        return;
    }
    if (res.needsGDDL) {
        requestGDDL(level->m_levelID.value(), [level = Ref(level), callback = std::move(callback)] {
            requestDifficulty(level, callback);
        });
        return;
    }

    // The answer came from the cached AREDL list; check again once the fresh one arrives.
    if (g_aredlState == LoadState::Loading && isEligible(level)) {
        g_aredlWaiters.push_back([level = Ref(level), callback] {
            callback(resolve(level).match);
        });
    }
    callback(res.match);
}

namespace {
    constexpr auto MORE_DIFFICULTIES_ICON = "uproxide.more_difficulties/more-difficulties-spr";

    // The More Difficulties mod puts its own icon next to the game's icon and hides the
    // game's one. Hide (or show again) that icon too, so the two don't overlap.
    void setOtherModIconsVisible(GJDifficultySprite* sprite, bool visible) {
        auto parent = sprite->getParent();
        if (!parent) return;
        if (auto other = parent->getChildByID(MORE_DIFFICULTIES_ICON)) {
            other->setVisible(visible);
        }
    }

    // The size the icons are fitted to: the game's Extreme Demon icon. The icons are drawn
    // on the same layout as the game's demon icons, so fitting them to it puts the face
    // where the game's face (and the featured/epic glow) is. The current icon isn't used
    // because the game's icons have different sizes (Easy Demon's is smaller).
    CCSize referenceSize(GJDifficultySprite* sprite, bool fullName) {
        auto frameName = GJDifficultySprite::getDifficultyFrame(
            10, fullName ? GJDifficultyName::Long : GJDifficultyName::Short
        );
        if (auto frame = CCSpriteFrameCache::sharedSpriteFrameCache()->spriteFrameByName(frameName.c_str())) {
            return frame->getOriginalSize();
        }
        return sprite->getContentSize();
    }
}

void more_demons::applyDifficulty(GJDifficultySprite* sprite, std::optional<Difficulty> const& difficulty, bool fullName) {
    if (!sprite) return;

    bool hadIcon = false;
    if (auto old = sprite->getChildByID("icon"_spr)) {
        old->removeFromParent();
        hadIcon = true;
    }

    // The game's icon as it was before this mod blanked it. Remember it while it is still
    // showing; if the game has changed it since (it does when a level finishes loading),
    // remember the new one.
    auto vanilla = static_cast<CCSpriteFrame*>(sprite->getUserObject("vanilla-frame"_spr));
    if (auto current = sprite->displayFrame(); current && current->getRect().size.width > 0) {
        vanilla = current;
        sprite->setUserObject("vanilla-frame"_spr, current);
    }

    // Put back what was there before this mod changed it. If this mod never changed it,
    // leave it alone (another mod may have hidden the game's icon on purpose).
    auto restore = [&] {
        if (!hadIcon) return;
        if (vanilla) sprite->setDisplayFrame(vanilla);
        setOtherModIconsVisible(sprite, true);
    };
    if (!difficulty) return restore();

    auto path = difficulty->spritePath(fullName);
    if (path.empty()) return restore();
    // Images chosen by the user are absolute paths; skip ones that were deleted.
    if (asp::fs::Path file(path); file.isAbsolute() && !asp::fs::exists(file)) return restore();

    auto icon = CCSprite::create(path.c_str());
    if (!icon) return restore();

    auto box = sprite->getContentSize();

    // Where the game's icon actually draws something (its images have empty space around
    // them, especially below the name).
    CCSize visibleSize = box;
    CCPoint visibleOffset = CCPointZero;
    if (vanilla) {
        visibleSize = vanilla->getRect().size;
        visibleOffset = vanilla->getOffset();
    }
    float visibleBottom = box.height / 2.f + visibleOffset.y - visibleSize.height / 2.f;
    float visibleCenterX = box.width / 2.f + visibleOffset.x;

    // Blank out the game's icon. This keeps its size and its children (the featured/epic
    // glow), and unlike making it transparent, nothing (e.g. a fade-in) can bring it back.
    sprite->setTextureRect(CCRectZero, false, box);
    setOtherModIconsVisible(sprite, false);

    // Same size as the game's Extreme Demon icon (see referenceSize).
    auto ref = referenceSize(sprite, fullName);
    auto size = icon->getContentSize();
    float fit = 1.f;
    if (size.width > 0 && size.height > 0 && ref.width > 0 && ref.height > 0) {
        fit = std::min(ref.width / size.width, ref.height / size.height);
    }
    float iconHeight = size.height * fit;

    // Put the bottom of the name where the game's name ends, so the face lands where the
    // game's face is. The icon is scaled around the face's centre, so a bigger or smaller
    // icon stays centred in the featured/epic glow.
    float faceY = fullName ? FULL_FACE_CENTER_Y : SMALL_FACE_CENTER_Y;
    float bottomMargin = fullName ? FULL_BOTTOM_MARGIN : SMALL_BOTTOM_MARGIN;
    float pivotY = visibleBottom + (faceY - bottomMargin) * iconHeight;

    icon->setAnchorPoint({ .5f, faceY });
    icon->setPosition(ccp(visibleCenterX, pivotY));
    icon->setScale(fit * difficulty->scale(fullName));
    icon->setID("icon"_spr);
    sprite->addChild(icon, 1);
}

$on_mod(Loaded) {
    // Up to v1.3.0, icons were stretched to the size of the game's current icon, which made
    // Simple Demon too small, so its scales defaulted to 1.4 and 1.1. Icons are now sized
    // like the other demons, so those old defaults would make it too big: reset them once.
    auto mod = Mod::get();
    if (!mod->getSavedValue<bool>("icon-size-fix-applied")) {
        if (std::abs(mod->getSettingValue<double>("simple-full-scale") - 1.4) < 0.001) {
            mod->setSettingValue<double>("simple-full-scale", 1.0);
        }
        if (std::abs(mod->getSettingValue<double>("simple-small-scale") - 1.1) < 0.001) {
            mod->setSettingValue<double>("simple-small-scale", 1.0);
        }
        mod->setSavedValue("icon-size-fix-applied", true);
    }

    more_demons::loadAREDL();
}
