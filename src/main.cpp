#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/EditorPauseLayer.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <Geode/ui/ColorPickPopup.hpp>
#include <array>
#include <cmath>
#include <set>

using namespace geode::prelude;

struct Theme {
    char const* name;
    ccColor3B line, glow, accent;
};

static std::array<Theme, 5> const THEMES {{
    {"Neon Circuit",  {0,240,255},   {0,100,255},  {255,255,255}},
    {"Cyber Magenta", {255,40,200},  {130,0,255},  {0,240,255}},
    {"Plasma Core",   {255,200,40},  {255,80,0},   {255,240,180}},
    {"Toxic Grid",    {80,255,60},   {0,160,70},   {210,255,0}},
    {"Void Signal",   {240,240,255}, {110,60,255}, {180,140,255}},
}};

// one short line inside a block: offset from center, rotation, length, color
struct Seg { float x, y, rot, len; bool accent; };

// pieces sit side by side, never stacked inside each other
static std::array<std::vector<Seg>, 5> const PATTERNS {{
    // circuit trace
    {{-4,-4,0,12,false}, {2,2,90,12,true}},
    // twin slashes
    {{-4,0,135,16,false}, {4,0,135,16,true}},
    // diamond
    {{4,4,45,11,false}, {4,-4,135,11,true}, {-4,-4,45,11,false}, {-4,4,135,11,true}},
    // chevron
    {{0,3.5f,45,10,false}, {0,-3.5f,135,10,true}},
    // corner brackets
    {{-6,9,0,6,false}, {-9,6,90,6,false}, {6,-9,0,6,true}, {9,-6,90,6,true}},
}};

