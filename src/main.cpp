#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/ui/TextInput.hpp>
#include <algorithm>
#include <sstream>

using namespace geode::prelude;

struct Input { int tick; bool down; int button; bool p1; };
enum class Mode { Off, Record, Play };

static Mode g_mode = Mode::Off;
static std::vector<Input> g_macro;
static size_t g_next = 0;
static bool g_injecting = false;
static bool g_noclip = false, g_auto = false, g_used = false;
static float g_speed = 1.f;
static std::string g_name = "macro";

static std::filesystem::path macroPath() {
    return Mod::get()->getSaveDir() / (g_name + ".xbot");
}

static void saveMacro() {
    std::ostringstream out;
    for (auto& i : g_macro)
        out << i.tick << ' ' << i.down << ' ' << i.button << ' ' << i.p1 << '\n';
    auto ok = utils::file::writeString(macroPath(), out.str()).isOk();
    Notification::create(ok ? "Saved" : "Save failed")->show();
}

static void loadMacro() {
    auto res = utils::file::readString(macroPath());
    if (!res) return Notification::create("No macro with that name")->show();
    std::istringstream in(res.unwrap());
    g_macro.clear();
    Input i;
    while (in >> i.tick >> i.down >> i.button >> i.p1) g_macro.push_back(i);
    Notification::create("Loaded")->show();
}

class $modify(GJBaseGameLayer) {
    void handleButton(bool down, int button, bool p1) {
        // ignore your taps during playback
        if (g_mode == Mode::Play && !g_injecting && PlayLayer::get()) return;
        GJBaseGameLayer::handleButton(down, button, p1);
        if (g_mode == Mode::Record && PlayLayer::get())
            g_macro.push_back({(int)m_gameState.m_currentProgress, down, button, p1});
    }

    void processCommands(float dt, bool halfTick, bool lastTick) {
        if (PlayLayer::get()) {
            int tick = m_gameState.m_currentProgress;
            g_injecting = true;
            if (g_mode == Mode::Play) {
                while (g_next < g_macro.size() && g_macro[g_next].tick <= tick) {
                    auto i = g_macro[g_next++];
                    this->handleButton(i.down, i.button, i.p1);
                }
            } else if (g_auto && tick % 12 == 0) {
                // autoclicker: toggles jump every 12 ticks, recorded if recording
                this->handleButton(tick % 24 == 0, 1, true);
            }
            g_injecting = false;
        }
        GJBaseGameLayer::processCommands(dt, halfTick, lastTick);
    }
};

class $modify(PlayLayer) {
    void resetLevel() {
        PlayLayer::resetLevel();
        int tick = m_gameState.m_currentProgress;
        g_used = g_mode != Mode::Off || g_noclip || g_auto || g_speed != 1.f;
        if (g_mode == Mode::Record) {
            // drop inputs after the checkpoint (or everything on a full restart)
            std::erase_if(g_macro, [tick](Input const& i) { return i.tick >= tick; });
        }
        g_next = std::lower_bound(g_macro.begin(), g_macro.end(), tick,
            [](Input const& i, int t) { return i.tick < t; }) - g_macro.begin();
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        if (g_noclip && object != m_anticheatSpike) return;
        PlayLayer::destroyPlayer(player, object);
    }

    // safe mode: treat the run as test mode so it isn't saved
    void levelComplete() {
        bool old = m_isTestMode;
        if (g_used) m_isTestMode = true;
        PlayLayer::levelComplete();
        m_isTestMode = old;
    }
};

class $modify(CCScheduler) {
    void update(float dt) {
        CCScheduler::update(PlayLayer::get() ? dt * g_speed : dt);
    }
};

class XBotPopup : public geode::Popup {
    CCLabelBMFont* m_status = nullptr;

    void refresh() {
        if (g_mode != Mode::Off || g_noclip || g_auto || g_speed != 1.f) g_used = true;
        char const* mode = g_mode == Mode::Record ? "Recording" : g_mode == Mode::Play ? "Playing" : "Off";
        m_status->setString(fmt::format("{} | {} inputs | {:.2f}x | Noclip {} | Auto {}",
            mode, g_macro.size(), g_speed, g_noclip ? "on" : "off", g_auto ? "on" : "off").c_str());
        m_status->limitLabelWidth(320.f, 0.5f, 0.1f);
    }

    void button(char const* text, float x, float y, std::function<void()> fn) {
        auto spr = ButtonSprite::create(text);
        spr->setScale(0.65f);
        auto btn = CCMenuItemExt::createSpriteExtra(spr, [this, fn](auto) { fn(); refresh(); });
        btn->setPosition({x, y});
        m_buttonMenu->addChild(btn);
    }

    bool init() {
        if (!Popup::init(360.f, 250.f)) return false;
        this->setTitle("XBot");

        auto input = TextInput::create(200.f, "Macro name");
        input->setString(g_name);
        input->setCallback([](std::string const& s) { g_name = s.empty() ? "macro" : s; });
        input->setPosition({180.f, 190.f});
        m_mainLayer->addChild(input);

        button("Record", 70, 150, [] { g_mode = Mode::Record; g_macro.clear(); Notification::create("Restart the level to record")->show(); });
        button("Play", 180, 150, [] { g_mode = Mode::Play; g_next = 0; Notification::create("Restart the level to play")->show(); });
        button("Stop", 290, 150, [] { g_mode = Mode::Off; });
        button("Save", 120, 115, [] { saveMacro(); });
        button("Load", 240, 115, [] { loadMacro(); });
        button("Speed -", 70, 80, [] { g_speed = std::max(0.25f, g_speed - 0.25f); });
        button("1x", 180, 80, [] { g_speed = 1.f; });
        button("Speed +", 290, 80, [] { g_speed = std::min(3.f, g_speed + 0.25f); });
        button("Noclip", 120, 45, [] { g_noclip = !g_noclip; });
        button("Autoclick", 240, 45, [] { g_auto = !g_auto; });

        m_status = CCLabelBMFont::create("", "bigFont.fnt");
        m_status->setPosition({180.f, 18.f});
        m_mainLayer->addChild(m_status);
        refresh();
        return true;
    }

public:
    static XBotPopup* create() {
        auto ret = new XBotPopup();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

class $modify(XBotPause, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        auto menu = this->getChildByID("right-button-menu");
        if (!menu) return;
        auto spr = ButtonSprite::create("XBot");
        spr->setScale(0.5f);
        menu->addChild(CCMenuItemExt::createSpriteExtra(spr, [](auto) { XBotPopup::create()->show(); }));
        menu->updateLayout();
    }
};
