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

void more_demons::applyDifficulty(GJDifficultySprite* sprite, std::optional<Difficulty> const& difficulty, bool fullName) {
    if (!sprite) return;

    if (auto old = sprite->getChildByID("icon"_spr)) old->removeFromParent();

    auto restore = [&] { sprite->setOpacity(255); };
    if (!difficulty) return restore();

    auto path = difficulty->spritePath(fullName);
    if (path.empty()) return restore();
    // Images chosen by the user are absolute paths; skip ones that were deleted.
    if (asp::fs::Path file(path); file.isAbsolute() && !asp::fs::exists(file)) return restore();

    auto icon = CCSprite::create(path.c_str());
    if (!icon) return restore();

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
    scale *= difficulty->scale(fullName);

    icon->setScale(scale);
    icon->setPosition(ccp(box.width / 2.f, box.height / 2.f));
    icon->setID("icon"_spr);
    sprite->addChild(icon, 1);
}

$on_mod(Loaded) {
    more_demons::loadAREDL();
}
