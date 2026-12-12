#include "Difficulties.hpp"

#include <asp/fs.hpp>
#include <chrono>
#include <random>

using namespace geode::prelude;

namespace {
    // GJGameLevel::m_demonDifficulty values
    constexpr int DEMON_EASY = 3;
    constexpr int DEMON_EXTREME = 6;

    struct BuiltIn {
        char const* key; // settings prefix and sprite prefix
        char const* name;
        DifficultySource source;
        int min, max;
        int demonDifficulty;
    };

    constexpr BuiltIn BUILT_INS[] = {
        { "simple", "Simple Demon", DifficultySource::GDDL, 1, 1, DEMON_EASY },
        { "chaotic", "Chaotic Demon", DifficultySource::AREDL, 1, 300, DEMON_EXTREME },
        { "supreme", "Supreme Demon", DifficultySource::AREDL, 1, 250, DEMON_EXTREME },
        { "ultimate", "Ultimate Demon", DifficultySource::AREDL, 1, 150, DEMON_EXTREME },
    };

    // A sprite picked in the mod settings, or the built-in one if none was picked
    // (or the picked file is gone).
    std::string builtInSprite(BuiltIn const& b, bool fullName) {
        auto key = fmt::format("{}-{}-sprite", b.key, fullName ? "full" : "small");
        auto custom = Mod::get()->getSettingValue<asp::fs::Path>(key);
        if (!custom.empty() && asp::fs::exists(custom)) {
            return custom.string();
        }
        return fmt::format("{}/{}Demon{}.png", Mod::get()->getID(), b.key, fullName ? "Text" : "SmallText");
    }

    bool g_customLoaded = false;
    std::vector<Difficulty> g_custom;
}

std::string Difficulty::spritePath(bool fullName) const {
    auto const& preferred = fullName ? fullSprite : smallSprite;
    auto const& other = fullName ? smallSprite : fullSprite;
    auto const& chosen = preferred.empty() ? other : preferred;
    if (chosen.empty()) return "";
    if (builtIn) return chosen;
    return (more_demons::customSpritesDir() / chosen).string();
}

std::string Difficulty::describe() const {
    auto list = source == DifficultySource::GDDL ? "GDDL Tier" : "AREDL #";
    if (min == max) return fmt::format("{}{}{}", list, source == DifficultySource::GDDL ? " " : "", min);
    return fmt::format("{}{}{} - {}", list, source == DifficultySource::GDDL ? " " : "", min, max);
}

matjson::Value Difficulty::toJson() const {
    auto obj = matjson::Value::object();
    obj["name"] = name;
    obj["source"] = source == DifficultySource::GDDL ? "gddl" : "aredl";
    obj["min"] = min;
    obj["max"] = max;
    obj["enabled"] = enabled;
    obj["full-sprite"] = fullSprite;
    obj["small-sprite"] = smallSprite;
    obj["full-scale"] = fullScale;
    obj["small-scale"] = smallScale;
    return obj;
}

std::optional<Difficulty> Difficulty::fromJson(matjson::Value const& json) {
    if (!json.isObject()) return std::nullopt;
    Difficulty d;
    d.name = json.get<std::string>("name").unwrapOr("Custom Demon");
    d.source = json.get<std::string>("source").unwrapOr("aredl") == "gddl" ? DifficultySource::GDDL : DifficultySource::AREDL;
    d.min = json.get<int>("min").unwrapOr(1);
    d.max = json.get<int>("max").unwrapOr(d.min);
    d.enabled = json.get<bool>("enabled").unwrapOr(true);
    d.fullSprite = json.get<std::string>("full-sprite").unwrapOr("");
    d.smallSprite = json.get<std::string>("small-sprite").unwrapOr("");
    d.fullScale = static_cast<float>(json.get<double>("full-scale").unwrapOr(1.0));
    d.smallScale = static_cast<float>(json.get<double>("small-scale").unwrapOr(1.0));
    return d;
}

std::vector<Difficulty> more_demons::allDifficulties() {
    std::vector<Difficulty> ret;
    for (auto const& b : BUILT_INS) {
        Difficulty d;
        d.name = b.name;
        d.source = b.source;
        d.min = b.min;
        d.max = b.max;
        d.demonDifficulty = b.demonDifficulty;
        d.builtIn = true;
        d.enabled = Mod::get()->getSettingValue<bool>(fmt::format("enable-{}", b.key));
        d.fullSprite = builtInSprite(b, true);
        d.smallSprite = builtInSprite(b, false);
        d.fullScale = static_cast<float>(Mod::get()->getSettingValue<double>(fmt::format("{}-full-scale", b.key)));
        d.smallScale = static_cast<float>(Mod::get()->getSettingValue<double>(fmt::format("{}-small-scale", b.key)));
        ret.push_back(std::move(d));
    }
    for (auto const& d : customDifficulties()) {
        ret.push_back(d);
    }
    return ret;
}

std::vector<Difficulty>& more_demons::customDifficulties() {
    if (!g_customLoaded) {
        g_customLoaded = true;
        auto saved = Mod::get()->getSavedValue<matjson::Value>("custom-difficulties");
        if (saved.isArray()) {
            for (auto const& item : saved) {
                if (auto d = Difficulty::fromJson(item)) g_custom.push_back(std::move(*d));
            }
        }
    }
    return g_custom;
}

void more_demons::saveCustomDifficulties() {
    std::vector<matjson::Value> arr;
    for (auto const& d : customDifficulties()) arr.push_back(d.toJson());
    Mod::get()->setSavedValue("custom-difficulties", matjson::Value(arr));
}

asp::fs::Path more_demons::customSpritesDir() {
    return Mod::get()->getSaveDir() / "sprites";
}

Result<std::string> more_demons::importSprite(asp::fs::Path const& source) {
    auto dir = customSpritesDir();
    if (auto res = file::createDirectoryAll(dir); !res) {
        return Err("Could not create the sprites folder");
    }

    auto data = file::readBinary(source);
    if (!data) return Err("Could not read the chosen file");

    // A new name every time, so the game doesn't reuse an old image it has cached.
    static std::mt19937 rng(std::random_device{}());
    auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
    auto name = fmt::format("{}-{}.png", stamp, rng() % 100000);

    if (auto res = file::writeBinary(dir / name, data.unwrap()); !res) {
        return Err("Could not copy the chosen file");
    }
    return Ok(name);
}

void more_demons::deleteUnusedSprite(std::string const& fileName) {
    if (fileName.empty()) return;
    for (auto const& d : customDifficulties()) {
        if (d.fullSprite == fileName || d.smallSprite == fileName) return;
    }
    (void) asp::fs::removeFile(customSpritesDir() / fileName);
}
