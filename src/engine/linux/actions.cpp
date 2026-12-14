#include "actions.h"
#include <chrono>
#include "hypr.h"
#include "keys.h"
#include "config.h"
#include "ini.h"
#include <cerrno>
#include <cwctype>
#include <thread>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

namespace smooly { namespace lnx {

namespace {
input_event mk(int type, int code, int value) {
    input_event e{}; e.type = (uint16_t)type; e.code = (uint16_t)code; e.value = value; return e;
}
const int kModKeys[4] = { KEY_LEFTCTRL, KEY_LEFTSHIFT, KEY_LEFTALT, KEY_LEFTMETA };   // bits 1 2 4 8
int modBit(int code) {
    switch (code) {
    case KEY_LEFTCTRL: case KEY_RIGHTCTRL: return 1;
    case KEY_LEFTSHIFT: case KEY_RIGHTSHIFT: return 2;
    case KEY_LEFTALT: case KEY_RIGHTALT: return 4;
    case KEY_LEFTMETA: case KEY_RIGHTMETA: return 8;
    }
    return 0;
}
int btnCode(int b) {
    switch (b) { case 1: return BTN_LEFT; case 2: return BTN_RIGHT; case 3: return BTN_MIDDLE; case 4: return BTN_SIDE; case 5: return BTN_EXTRA; }
    return 0;
}
std::wstring trimWs(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}
} // namespace

void spawnDetached(const std::vector<std::string>& argv) {
    if (argv.empty()) return;
    // Everything the child needs is built before fork: after it only async-signal-safe calls.
    std::vector<char*> av;
    for (auto& a : argv) av.push_back(const_cast<char*>(a.c_str()));
    av.push_back(nullptr);
    pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {
        setsid();
        if (fork() != 0) _exit(0);
        // Our evdev and uinput fds are O_CLOEXEC; close anything the host app left open too,
        // so a long-lived child can never keep a grab (or a socket) alive after we exit.
#ifdef SYS_close_range
        syscall(SYS_close_range, 3, ~0U, 0);
#endif
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); }
        signal(SIGPIPE, SIG_DFL);
        execvp(av[0], av.data());
        _exit(127);
    }
    int st; while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
}

