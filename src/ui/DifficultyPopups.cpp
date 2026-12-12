#include "DifficultyPopups.hpp"

#include <Geode/ui/Button.hpp>
#include <Geode/ui/Label.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>

using namespace geode::prelude;

namespace {
    Button* textButton(char const* text, char const* bg, float scale, Button::ButtonCallback callback) {
        auto spr = ButtonSprite::create(text, "goldFont.fnt", bg, .8f);
        spr->setScale(scale);
        return Button::createWithNode(spr, std::move(callback));
    }

    Label* label(std::string text, float scale, char const* font = "bigFont.fnt") {
        auto lbl = Label::create(std::move(text), font);
        lbl->setScale(scale);
        return lbl;
    }

    // An image scaled to fit inside a square of `size`, or nullptr if it can't be loaded.
    CCSprite* previewSprite(std::string const& path, float size) {
        if (path.empty()) return nullptr;
        auto spr = CCSprite::create(path.c_str());
        if (!spr) return nullptr;
        auto content = spr->getContentSize();
        if (content.width > 0 && content.height > 0) {
            spr->setScale(size / std::max(content.width, content.height));
        }
        return spr;
    }

    std::string formatScale(float value) {
        auto str = fmt::format("{:.2f}", value);
        // 1.00 -> 1, 1.40 -> 1.4
        while (str.back() == '0') str.pop_back();
        if (str.back() == '.') str.pop_back();
        return str;
    }
}

// ---------------------------------------------------------------------------
// DifficultiesPopup
// ---------------------------------------------------------------------------

constexpr float LIST_WIDTH = 340.f;
constexpr float LIST_HEIGHT = 170.f;
constexpr float ROW_HEIGHT = 36.f;

bool DifficultiesPopup::init() {
    if (!Popup::init(380.f, 265.f)) return false;
    this->setTitle("Custom Difficulties");

    auto size = m_mainLayer->getContentSize();

    auto bg = CCLayerColor::create({ 0, 0, 0, 80 }, LIST_WIDTH, LIST_HEIGHT);
    bg->setPosition({ (size.width - LIST_WIDTH) / 2.f, 48.f });
    m_mainLayer->addChild(bg);

    m_list = ScrollLayer::create({ LIST_WIDTH, LIST_HEIGHT });
    m_list->setPosition(bg->getPosition());
    m_list->m_contentLayer->setLayout(ScrollLayer::createDefaultListLayout(0.f));
    m_mainLayer->addChild(m_list);

    auto addBtn = textButton("Add", "GJ_button_01.png", .8f, [this](Button*) {
        this->openEditor(std::nullopt);
    });
    m_mainLayer->addChildAtPosition(addBtn, Anchor::Bottom, { 0.f, 25.f });

    this->refresh();
    return true;
}

void DifficultiesPopup::refresh() {
    auto content = m_list->m_contentLayer;
    content->removeAllChildren();

    auto& difficulties = more_demons::customDifficulties();
    if (difficulties.empty()) {
        auto row = CCNode::create();
        row->setContentSize({ LIST_WIDTH, LIST_HEIGHT });
        auto hint = label("No custom difficulties yet.\nPress Add to make one.", .4f);
        hint->setAlignment(Label::Alignment::Center);
        row->addChildAtPosition(hint, Anchor::Center);
        content->addChild(row);
    }

    for (size_t i = 0; i < difficulties.size(); i++) {
        auto const& d = difficulties[i];

        auto row = CCNode::create();
        row->setContentSize({ LIST_WIDTH, ROW_HEIGHT });

        if (auto preview = previewSprite(d.spritePath(false), ROW_HEIGHT - 6.f)) {
            row->addChildAtPosition(preview, Anchor::Left, { 20.f, 0.f });
        }

        auto name = label(d.name, .45f);
        name->setAnchorPoint({ 0.f, .5f });
        limitNodeWidth(name, 180.f, .45f, .1f);
        if (!d.enabled) name->setOpacity(120);
        row->addChildAtPosition(name, Anchor::Left, { 42.f, 7.f });

        auto info = label(d.enabled ? d.describe() : d.describe() + " (off)", .3f, "goldFont.fnt");
        info->setAnchorPoint({ 0.f, .5f });
        row->addChildAtPosition(info, Anchor::Left, { 42.f, -8.f });

        auto editBtn = textButton("Edit", "GJ_button_04.png", .55f, [this, i](Button*) {
            this->openEditor(i);
        });
        row->addChildAtPosition(editBtn, Anchor::Right, { -75.f, 0.f });

        auto deleteBtn = textButton("Delete", "GJ_button_06.png", .55f, [this, i](Button*) {
            auto& list = more_demons::customDifficulties();
            if (i >= list.size()) return;
            createQuickPopup(
                "Delete Difficulty",
                fmt::format("Delete <cy>{}</c>?", list[i].name),
                "Cancel", "Delete",
                [self = WeakRef(this), i](FLAlertLayer*, bool confirmed) {
                    if (!confirmed) return;
                    auto& list = more_demons::customDifficulties();
                    if (i >= list.size()) return;
                    auto removed = list[i];
                    list.erase(list.begin() + i);
                    more_demons::saveCustomDifficulties();
                    more_demons::deleteUnusedSprite(removed.fullSprite);
                    more_demons::deleteUnusedSprite(removed.smallSprite);
                    if (auto popup = self.lock()) popup->refresh();
                }
            );
        });
        row->addChildAtPosition(deleteBtn, Anchor::Right, { -27.f, 0.f });

        content->addChild(row);
    }

    content->updateLayout();
    m_list->scrollToTop();
}

