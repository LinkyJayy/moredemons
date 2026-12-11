#pragma once

#include <Geode/Geode.hpp>
#include <functional>

enum class MoreDemonTier {
    None,
    Simple,   // easy demon, GDDL tier 1
    Chaotic,  // extreme demon, AREDL top 300
    Supreme,  // extreme demon, AREDL top 250
    Ultimate, // extreme demon, AREDL top 150
};

namespace more_demons {
    // Starts downloading the AREDL list (once per session).
    void loadAREDL();

    // Returns the tier for this level if it is already known. Returns std::nullopt if the
    // answer depends on data that is still being downloaded.
    std::optional<MoreDemonTier> getTier(GJGameLevel* level);

    // Calls `callback` on the main thread once the tier of this level is known.
    // If it is already known, the callback is called immediately.
    void requestTier(GJGameLevel* level, std::function<void(MoreDemonTier)> callback);

    // Replaces (or restores) the face of a difficulty sprite for the given tier.
    // `fullName` picks the icon labelled with the full name (level page) instead of
    // the one labelled "Demon" (level lists), like the game does for its own demons.
    void applyTier(GJDifficultySprite* sprite, MoreDemonTier tier, bool fullName);
}
