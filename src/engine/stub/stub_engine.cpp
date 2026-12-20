// stub_engine.cpp: an engine that touches no input device. Built with -DSMOOLY_STUB_ENGINE=ON
// for UI work and UI tests in CI (headless runners have no mouse to grab). Every platform
// capability is reported on, so every control on every page gets built and exercised.
#include "engine.h"
#include "store.h"
#include <cstdlib>

namespace {
class StubEngine : public smooly::Engine {
public:
    bool start(const smooly::EngineEvents& ev, std::wstring*) override { ev_ = ev; return true; }
    void stop() override {}
    smooly::Capabilities caps() const override {
        smooly::Capabilities c;
        c.trackpadDir = c.trackpadSpeed = c.trackpadMods = true;
        c.pointerSpeed = c.pointerCurve = c.cursorThemes = c.shake = c.shakeBlur = c.logitech = c.touchRotate = true;
        c.windowRules = c.deviceRules = c.autoUpdate = c.wholeNotch = true;
        c.appRuleHint = L"program name";
        return c;
    }
    std::wstring platformName() const override { return L"Test"; }
    void settingsChanged() override {}
    void setMaster(bool) override {}
    void reloadAll() override {}
    void setCapture(bool) override {}
    void applyProfileRules() override {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (SwapProfile(g_rules.wanted()) && ev_.profileChanged) ev_.profileChanged();
    }
    std::vector<smooly::DeviceInfo> mice() override { return { { L"Test Mouse", L"VID_046D&PID_C52B", true } }; }
    std::vector<std::wstring> runningApps() override { return { L"firefox", L"code", L"blender" }; }
    std::wstring frontApp() override { return L"firefox"; }
    std::vector<std::wstring> cursorThemes() override { return { L"System default", L"macOS Light", L"macOS Dark" }; }
    smooly::InputHealth inputHealth() override {
        smooly::InputHealth h;
        h.running = h.mouse = h.keyboard = true;
        return h;
    }
    std::wstring status() override { return L"Test engine: no input devices are touched."; }
    // SMOOLY_FAKE_PROBLEM=1: show the "can't read your mouse" banner (UI tests, screenshots).
    smooly::EngineProblem problem() override {
        smooly::EngineProblem p;
        if (!std::getenv("SMOOLY_FAKE_PROBLEM")) return p;
        p.text = L"smooly can't read Logitech MX Master 3, so scrolling, acceleration and buttons pass through unchanged. "
                 L"Allow access lets you (not other users) read mice, not keyboards; it asks for your password once and works right away.";
        p.command = L"sudo sh -c '...'";
        p.fixScript = L"true";
        return p;
    }
    bool isStartupOn() override { return false; }
    void setStartup(bool) override {}
private:
    smooly::EngineEvents ev_;
};
}

std::unique_ptr<smooly::Engine> smooly::createEngine() { return std::make_unique<StubEngine>(); }
#ifdef __linux__
namespace smooly { void migrateLegacyLinuxConfig() {} }
#endif