void DifficultiesPopup::openEditor(std::optional<size_t> index) {
    auto popup = EditDifficultyPopup::create(index, [self = WeakRef(this)] {
        if (auto popup = self.lock()) popup->refresh();
    });
    if (popup) popup->show();
}

DifficultiesPopup* DifficultiesPopup::create() {
    auto ret = new DifficultiesPopup();
    if (ret->init()) {
        ret->autorelease();
        return ret;
    }
    delete ret;
    return nullptr;
}

// ---------------------------------------------------------------------------
// EditDifficultyPopup
// ---------------------------------------------------------------------------

constexpr float PREVIEW_SIZE = 50.f;

bool EditDifficultyPopup::init(std::optional<size_t> index, std::function<void()> onSaved) {
    if (!Popup::init(380.f, 320.f)) return false;

    m_onSaved = std::move(onSaved);
    auto& list = more_demons::customDifficulties();
    if (index && *index < list.size()) {
        m_index = index;
        m_difficulty = list[*index];
    }
    else {
        m_difficulty.name = "";
        m_difficulty.source = DifficultySource::AREDL;
        m_difficulty.min = 1;
        m_difficulty.max = 75;
    }
    this->setTitle(m_index ? "Edit Difficulty" : "New Difficulty");

    // Name
    m_mainLayer->addChildAtPosition(label("Name", .45f), Anchor::TopLeft, { 50.f, -55.f });
    m_nameInput = TextInput::create(230.f, "e.g. Legendary Demon");
    m_nameInput->setMaxCharCount(32);
    m_nameInput->setString(m_difficulty.name);
    m_mainLayer->addChildAtPosition(m_nameInput, Anchor::TopLeft, { 225.f, -55.f });

    // Source
    m_mainLayer->addChildAtPosition(label("Uses", .45f), Anchor::TopLeft, { 50.f, -88.f });
    m_gddlToggle = Toggler::createWithStandardSprites(.6f, [this](Toggler*, bool) {
        this->setSource(DifficultySource::GDDL);
    });
    m_mainLayer->addChildAtPosition(m_gddlToggle, Anchor::TopLeft, { 110.f, -88.f });
    auto gddlLabel = label("GDDL Tier", .4f);
    gddlLabel->setAnchorPoint({ 0.f, .5f });
    m_mainLayer->addChildAtPosition(gddlLabel, Anchor::TopLeft, { 125.f, -88.f });

    m_aredlToggle = Toggler::createWithStandardSprites(.6f, [this](Toggler*, bool) {
        this->setSource(DifficultySource::AREDL);
    });
    m_mainLayer->addChildAtPosition(m_aredlToggle, Anchor::TopLeft, { 225.f, -88.f });
    auto aredlLabel = label("AREDL Placement", .4f);
    aredlLabel->setAnchorPoint({ 0.f, .5f });
    m_mainLayer->addChildAtPosition(aredlLabel, Anchor::TopLeft, { 240.f, -88.f });

    // Range
    m_mainLayer->addChildAtPosition(label("From", .45f), Anchor::TopLeft, { 50.f, -121.f });
    m_minInput = TextInput::create(70.f, "1");
    m_minInput->setCommonFilter(CommonFilter::Uint);
    m_minInput->setString(fmt::to_string(m_difficulty.min));
    m_mainLayer->addChildAtPosition(m_minInput, Anchor::TopLeft, { 130.f, -121.f });

    m_mainLayer->addChildAtPosition(label("To", .45f), Anchor::TopLeft, { 195.f, -121.f });
    m_maxInput = TextInput::create(70.f, "1");
    m_maxInput->setCommonFilter(CommonFilter::Uint);
    m_maxInput->setString(fmt::to_string(m_difficulty.max));
    m_mainLayer->addChildAtPosition(m_maxInput, Anchor::TopLeft, { 260.f, -121.f });

    auto hint = label("GDDL: tiers (e.g. 1 to 5).  AREDL: placements (e.g. 1 to 75).", .3f, "chatFont.fnt");
    hint->setScale(.55f);
    hint->setColor({ 200, 200, 200 });
    m_mainLayer->addChildAtPosition(hint, Anchor::Top, { 0.f, -142.f });

    // Sprites: one column for the full-name icon, one for the "Demon" icon
    auto addColumn = [&](bool fullName, float x) {
        auto header = label(fullName ? "Level Page Icon" : "Level List Icon", .35f, "goldFont.fnt");
        m_mainLayer->addChildAtPosition(header, Anchor::BottomLeft, { x, 162.f });

        auto box = CCLayerColor::create({ 0, 0, 0, 80 }, PREVIEW_SIZE + 8.f, PREVIEW_SIZE + 8.f);
        box->ignoreAnchorPointForPosition(false);
        m_mainLayer->addChildAtPosition(box, Anchor::BottomLeft, { x, 122.f });

        auto preview = CCNode::create();
        preview->setContentSize({ PREVIEW_SIZE, PREVIEW_SIZE });
        preview->setAnchorPoint({ .5f, .5f });
        m_mainLayer->addChildAtPosition(preview, Anchor::BottomLeft, { x, 122.f });
        (fullName ? m_fullPreview : m_smallPreview) = preview;

        auto chooseBtn = textButton("Choose", "GJ_button_04.png", .55f, [this, fullName](Button*) {
            this->pickSprite(fullName);
        });
        m_mainLayer->addChildAtPosition(chooseBtn, Anchor::BottomLeft, { x, 80.f });

        auto scaleLabel = label("Scale", .35f);
        m_mainLayer->addChildAtPosition(scaleLabel, Anchor::BottomLeft, { x - 30.f, 52.f });
        auto scaleInput = TextInput::create(55.f, "1");
        scaleInput->setCommonFilter(CommonFilter::UFloat);
        scaleInput->setString(formatScale(m_difficulty.scale(fullName)));
        m_mainLayer->addChildAtPosition(scaleInput, Anchor::BottomLeft, { x + 22.f, 52.f });
        (fullName ? m_fullScaleInput : m_smallScaleInput) = scaleInput;

        this->updatePreview(fullName);
    };
    addColumn(true, 110.f);
    addColumn(false, 270.f);

    // Bottom row
    m_enabledToggle = Toggler::createWithStandardSprites(.6f);
    m_enabledToggle->setToggled(m_difficulty.enabled);
    m_mainLayer->addChildAtPosition(m_enabledToggle, Anchor::BottomLeft, { 35.f, 20.f });
    auto enabledLabel = label("Enabled", .4f);
    enabledLabel->setAnchorPoint({ 0.f, .5f });
    m_mainLayer->addChildAtPosition(enabledLabel, Anchor::BottomLeft, { 50.f, 20.f });

    auto saveBtn = textButton("Save", "GJ_button_01.png", .7f, [this](Button*) {
        this->save();
    });
    m_mainLayer->addChildAtPosition(saveBtn, Anchor::Bottom, { 0.f, 20.f });

    this->setSource(m_difficulty.source);
    return true;
}

