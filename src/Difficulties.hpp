#pragma once

#include <Geode/Geode.hpp>
#include <Geode/utils/file.hpp>
#include <string>
#include <vector>

// Where a difficulty takes its condition from.
enum class DifficultySource {
    GDDL,  // GDDL tier between min and max
    AREDL, // AREDL placement between min and max
};

struct Difficulty {
    std::string name;
    DifficultySource source = DifficultySource::AREDL;
    int min = 1;
    int max = 1;
    bool enabled = true;

    // Only for the built-in difficulties: the GD demon difficulty the level must have
    // (GJGameLevel::m_demonDifficulty), or -1 for any demon.
    int demonDifficulty = -1;
    bool builtIn = false;

    // Built-in: a mod resource name or an absolute path chosen in the settings.
    // Custom: a file name inside customSpritesDir().
    std::string fullSprite;
    std::string smallSprite;
    float fullScale = 1.f;
    float smallScale = 1.f;

    // The sprite to load for the full-name (level page) or small "Demon" (level list) icon.
    // Falls back to the other variant when only one was chosen. Empty if none.
    std::string spritePath(bool fullName) const;
    float scale(bool fullName) const { return fullName ? fullScale : smallScale; }
    // e.g. "AREDL #1 - 150" or "GDDL Tier 1"
    std::string describe() const;

    matjson::Value toJson() const;
    static std::optional<Difficulty> fromJson(matjson::Value const& json);
};

namespace more_demons {
    // Built-in difficulties (with the user's settings applied) followed by the custom ones.
    std::vector<Difficulty> allDifficulties();

    // The user's own difficulties. Call saveCustomDifficulties() after changing them.
    std::vector<Difficulty>& customDifficulties();
    void saveCustomDifficulties();

    // Folder where sprites chosen for custom difficulties are copied to.
    asp::fs::Path customSpritesDir();
    // Copies an image into customSpritesDir() and returns its new file name.
    geode::Result<std::string> importSprite(asp::fs::Path const& source);
    // Deletes a sprite previously returned by importSprite (if no difficulty uses it anymore).
    void deleteUnusedSprite(std::string const& fileName);
}
