#pragma once

#include "../Difficulties.hpp"
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/ui/Toggler.hpp>

// Lists the user's custom difficulties, with buttons to add, edit and delete them.
class DifficultiesPopup : public geode::Popup {
protected:
    geode::ScrollLayer* m_list = nullptr;

    bool init();
    void refresh();
    void openEditor(std::optional<size_t> index);

public:
    static DifficultiesPopup* create();
};

// Creates a new custom difficulty or edits an existing one.
class EditDifficultyPopup : public geode::Popup {
protected:
    std::optional<size_t> m_index;
    Difficulty m_difficulty;
    std::function<void()> m_onSaved;
    // sprites imported while this popup was open, deleted again if not saved
    std::vector<std::string> m_imported;
    bool m_saved = false;

    geode::TextInput* m_nameInput = nullptr;
    geode::TextInput* m_minInput = nullptr;
    geode::TextInput* m_maxInput = nullptr;
    geode::TextInput* m_fullScaleInput = nullptr;
    geode::TextInput* m_smallScaleInput = nullptr;
    geode::Toggler* m_gddlToggle = nullptr;
    geode::Toggler* m_aredlToggle = nullptr;
    geode::Toggler* m_enabledToggle = nullptr;
    cocos2d::CCNode* m_fullPreview = nullptr;
    cocos2d::CCNode* m_smallPreview = nullptr;

    bool init(std::optional<size_t> index, std::function<void()> onSaved);
    void setSource(DifficultySource source);
    void updatePreview(bool fullName);
    void pickSprite(bool fullName);
    void save();
    void onClose(cocos2d::CCObject* sender) override;

public:
    static EditDifficultyPopup* create(std::optional<size_t> index, std::function<void()> onSaved);
};