void EditDifficultyPopup::setSource(DifficultySource source) {
    m_difficulty.source = source;
    m_gddlToggle->setToggled(source == DifficultySource::GDDL);
    m_aredlToggle->setToggled(source == DifficultySource::AREDL);
}

void EditDifficultyPopup::updatePreview(bool fullName) {
    auto node = fullName ? m_fullPreview : m_smallPreview;
    if (!node) return;
    node->removeAllChildren();

    if (auto spr = previewSprite(m_difficulty.spritePath(fullName), PREVIEW_SIZE)) {
        // dim it when it's only a fallback to the other icon
        auto const& own = fullName ? m_difficulty.fullSprite : m_difficulty.smallSprite;
        if (own.empty()) spr->setOpacity(110);
        node->addChildAtPosition(spr, Anchor::Center);
    }
    else {
        auto none = label("None", .35f);
        none->setOpacity(150);
        node->addChildAtPosition(none, Anchor::Center);
    }
}

void EditDifficultyPopup::pickSprite(bool fullName) {
    file::FilePickOptions options;
    options.filters = { file::FilePickOptions::Filter {
        .description = "PNG images",
        .files = { "*.png" },
    } };

    async::spawn(
        file::pick(file::PickMode::OpenFile, std::move(options)),
        [self = WeakRef(this), fullName](file::PickResult result) {
            auto popup = self.lock();
            if (!popup) return;

            if (!result) {
                FLAlertLayer::create("Unable to Select File", result.unwrapErr(), "OK")->show();
                return;
            }
            auto path = std::move(result).unwrap();
            if (!path) return; // cancelled

            auto imported = more_demons::importSprite(*path);
            if (!imported) {
                FLAlertLayer::create("Unable to Use Image", imported.unwrapErr(), "OK")->show();
                return;
            }

            auto name = imported.unwrap();
            popup->m_imported.push_back(name);
            (fullName ? popup->m_difficulty.fullSprite : popup->m_difficulty.smallSprite) = name;
            popup->updatePreview(true);
            popup->updatePreview(false);
        }
    );
}