// ---- primitives ---------------------------------------------------------------------
void Actions::button(int b, bool down) {
    int c = btnCode(b); if (!c) return;
    input_event ev[2] = { mk(EV_KEY, c, down ? 1 : 0), mk(EV_SYN, SYN_REPORT, 0) };
    out_->pointer(ev, 2);
}
void Actions::click(int b) {
    int c = btnCode(b); if (!c) return;
    input_event ev[4] = { mk(EV_KEY, c, 1), mk(EV_SYN, SYN_REPORT, 0), mk(EV_KEY, c, 0), mk(EV_SYN, SYN_REPORT, 0) };
    out_->pointer(ev, 4);
}
void Actions::key(int code, bool down) {
    if (!code) return;
    input_event ev[2] = { mk(EV_KEY, code, down ? 1 : 0), mk(EV_SYN, SYN_REPORT, 0) };
    out_->keyboard(ev, 2);
    if (int b = modBit(code)) { if (down) held_.fetch_or(b); else held_.fetch_and(~b); }
}
void Actions::tap(int code) {
    if (!code) return;
    input_event ev[4] = { mk(EV_KEY, code, 1), mk(EV_SYN, SYN_REPORT, 0), mk(EV_KEY, code, 0), mk(EV_SYN, SYN_REPORT, 0) };
    out_->keyboard(ev, 4);
}
// Hold the modifiers, tap the key, release in reverse order. The modifiers get their own
// frame first, so every client sees them down before the key arrives.
void Actions::chord(int mods, int code) {
    if (!code) return;
    input_event ev[16]; int n = 0;
    for (int i = 0; i < 4; i++) if (mods & (1 << i)) ev[n++] = mk(EV_KEY, kModKeys[i], 1);
    if (n) ev[n++] = mk(EV_SYN, SYN_REPORT, 0);
    ev[n++] = mk(EV_KEY, code, 1); ev[n++] = mk(EV_SYN, SYN_REPORT, 0);
    ev[n++] = mk(EV_KEY, code, 0); ev[n++] = mk(EV_SYN, SYN_REPORT, 0);
    bool any = false;
    for (int i = 3; i >= 0; i--) if (mods & (1 << i)) { ev[n++] = mk(EV_KEY, kModKeys[i], 0); any = true; }
    if (any) ev[n++] = mk(EV_SYN, SYN_REPORT, 0);
    out_->keyboard(ev, n);
}
void Actions::combo(int packed) {
    if (!packed) return;
    chord((packed >> 8) & 15, vkToKey(packed & 0xFF));
}
void Actions::typeText(const std::wstring& s) {
    int sent = 0;
    for (wchar_t c : s) {
        bool shift = false;
        int k = charToKey(c, &shift);
        if (!k) continue;          // outside a US layout: skipped rather than typed wrong
        chord(shift ? 2 : 0, k);
        // A compositor's evdev buffer holds ~64 events: pace long text so none are dropped.
        if (++sent % 4 == 0) usleep(1500);
    }
}
void Actions::zoom(int units) {
    if (!units) return;
    zoomLo_ += units;
    int d = (int)(zoomLo_ / 120.0); zoomLo_ -= d * 120.0;
    input_event ev[6]; int n = 0;
    bool wrap = !(held_.load() & 1);
    // Ctrl and the wheel go out on two virtual devices, which the compositor may read in
    // either order: give Ctrl a moment to land first, and the wheel one before letting go
    // (this runs on the action thread, never the input or frame thread).
    if (wrap) {
        ev[n++] = mk(EV_KEY, KEY_LEFTCTRL, 1); ev[n++] = mk(EV_SYN, SYN_REPORT, 0); out_->keyboard(ev, n); n = 0;
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    ev[n++] = mk(EV_REL, REL_WHEEL_HI_RES, units);
    if (d) ev[n++] = mk(EV_REL, REL_WHEEL, d);
    ev[n++] = mk(EV_SYN, SYN_REPORT, 0);
    out_->pointer(ev, n);
    if (wrap) {
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        n = 0; ev[n++] = mk(EV_KEY, KEY_LEFTCTRL, 0); ev[n++] = mk(EV_SYN, SYN_REPORT, 0); out_->keyboard(ev, n);
    }
}
void Actions::releaseHeld() {
    int h = held_.exchange(0);
    for (int i = 0; i < 4; i++) if (h & (1 << i)) {
        input_event ev[2] = { mk(EV_KEY, kModKeys[i], 0), mk(EV_SYN, SYN_REPORT, 0) };
        out_->keyboard(ev, 2);
    }
}

// "Open program or URL": a URL or a document goes to xdg-open; anything else is run as a
// command line (so `"/opt/My App/app" --flag` works the way it did on Windows).
void Actions::openTarget(const std::wstring& t) {
    std::string s = toUtf8(trimWs(t));
    if (s.empty()) return;
    struct stat st;
    bool url = s.find("://") != std::string::npos || s.compare(0, 7, "mailto:") == 0;
    bool doc = !url && ::stat(s.c_str(), &st) == 0 && (S_ISDIR(st.st_mode) || access(s.c_str(), X_OK) != 0);
    if (url || doc) spawnDetached({ "xdg-open", s });
    else spawnDetached({ "/bin/sh", "-c", s });
}

// ---- the action table ---------------------------------------------------------------
void Actions::perform(int a, int packed, const std::wstring& text) {
    switch (a) {
    case 0: case 6: return;                                   // Default (handled by the caller) / None
    case 1: click(3); return;                                 // Middle click
    case 2: chord(1, KEY_C); return;
    case 3: chord(1, KEY_V); return;
    case 4: click(4); return;                                 // Back: BTN_SIDE, what every Linux browser reads as back
    case 5: click(5); return;
    case ACT_NATIVE_LEFT: click(1); return;
    case ACT_NATIVE_RIGHT: click(2); return;
    case ACT_SHORTCUT: combo(packed); return;
    case ACT_TEXT: typeText(text); return;
    case ACT_OPEN: openTarget(text); return;
    case ACT_RUN: { std::string s = toUtf8(text); if (!s.empty()) spawnDetached({ "/bin/sh", "-c", s }); return; }
    case ACT_MACRO: runMacro(text); return;
    case 10: tap(KEY_LEFTCTRL); return;                       // Hold <mod> as a Double / Triple: a tap
    case 11: tap(KEY_LEFTSHIFT); return;
    case 12: tap(KEY_LEFTALT); return;
    case 13: tap(KEY_LEFTMETA); return;
    }
    system(a);
}

void Actions::system(int a) {
    const bool h = hypr_;
    switch (a) {
    case 14: tap(KEY_VOLUMEUP); break;
    case 15: tap(KEY_VOLUMEDOWN); break;
    case 16: tap(KEY_MUTE); break;
    case 17: tap(KEY_PLAYPAUSE); break;
    case 18: tap(KEY_NEXTSONG); break;
    case 19: tap(KEY_PREVIOUSSONG); break;
    case 20: if (h) hypr::dispatch("hyprexpo:expo toggle"); else tap(KEY_LEFTMETA); break;   // overview (GNOME / KDE: Super)
    case 21: if (h) hypr::dispatch("workspace empty"); else chord(8, KEY_D); break;          // show desktop
    case 22: if (h) hypr::dispatch("workspace e-1"); else chord(1 | 4, KEY_LEFT); break;     // workspace left
    case 23: if (h) hypr::dispatch("workspace e+1"); else chord(1 | 4, KEY_RIGHT); break;
    case 24: if (h) hypr::dispatch("focuscurrentorlast"); else chord(4, KEY_TAB); break;     // last app
    case 25: chord(1, KEY_W); break;                          // close tab
    case 26: chord(1 | 2, KEY_T); break;                      // reopen closed tab
    case 27: chord(1, KEY_T); break;                          // new tab
    case 28: tap(KEY_F5); break;                              // refresh
    case 29: if (!h) chord(8, KEY_H); break;                  // minimize: Hyprland has no minimized state
    case 30: if (h) hypr::dispatch("fullscreen 1"); else chord(8, KEY_UP); break;            // maximize / restore
    case 31: tap(KEY_SYSRQ); break;                           // screenshot: Print, which every desktop binds
    case 32: spawnDetached({ "loginctl", "lock-session" }); break;
    case 33: chord(1, KEY_X); break;
    case 34: chord(1, KEY_Z); break;
    case 35: chord(1 | 2, KEY_Z); break;                      // redo: Ctrl+Shift+Z is the Linux convention
    case 36: chord(1, KEY_A); break;
    case 37: zoom(120); break;
    case 38: zoom(-120); break;
    case 39: if (h) hypr::dispatch("killactive"); else chord(4, KEY_F4); break;              // close window
    case 40: break;                                           // clipboard history: no common Linux shortcut
    case 41: break;                                           // emoji panel: depends on the input method
    case 42: if (h) hypr::dispatch("movewindow l"); else chord(8, KEY_LEFT); break;          // snap left
    case 43: if (h) hypr::dispatch("movewindow r"); else chord(8, KEY_RIGHT); break;
    case 44: if (h) hypr::dispatch("movewindow mon:+1"); else chord(2 | 8, KEY_RIGHT); break;
    case 45: tap(KEY_LEFTMETA); break;                        // start menu / launcher
    case 46: if (!h) chord(8, KEY_V); break;                  // notifications (GNOME); Hyprland has none built in
    case 47: tap(KEY_PAGEUP); break;
    case 48: tap(KEY_PAGEDOWN); break;
    case 49: tap(KEY_HOME); break;
    case 50: tap(KEY_END); break;
    case 51: tap(KEY_UP); break;
    case 52: tap(KEY_DOWN); break;
    case 53: tap(KEY_LEFT); break;
    case 54: tap(KEY_RIGHT); break;
    case ACT_SPEEDCYCLE: break;                               // pointer speed belongs to the compositor on Linux
    case ACT_MICMUTE: tap(KEY_MICMUTE); break;
    case ACT_AUDIOOUT: break;                                 // no portable "next output" without a sound-server client
    case ACT_BRIGHTUP: tap(KEY_BRIGHTNESSUP); break;
    case ACT_BRIGHTDN: tap(KEY_BRIGHTNESSDOWN); break;
    case 102: chord(1, KEY_TAB); break;                       // next tab
    case 103: chord(1 | 2, KEY_TAB); break;                   // previous tab
    }
}

// ---- macros: the Windows syntax (keys and shortcuts, "text", wait 200, clicks,
// open / run) on a thread of its own so waits never stall other actions. One at a time.
void Actions::runMacro(const std::wstring& text) {
    if (macroBusy_.exchange(true)) return;
    std::shared_ptr<Actions> self = shared_from_this();
    std::thread([self, text]() {
        std::vector<std::wstring> steps; std::wstring cur; bool q = false;
        for (wchar_t c : text) {
            if (c == L'"') q = !q;
            if (!q && (c == L',' || c == L';' || c == L'\n')) { steps.push_back(trimWs(cur)); cur.clear(); continue; }
            cur += c;
        }
        steps.push_back(trimWs(cur));
        auto unq = [](std::wstring t) { t = trimWs(t); if (t.size() >= 2 && t.front() == L'"' && t.back() == L'"') t = t.substr(1, t.size() - 2); return t; };
        for (const std::wstring& st : steps) {
            if (st.empty()) continue;
            std::wstring lo = st; for (auto& c : lo) c = (wchar_t)towlower((wint_t)c);
            if (st[0] == L'"') { self->typeText(unq(st)); continue; }
            if (!lo.compare(0, 5, L"type ")) { self->typeText(unq(st.substr(5))); continue; }
            if (!lo.compare(0, 5, L"wait ") || (lo.size() > 2 && !lo.compare(lo.size() - 2, 2, L"ms") && iswdigit((wint_t)lo[0]))) {
                int ms = (int)std::wcstol(lo.c_str() + (iswdigit((wint_t)lo[0]) ? 0 : 5), nullptr, 10);
                if (ms > 0) usleep((useconds_t)(ms > 60000 ? 60000 : ms) * 1000);
                continue;
            }
            if (!lo.compare(0, 5, L"open ")) { self->openTarget(trimWs(st.substr(5))); continue; }
            if (!lo.compare(0, 4, L"run ")) { std::string s = toUtf8(trimWs(st.substr(4))); if (!s.empty()) spawnDetached({ "/bin/sh", "-c", s }); continue; }
            if (lo == L"click" || lo == L"left click") { self->click(1); continue; }
            if (lo == L"double click") { self->click(1); self->click(1); continue; }
            if (lo == L"right click" || lo == L"rightclick") { self->click(2); continue; }
            if (lo == L"middle click" || lo == L"middleclick") { self->click(3); continue; }
            if (lo == L"back") { self->click(4); continue; }
            if (lo == L"forward") { self->click(5); continue; }
            // A key or a shortcut: every part but the last is held while the last is tapped.
            std::vector<int> keys; size_t p0 = 0; bool bad = false;
            while (p0 <= lo.size()) {
                size_t pl = lo.find(L'+', p0 + (p0 < lo.size() && lo[p0] == L'+' ? 1 : 0));
                std::wstring part = trimWs(lo.substr(p0, pl == std::wstring::npos ? std::wstring::npos : pl - p0));
                int k = vkToKey(vkFromName(part));
                if (!k) { bad = true; break; }
                keys.push_back(k);
                if (pl == std::wstring::npos) break;
                p0 = pl + 1;
            }
            if (bad || keys.empty()) continue;      // unknown step: skip it rather than guess
            for (int k : keys) self->key(k, true);
            for (size_t i = keys.size(); i-- > 0;) self->key(keys[i], false);
            usleep(15000);                           // let the target app process the shortcut
        }
        self->macroBusy_.store(false);
    }).detach();
}

}} // namespace smooly::lnx
