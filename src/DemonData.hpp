#pragma once

#include "Difficulties.hpp"
#include <functional>
#include <optional>

namespace more_demons {
    // Starts downloading the AREDL list (once per session).
    void loadAREDL();

    // Works out which difficulty (built-in or custom) this level has, downloading the
    // AREDL list or the level's GDDL tier first if needed. Calls `callback` on the main
    // thread with the difficulty, or std::nullopt if none applies. It may be called a
    // second time if a newer AREDL list arrives.
    void requestDifficulty(GJGameLevel* level, std::function<void(std::optional<Difficulty> const&)> callback);

    // Replaces (or restores) the face of a difficulty sprite.
    // `fullName` picks the icon labelled with the full name (level page) instead of
    // the one labelled "Demon" (level lists), like the game does for its own demons.
    void applyDifficulty(GJDifficultySprite* sprite, std::optional<Difficulty> const& difficulty, bool fullName);
}