void EditDifficultyPopup::save() {
    auto fail = [](std::string msg) {
        FLAlertLayer::create("Can't Save", msg, "OK")->show();
    };

    auto name = m_nameInput->getString();
    if (name.empty()) return fail("Give the difficulty a <cy>name</c>.");

    auto min = numFromString<int>(m_minInput->getString()).unwrapOr(0);
    auto max = numFromString<int>(m_maxInput->getString()).unwrapOr(0);
    if (min < 1 || max < 1) return fail("<cy>From</c> and <cy>To</c> must be at least 1.");
    if (min > max) return fail("<cy>From</c> can't be bigger than <cy>To</c>.");

    if (m_difficulty.fullSprite.empty() && m_difficulty.smallSprite.empty()) {
        return fail("Choose at least one <cy>icon</c> image.");
    }

    auto readScale = [](TextInput* input) {
        auto value = numFromString<float>(input->getString()).unwrapOr(1.f);
        return std::clamp(value, .1f, 5.f);
    };

    m_difficulty.name = name;
    m_difficulty.min = min;
    m_difficulty.max = max;
    m_difficulty.enabled = m_enabledToggle->isToggled();
    m_difficulty.fullScale = readScale(m_fullScaleInput);
    m_difficulty.smallScale = readScale(m_smallScaleInput);
    m_difficulty.builtIn = false;
    m_difficulty.demonDifficulty = -1;

    auto& list = more_demons::customDifficulties();
    std::optional<Difficulty> previous;
    if (m_index && *m_index < list.size()) {
        previous = list[*m_index];
        list[*m_index] = m_difficulty;
    }
    else {
        list.push_back(m_difficulty);
    }
    more_demons::saveCustomDifficulties();
    m_saved = true;

    // clean up images that were replaced
    if (previous) {
        more_demons::deleteUnusedSprite(previous->fullSprite);
        more_demons::deleteUnusedSprite(previous->smallSprite);
    }
    for (auto const& file : m_imported) more_demons::deleteUnusedSprite(file);

    if (m_onSaved) m_onSaved();
    this->onClose(nullptr);
}

void EditDifficultyPopup::onClose(CCObject* sender) {
    if (!m_saved) {
        // images picked but never saved
        auto imported = std::move(m_imported);
        m_imported.clear();
        for (auto const& file : imported) more_demons::deleteUnusedSprite(file);
    }
    Popup::onClose(sender);
}

EditDifficultyPopup* EditDifficultyPopup::create(std::optional<size_t> index, std::function<void()> onSaved) {
    auto ret = new EditDifficultyPopup();
    if (ret->init(index, std::move(onSaved))) {
        ret->autorelease();
        return ret;
    }
    delete ret;
    return nullptr;
}
