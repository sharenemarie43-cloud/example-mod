#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/EditorPauseLayer.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <array>
#include <cmath>
#include <set>

using namespace geode::prelude;

// inset: second line inside the block (0 = none)
// panel: 0 = small inner line, 1 = cross, 2 = large orb
// every: place an inner detail on every Nth block
struct Theme {
    char const* name;
    ccColor3B line, glow, accent;
    float inset;
    int panel;
    int every;
};

static std::array<Theme, 5> const THEMES {{
    {"Neon Circuit",  {0,240,255},   {0,100,255},  {255,255,255}, 0.f, 0, 2},
    {"Cyber Magenta", {255,40,200},  {130,0,255},  {0,240,255},   6.f, 0, 3},
    {"Plasma Core",   {255,200,40},  {255,80,0},   {255,240,180}, 0.f, 2, 4},
    {"Toxic Grid",    {80,255,60},   {0,160,70},   {210,255,0},   0.f, 1, 2},
    {"Void Signal",   {240,240,255}, {110,60,255}, {180,140,255}, 9.f, 2, 6},
}};

static int themeIndex() {
    auto name = Mod::get()->getSettingValue<std::string>("template");
    for (int i = 0; i < 5; i++) if (name == THEMES[i].name) return i;
    return 0;
}

static bool flag(char const* key) { return Mod::get()->getSettingValue<bool>(key); }
static int num(char const* key) { return static_cast<int>(Mod::get()->getSettingValue<int64_t>(key)); }
static float dec(char const* key) { return static_cast<float>(Mod::get()->getSettingValue<double>(key)); }

class $modify(DecoEditorUI, EditorUI) {
    struct Fields {
        std::vector<Ref<GameObject>> placed;
        std::vector<Ref<GameObject>> hidden;
    };

public:
    bool init(LevelEditorLayer* editor);

    static std::pair<int, int> cell(float x, float y) {
        return { static_cast<int>(std::floor(x / 15.f)), static_cast<int>(std::floor(y / 15.f)) };
    }

    static bool isSolid(GameObject* o) {
        // 94 is the fully black block, so it is never treated as layout
        return o->m_objectType == GameObjectType::Solid && o->m_objectID != 94 && !o->m_isHide;
    }

    void setChannel(int channel, ccColor3B color) {
        auto action = m_editorLayer->m_levelSettings->m_effectManager->getColorAction(channel);
        if (!action) return;
        action->m_color = color;
        action->m_fromColor = color;
        action->m_toColor = color;
        action->m_blending = false;
        action->m_colorID = channel;
    }

    void place(int id, CCPoint pos, float rotation, int channel) {
        auto obj = m_editorLayer->createObject(id, pos, false);
        if (!obj) return;
        obj->setRotation(rotation);
        obj->m_editorLayer = static_cast<short>(num("editor-layer"));
        if (obj->m_baseColor) obj->m_baseColor->m_colorID = channel;
        if (obj->m_detailColor) obj->m_detailColor->m_colorID = channel;
        m_fields->placed.push_back(obj);
    }

    void removeDeco() {
        for (auto& obj : m_fields->placed) {
            if (obj->getParent()) m_editorLayer->removeObject(obj, true);
        }
        for (auto& obj : m_fields->hidden) obj->m_isHide = false;
        m_fields->placed.clear();
        m_fields->hidden.clear();
    }

