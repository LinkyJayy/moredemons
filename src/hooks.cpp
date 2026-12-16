#include "DemonData.hpp"

#include <Geode/modify/LevelCell.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>

using namespace geode::prelude;

namespace {
    GJDifficultySprite* findDifficultySprite(CCNode* node) {
        if (!node) return nullptr;
        for (auto child : node->getChildrenExt()) {
            if (auto spr = typeinfo_cast<GJDifficultySprite*>(child)) return spr;
            if (auto found = findDifficultySprite(child)) return found;
        }
        return nullptr;
    }

    // Looks up the tier of `level` and updates the difficulty sprite of `owner` when it is known.
    // `owner` is held weakly, so nothing happens if it was closed in the meantime.
    template <class Owner>
    void refreshIcon(Owner* owner, GJGameLevel* level, bool fullName, GJDifficultySprite* (*getSprite)(Owner*)) {
        if (!level) return;
        more_demons::requestDifficulty(level, [weak = WeakRef(owner), level = Ref(level), fullName, getSprite](std::optional<Difficulty> const& difficulty) {
            auto strong = weak.lock();
            if (!strong) return;
            // the cell may have been reused for another level
            if (strong->m_level != level.data()) return;
            more_demons::applyDifficulty(getSprite(strong.data()), difficulty, fullName);
        });
    }
}

// The More Difficulties mod adds its own icon after the game's icon is set up. Run this
// mod's code after it, so its icon can be hidden when this mod shows one.
constexpr auto MORE_DIFFICULTIES_ID = "uproxide.more_difficulties";

class $modify(MDLevelCell, LevelCell) {
    static void onModify(auto& self) {
        (void) self.setHookPriorityBefore("LevelCell::loadFromLevel", MORE_DIFFICULTIES_ID);
    }

    void loadFromLevel(GJGameLevel* level) {
        LevelCell::loadFromLevel(level);
        refreshIcon<LevelCell>(this, level, false, [](LevelCell* cell) {
            return findDifficultySprite(cell->m_mainLayer);
        });
    }
};

class $modify(MDLevelInfoLayer, LevelInfoLayer) {
    static void onModify(auto& self) {
        (void) self.setHookPriorityBefore("LevelInfoLayer::init", MORE_DIFFICULTIES_ID);
    }

    static GJDifficultySprite* difficultySprite(LevelInfoLayer* layer) {
        return layer->m_difficultySprite;
    }

    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        refreshIcon<LevelInfoLayer>(this, m_level, true, &MDLevelInfoLayer::difficultySprite);
        return true;
    }

    void levelDownloadFinished(GJGameLevel* level) {
        LevelInfoLayer::levelDownloadFinished(level);
        refreshIcon<LevelInfoLayer>(this, m_level, true, &MDLevelInfoLayer::difficultySprite);
    }

    void updateLabelValues() {
        LevelInfoLayer::updateLabelValues();
        refreshIcon<LevelInfoLayer>(this, m_level, true, &MDLevelInfoLayer::difficultySprite);
    }
};