// 2.2 shapes: hollow hexagon, diamond, glow star, hollow triangle, crosshair
static std::array<int, 5> const CENTERS {{ 3806, 3936, 3969, 3808, 3890 }};
constexpr int CORNER_DOT = 3080; // small outlined dot
constexpr int TOP_BEAM = 3832;   // two-way glow line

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

    void place(int id, CCPoint pos, float rotation, int channel,
               ZLayer layer, float sx = 1.f, float sy = 1.f) {
        auto obj = m_editorLayer->createObject(id, pos, false);
        if (!obj) return;
        obj->setRotation(rotation);
        obj->updateCustomScaleX(sx);
        obj->updateCustomScaleY(sy);
        obj->m_zLayer = layer;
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
        std::vector<GameObject*> solids, spikes, slopes;
        std::set<std::pair<int, int>> filled;
        for (auto obj : CCArrayExt<GameObject*>(m_editorLayer->m_objects)) {
            if (isSolid(obj)) {
                solids.push_back(obj);
                auto r = obj->getObjectRect();
                for (float x = r.getMinX() + 1.f; x < r.getMaxX(); x += 7.5f)
                    for (float y = r.getMinY() + 1.f; y < r.getMaxY(); y += 7.5f)
                        filled.insert(cell(x, y));
            }
            else if (obj->m_objectType == GameObjectType::Slope && !obj->m_isHide) {
                slopes.push_back(obj);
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

        if (solids.empty() && slopes.empty() && spikes.empty()) {
            FLAlertLayer::create("Layout Deco", "No layout objects found.", "OK")->show();
            return;
        }

        int lineCh = num("color-channel");
        int glowCh = lineCh + 1;
        int accentCh = lineCh + 2;
        this->setChannel(lineCh, color("line-color", theme.line));
        ccColor3B glowColor = color("glow-color", theme.glow);
        if (flag("match-glow")) {
            // a slightly darker shade of the line color
            auto base = color("line-color", theme.line);
            auto shade = [](GLubyte v) { return static_cast<GLubyte>(v * 0.75f); };
            glowColor = { shade(base.r), shade(base.g), shade(base.b) };
        }
        this->setChannel(glowCh, glowColor);
        this->setChannel(accentCh, color("accent-color", theme.accent));
        m_editorLayer->m_updateColorSprites = true;

        int lineId = num("line-id");
        int glowId = num("glow-id");
        int orbId = num("orb-small-id");
        float lineOff = dec("line-offset");
        float glowSize = dec("glow-size");
        float glowDist = dec("glow-distance") * glowSize;
        float fix = static_cast<float>(num("rotation-fix"));
        auto const& pattern = PATTERNS[themeIndex()];

        // top, right, bottom, left (clockwise, same as GD rotation)
        std::array<CCPoint, 4> const dirs {{ {0, 1}, {1, 0}, {0, -1}, {-1, 0} }};

        bool extras = flag("enable-extras");
        float extraSize = dec("extra-size");
        int block = 0;

        for (auto obj : solids) {
            bool open[4] = { false, false, false, false };
            block++;
            auto r = obj->getObjectRect();
            CCPoint mid { r.getMidX(), r.getMidY() };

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
                    open[side] = true;

                    // glow goes behind, thinner; line stays on top
                    if (flag("enable-glow"))
                        place(glowId, edge + d * glowDist, rot, glowCh, ZLayer::B2, 1.f, glowSize);
                    if (flag("enable-lines"))
                        place(lineId, edge + d * lineOff, rot, lineCh, ZLayer::T1);
                }
            }

            if (extras) {
                // a dot on each outer corner
                for (int side = 0; side < 4; side++) {
                    int next = (side + 1) % 4;
                    if (!open[side] || !open[next]) continue;
                    CCPoint corner = dirs[side] + dirs[next];
                    place(CORNER_DOT, mid + CCPoint{corner.x * r.size.width / 2.f, corner.y * r.size.height / 2.f},
                          0.f, accentCh, ZLayer::T2, 0.5f, 0.5f);
                }
                // a light beam floating over some open tops
                if (open[0] && block % 4 == 0)
                    place(TOP_BEAM, mid + CCPoint{0, r.size.height / 2.f + 12.f}, 0.f,
                          accentCh, ZLayer::B2, extraSize, extraSize);
            }

            if (r.size.width < 28.f || r.size.height < 28.f) continue;

            // every third block gets a shape instead of lines, so nothing overlaps
            if (extras && block % 3 == 0) {
                place(CENTERS[themeIndex()], mid, 0.f, accentCh, ZLayer::T1, extraSize, extraSize);
                continue;
            }
            if (!flag("enable-panels")) continue;
            for (auto const& seg : pattern) {
                place(lineId, mid + CCPoint{seg.x, seg.y}, seg.rot + fix,
                      seg.accent ? accentCh : lineCh, ZLayer::T1, seg.len / 30.f);
            }
            if (themeIndex() == 0 && flag("enable-orbs"))
                place(orbId, mid + CCPoint{2, 10}, 0.f, accentCh, ZLayer::T1, 0.25f, 0.25f);
        }

        for (auto obj : slopes) {
            auto r = obj->getObjectRect();
            CCPoint mid { r.getMidX(), r.getMidY() };
            float w = r.size.width, h = r.size.height;

            // which corner is solid: start bottom right, then flip and rotate
            float cx = obj->m_isFlipX ? -1.f : 1.f;
            float cy = obj->m_isFlipY ? 1.f : -1.f;
            float a = obj->getRotation() * 3.14159265f / 180.f;
            float sx = cx * std::cos(a) + cy * std::sin(a) >= 0 ? 1.f : -1.f;
            float sy = cy * std::cos(a) - cx * std::sin(a) >= 0 ? 1.f : -1.f;

            // line along the diagonal, glow on the empty side of it
            float len = std::sqrt(w * w + h * h);
            CCPoint n { -sx * h / len, -sy * w / len };
            float rot = std::atan2(n.x, n.y) * 180.f / 3.14159265f + fix;
            if (flag("enable-glow"))
                place(glowId, mid + n * glowDist, rot, glowCh, ZLayer::B2, len / 30.f, glowSize);
            if (flag("enable-lines"))
                place(lineId, mid + n * lineOff, rot, lineCh, ZLayer::T1, len / 30.f);
        }

        for (auto spike : spikes) {
            if (flag("spike-glow"))
                place(orbId, spike->getPosition(), 0.f, glowCh, ZLayer::B2, 0.6f, 0.6f);

            int id = spike->m_objectID;
            if (!flag("spike-deco") || (id != 8 && id != 39 && id != 103 && id != 392)) continue;

            // smaller fake spike inside the real one, sharing its base-to-tip direction
            auto size = spike->getContentSize();
            float w = size.width * std::abs(spike->m_scaleX);
            float h = size.height * std::abs(spike->m_scaleY);
            float rot = spike->getRotation() + (spike->m_isFlipY ? 180.f : 0.f);
            float a = rot * 3.14159265f / 180.f;
            CCPoint down { -std::sin(a), -std::cos(a) };
            place(1889, spike->getPosition() + down * (h * 0.075f), rot, accentCh,
                  ZLayer::T1, 0.55f * w / 30.f, 0.55f * h / 30.f);
        }

        if (m_fields->placed.empty()) {
            FLAlertLayer::create("Layout Deco",
                "Nothing was placed. Check the toggles and object IDs.", "OK")->show();
            return;
        }

        if (flag("hide-blocks")) {
            for (auto group : { &solids, &slopes }) {
                for (auto obj : *group) {
                    obj->m_isHide = true;
                    m_fields->hidden.push_back(obj);
                }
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
        if (!Popup::init(280.f, 230.f)) return false;
        m_ui = ui;
        this->setTitle("Layout Deco");

        m_name = CCLabelBMFont::create(THEMES[themeIndex()].name, "bigFont.fnt");
        m_name->setScale(0.55f);
        m_mainLayer->addChildAtPosition(m_name, Anchor::Center, {0, 55});

        auto arrow = [&](bool right, int step, float x) {
            auto spr = CCSprite::createWithSpriteFrameName("GJ_arrow_03_001.png");
            spr->setScale(0.7f);
            spr->setFlipX(right);
            auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(DecoPopup::onArrow));
            btn->setTag(step);
            m_buttonMenu->addChildAtPosition(btn, Anchor::Center, {x, 55});
        };
        arrow(false, 4, -115);
        arrow(true, 1, 115);

        auto button = [&](char const* text, SEL_MenuHandler cb, float x, float y) {
            auto btn = CCMenuItemSpriteExtra::create(ButtonSprite::create(text), this, cb);
            m_buttonMenu->addChildAtPosition(btn, Anchor::Center, {x, y});
        };
        button("Line color", menu_selector(DecoPopup::onLineColor), -62, 18);
        button("Accent", menu_selector(DecoPopup::onAccentColor), 68, 18);
        button("Theme colors", menu_selector(DecoPopup::onResetColors), 0, -18);
        button("Decorate", menu_selector(DecoPopup::onDecorate), 0, -54);
        button("Remove", menu_selector(DecoPopup::onRemove), -60, -90);
        button("Settings", menu_selector(DecoPopup::onSettings), 60, -90);
        return true;
    }

    void onArrow(CCObject* sender) {
        int next = (themeIndex() + sender->getTag()) % 5;
        Mod::get()->setSettingValue<std::string>("template", THEMES[next].name);
        m_name->setString(THEMES[next].name);
    }
    void pickColor(char const* key, ccColor3B themeColor) {
        bool custom = flag("custom-colors");
        auto current = custom ? Mod::get()->getSettingValue<ccColor3B>(key) : themeColor;
        auto popup = ColorPickPopup::create(current);
        std::string name = key;
        popup->setCallback([name](ccColor4B const& c) {
            // first custom pick keeps the theme's other color
            if (!flag("custom-colors")) {
                auto const& theme = THEMES[themeIndex()];
                Mod::get()->setSettingValue<ccColor3B>("line-color", theme.line);
                Mod::get()->setSettingValue<ccColor3B>("accent-color", theme.accent);
                Mod::get()->setSettingValue<ccColor3B>("glow-color", theme.glow);
                Mod::get()->setSettingValue<bool>("custom-colors", true);
            }
            Mod::get()->setSettingValue<ccColor3B>(name, ccColor3B{c.r, c.g, c.b});
        });
        popup->show();
    }
    void onLineColor(CCObject*) { pickColor("line-color", THEMES[themeIndex()].line); }
    void onAccentColor(CCObject*) { pickColor("accent-color", THEMES[themeIndex()].accent); }
    void onResetColors(CCObject*) {
        Mod::get()->setSettingValue<bool>("custom-colors", false);
        Notification::create("Using theme colors", NotificationIcon::Info)->show();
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
