#include "DifficultyPopups.hpp"

#include <Geode/loader/SettingV3.hpp>
#include <Geode/ui/Button.hpp>

using namespace geode::prelude;

// A row in the mod settings with a button that opens the custom difficulty editor.
// It has no value of its own; the difficulties are stored by the editor.
class DifficultyEditorSetting : public SettingV3 {
public:
    static Result<std::shared_ptr<SettingV3>> parse(std::string key, std::string modID, matjson::Value const& json) {
        auto ret = std::make_shared<DifficultyEditorSetting>();
        auto root = checkJson(json, "DifficultyEditorSetting");
        ret->init(std::move(key), std::move(modID), root);
        ret->parseNameAndDescription(root);
        root.checkUnknownKeys();
        return root.ok(std::static_pointer_cast<SettingV3>(ret));
    }

    bool load(matjson::Value const&) override { return true; }
    bool save(matjson::Value&) const override { return true; }
    bool isDefaultValue() const override { return true; }
    void reset() override {}
    SettingNodeV3* createNode(float width) override;
};

class DifficultyEditorSettingNode : public SettingNodeV3 {
protected:
    bool init(std::shared_ptr<DifficultyEditorSetting> setting, float width) {
        if (!SettingNodeV3::init(setting, width)) return false;

        auto spr = ButtonSprite::create("Edit", "goldFont.fnt", "GJ_button_04.png", .8f);
        spr->setScale(.55f);
        auto button = Button::createWithNode(spr, [](Button*) {
            if (auto popup = DifficultiesPopup::create()) popup->show();
        });

        this->getButtonMenu()->setContentWidth(50.f);
        this->getButtonMenu()->addChildAtPosition(button, Anchor::Center);
        this->updateState(nullptr);
        return true;
    }

    void onCommit() override {}
    void onResetToDefault() override {}

public:
    static DifficultyEditorSettingNode* create(std::shared_ptr<DifficultyEditorSetting> setting, float width) {
        auto ret = new DifficultyEditorSettingNode();
        if (ret->init(std::move(setting), width)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    bool hasUncommittedChanges() const override { return false; }
    bool hasNonDefaultValue() const override { return false; }
};

SettingNodeV3* DifficultyEditorSetting::createNode(float width) {
    return DifficultyEditorSettingNode::create(
        std::static_pointer_cast<DifficultyEditorSetting>(shared_from_this()), width
    );
}

$execute {
    (void) Mod::get()->registerCustomSettingType("difficulty-editor", &DifficultyEditorSetting::parse);
}