    void decorate() {
        this->removeDeco();

        auto const& theme = THEMES[themeIndex()];
        bool custom = flag("custom-colors");
        auto color = [&](char const* key, ccColor3B fallback) {
            return custom ? Mod::get()->getSettingValue<ccColor3B>(key) : fallback;
        };

        // snapshot first, because creating objects changes m_objects
        std::vector<GameObject*> solids, spikes;
        std::set<std::pair<int, int>> filled;
        for (auto obj : CCArrayExt<GameObject*>(m_editorLayer->m_objects)) {
            if (isSolid(obj)) {
                solids.push_back(obj);
                auto r = obj->getObjectRect();
                for (float x = r.getMinX() + 1.f; x < r.getMaxX(); x += 7.5f)
                    for (float y = r.getMinY() + 1.f; y < r.getMaxY(); y += 7.5f)
                        filled.insert(cell(x, y));
            }
            else if (obj->m_objectType == GameObjectType::Hazard ||
                     obj->m_objectType == GameObjectType::AnimatedHazard) {
                spikes.push_back(obj);
            }
        }

        if (solids.empty()) {
            FLAlertLayer::create("Layout Deco", "No layout blocks found.", "OK")->show();
            return;
        }

        int lineCh = num("color-channel");
        int glowCh = lineCh + 1;
        int accentCh = lineCh + 2;
        this->setChannel(lineCh, color("line-color", theme.line));
        this->setChannel(glowCh, color("glow-color", theme.glow));
        this->setChannel(accentCh, color("accent-color", theme.accent));
        m_editorLayer->m_updateColorSprites = true;

        int lineId = num("line-id");
        int glowId = num("glow-id");
        float lineOff = dec("line-offset");
        float glowOff = dec("glow-offset");
        float fix = static_cast<float>(num("rotation-fix"));

        // top, right, bottom, left (clockwise, same as GD rotation)
        std::array<CCPoint, 4> const dirs {{ {0, 1}, {1, 0}, {0, -1}, {-1, 0} }};
        int count = 0;

        for (auto obj : solids) {
            auto r = obj->getObjectRect();
            CCPoint mid { r.getMidX(), r.getMidY() };
            bool exposed = false;

            for (int side = 0; side < 4; side++) {
                CCPoint d = dirs[side];
                bool horizontal = d.y != 0;
                float len = horizontal ? r.size.width : r.size.height;
                float half = (horizontal ? r.size.height : r.size.width) / 2.f;
                CCPoint along = horizontal ? CCPoint{1, 0} : CCPoint{0, 1};
                int parts = std::max(1, static_cast<int>(std::round(len / 30.f)));
                float rot = side * 90.f + fix;

                for (int p = 0; p < parts; p++) {
                    float t = -len / 2.f + (p + 0.5f) * (len / parts);
                    CCPoint edge = mid + along * t + d * half;
                    CCPoint probe = edge + d * 5.f;
                    if (filled.count(cell(probe.x, probe.y))) continue;
                    exposed = true;

                    if (flag("enable-lines")) {
                        place(lineId, edge + d * lineOff, rot, lineCh);
                        if (theme.inset > 0)
                            place(lineId, edge - d * theme.inset, rot, accentCh);
                    }
                    if (flag("enable-glow"))
                        place(glowId, edge + d * glowOff, rot, glowCh);
                }
            }

            if (++count % theme.every != 0) continue;
            if (theme.panel == 2) {
                if (flag("enable-orbs")) place(num("orb-large-id"), mid, 0.f, glowCh);
            }
            else if (flag("enable-panels") && !exposed) {
                place(lineId, mid, fix, accentCh);
                if (theme.panel == 1) place(lineId, mid, 90.f + fix, accentCh);
            }
            else if (flag("enable-orbs") && exposed) {
                place(num("orb-small-id"), mid, 0.f, accentCh);
            }
        }

        if (flag("spike-glow")) {
            for (auto spike : spikes)
                place(num("orb-small-id"), spike->getPosition(), 0.f, glowCh);
        }

        if (m_fields->placed.empty()) {
            FLAlertLayer::create("Layout Deco",
                "Nothing was placed. Check the toggles and object IDs.", "OK")->show();
            return;
        }

        if (flag("hide-blocks")) {
            for (auto obj : solids) {
                obj->m_isHide = true;
                m_fields->hidden.push_back(obj);
            }
        }

        Notification::create(
            fmt::format("Placed {} deco objects", m_fields->placed.size()),
            NotificationIcon::Success
        )->show();
    }
};

class DecoPopup : public geode::Popup {
    DecoEditorUI* m_ui = nullptr;
    CCLabelBMFont* m_name = nullptr;

    bool init(DecoEditorUI* ui) {
        if (!Popup::init(280.f, 190.f)) return false;
        m_ui = ui;
        this->setTitle("Layout Deco");

        m_name = CCLabelBMFont::create(THEMES[themeIndex()].name, "bigFont.fnt");
        m_name->setScale(0.55f);
        m_mainLayer->addChildAtPosition(m_name, Anchor::Center, {0, 30});

        auto arrow = [&](bool right, int step, float x) {
            auto spr = CCSprite::createWithSpriteFrameName("GJ_arrow_03_001.png");
            spr->setScale(0.7f);
            spr->setFlipX(right);
            auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(DecoPopup::onArrow));
            btn->setTag(step);
            m_buttonMenu->addChildAtPosition(btn, Anchor::Center, {x, 30});
        };
        arrow(false, 4, -115);
        arrow(true, 1, 115);

        auto button = [&](char const* text, SEL_MenuHandler cb, float x, float y) {
            auto btn = CCMenuItemSpriteExtra::create(ButtonSprite::create(text), this, cb);
            m_buttonMenu->addChildAtPosition(btn, Anchor::Center, {x, y});
        };
        button("Decorate", menu_selector(DecoPopup::onDecorate), 0, -12);
        button("Remove", menu_selector(DecoPopup::onRemove), -60, -55);
        button("Settings", menu_selector(DecoPopup::onSettings), 60, -55);
        return true;
    }

    void onArrow(CCObject* sender) {
        int next = (themeIndex() + sender->getTag()) % 5;
        Mod::get()->setSettingValue<std::string>("template", THEMES[next].name);
        m_name->setString(THEMES[next].name);
    }
    void onDecorate(CCObject*) { m_ui->decorate(); this->onClose(nullptr); }
    void onRemove(CCObject*) { m_ui->removeDeco(); this->onClose(nullptr); }
    void onSettings(CCObject*) { openSettingsPopup(Mod::get()); }

public:
    static DecoPopup* create(DecoEditorUI* ui) {
        auto ret = new DecoPopup();
        if (ret->init(ui)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

// Draggable DECO button that remembers its position
class DragButton : public CCLayer {
    DecoEditorUI* m_ui = nullptr;
    ButtonSprite* m_sprite = nullptr;
    CCPoint m_start;
    bool m_moved = false;

    bool setup(DecoEditorUI* ui) {
        if (!CCLayer::init()) return false;
        m_ui = ui;
        m_sprite = ButtonSprite::create("DECO");
        m_sprite->setScale(0.7f);
        auto win = CCDirector::get()->getWinSize();
        m_sprite->setPosition({
            static_cast<float>(Mod::get()->getSavedValue<double>("deco-x", win.width / 2)),
            static_cast<float>(Mod::get()->getSavedValue<double>("deco-y", win.height - 60))
        });
        this->addChild(m_sprite);
        this->setTouchEnabled(true);
        return true;
    }

    void registerWithTouchDispatcher() override {
        CCDirector::get()->getTouchDispatcher()->addTargetedDelegate(this, -500, true);
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
        if (!nodeIsVisible(this) || CCScene::get()->getChildByType<FLAlertLayer>(0)) return false;
        if (CCScene::get()->getChildByType<EditorPauseLayer>(0)) return false;
        if (LevelEditorLayer::get()->getChildByType<EditorPauseLayer>(0)) return false;
        m_start = this->convertTouchToNodeSpace(touch);
        m_moved = false;
        return m_sprite->boundingBox().containsPoint(m_start);
    }

    void ccTouchMoved(CCTouch* touch, CCEvent*) override {
        auto pos = this->convertTouchToNodeSpace(touch);
        if (ccpDistance(pos, m_start) > 8.f) m_moved = true;
        if (m_moved) m_sprite->setPosition(pos);
    }

    void ccTouchEnded(CCTouch*, CCEvent*) override {
        if (!m_moved) {
            DecoPopup::create(m_ui)->show();
            return;
        }
        Mod::get()->setSavedValue<double>("deco-x", m_sprite->getPositionX());
        Mod::get()->setSavedValue<double>("deco-y", m_sprite->getPositionY());
    }

public:
    static DragButton* create(DecoEditorUI* ui) {
        auto ret = new DragButton();
        if (ret->setup(ui)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

bool DecoEditorUI::init(LevelEditorLayer* editor) {
    if (!EditorUI::init(editor)) return false;
    this->addChild(DragButton::create(this), 1000);
    Notification::create("Layout Deco loaded", NotificationIcon::Info)->show();
    return true;
}

// Backup button in the editor pause menu
class $modify(DecoPauseLayer, EditorPauseLayer) {
public:
    bool init(LevelEditorLayer* editor) {
        if (!EditorPauseLayer::init(editor)) return false;
        auto win = CCDirector::get()->getWinSize();
        auto menu = CCMenu::create();
        menu->setPosition({ win.width / 2, 30.f });
        auto btn = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("DECO"), this, menu_selector(DecoPauseLayer::onDeco));
        menu->addChild(btn);
        this->addChild(menu, 100);
        return true;
    }

    void onDeco(CCObject*) {
        auto ui = static_cast<DecoEditorUI*>(m_editorLayer->m_editorUI);
        DecoPopup::create(ui)->show();
    }
};
