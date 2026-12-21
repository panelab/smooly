// store.h: smooly's settings, shared by both engines and the Qt app.
//
// The live settings are plain globals (g_cfg / g_maps) because the input engines read them
// from their hook / event threads on every wheel notch: a lookup through an object graph
// there costs more than the lock. Writers take g_mutex; the engine's hot path reads under
// the same lock.
//
// On disk it is config.ini (plus profile-<id>.ini per extra profile) in
//   Windows  %APPDATA%\smooly\            (unchanged from the Win32-only releases)
//   Linux    $XDG_CONFIG_HOME/smooly/     (~/.config/smooly/)
// SMOOLY_HOME overrides the directory, so tests and benchmarks never touch real settings.
#pragma once
#include <mutex>
#include <string>
#include <vector>
#include <atomic>
#include "config.h"
#include "ini.h"

// A profile is a full set of scroll, pointer-speed and button settings. Profile 0 is the
// main one and lives in config.ini; the rest live in profile-<id>.ini next to it. Settings
// that describe the machine rather than a way of working (themes, startup, the Apps list
// itself) are global and never change with the profile (see copyGlobals).
struct Profile {
    int id = 0; std::wstring name; Config cfg; std::vector<BtnMap> maps;
    bool unsaved = false;   // swapped out with edits a pending save may not have written yet
};

extern std::mutex           g_mutex;        // guards g_cfg, g_maps, g_profiles and the engines' physics state
extern Config               g_cfg;          // live settings (the active profile + globals)
extern std::vector<BtnMap>  g_maps;         // live registered buttons
extern std::vector<Profile> g_profiles;     // [0] = main
extern int                  g_activeProf;   // index whose settings are live in g_cfg / g_maps
extern int                  g_nextProfId;
extern bool                 g_firstRun;     // no config.ini existed at launch
extern std::atomic<int>     g_exclGen;      // bumped whenever the Apps list changes (invalidates caches)

inline int clampIdx(int v, int n, int def) { return (v >= 0 && v < n) ? v : def; }

std::wstring cfgDir();                      // created on first use
// Cursor themes smooly draws from its vectors or downloads, one folder per theme (Windows
// %LOCALAPPDATA%\smooly\cursors: machine-local, rebuilt if lost). Under SMOOLY_HOME it is
// SMOOLY_HOME/cursors-cache, so tests never touch the real one. Created on first use.
std::wstring cursorCacheDir();
std::wstring cfgPath();                     // config.ini
std::wstring profPath(int id);
std::wstring profileName(int id);
void copyGlobals(Config& dst, const Config& src);

// Load / save everything. LoadConfig replaces g_cfg, g_maps and g_profiles and resets the
// active profile to Main. It reads the disk, so it belongs before the engine starts (or
// under g_mutex before any engine thread exists, as WinEngine::start does).
void LoadConfig();
void SaveConfig();                          // = WriteSave(BuildSave()); keeps config.ini.bak
// Saving in two halves, so the disk is never touched while g_mutex is held (the input
// hooks wait on that lock): BuildSave() snapshots in memory and must run under g_mutex,
// WriteSave() does the file I/O and must run without it (from any thread). Writes are
// serialised, and a snapshot that reaches a file after a newer one is dropped, so the
// newest settings always win.
struct PendingSave {
    struct ProfileFile { std::wstring path; Config cfg; std::vector<BtnMap> maps; };
    std::vector<std::pair<std::wstring, Ini>> files;   // written as they are
    std::vector<ProfileFile> profiles;                 // merged into the file on disk (keeps keys smooly doesn't model)
    std::vector<std::wstring> remove;                  // files to delete
    bool backup = true;                                // keep the previous config.ini as config.ini.bak
    unsigned long long seq = 0;                        // snapshot order, set under g_mutex
};
PendingSave BuildSave();
void WriteSave(const PendingSave& ps);
// The buttons a new install (or Restore Defaults) starts with: Back as is; Forward held:
// scroll = zoom, drag = pan; middle held and flicked: up Mission Control / Task View,
// down App windows (macOS) or Show desktop, sideways to the next desktop like a trackpad swipe.
void DefaultMaps(std::vector<BtnMap>& maps);
void LoadProfile(const std::wstring& path, Config& c, std::vector<BtnMap>& maps, bool main);
void SaveProfile(const std::wstring& path, const Config& c, const std::vector<BtnMap>& maps);

// Swap the live settings for profile k (under g_mutex). Returns false when k is already live.
bool SwapProfile(int k);
// Profile edits. They save immediately: g_mutex is taken for the change in memory and let
// go before the disk is written, so call them without it.
int  CreateProfile(const std::wstring& name);        // a copy of the active one; returns its index
void RenameProfile(int k, const std::wstring& name);
bool DeleteProfile(int k);                           // k > 0; apps using it fall back to Main

// One-shot flags kept in config.ini ([suggested], [warned], [logitech] "seen ..."):
// "have we already told the user about this?". FlagGet runs under g_mutex. FlagSetOnce
// sets the flag and saves it, returning false if it was set already; it takes g_mutex
// itself and writes config.ini after letting go, so call it without the lock.
bool FlagGet(const wchar_t* sec, const std::wstring& key);
bool FlagSetOnce(const wchar_t* sec, const std::wstring& key);

// Backup / restore: the backup is config.ini itself; extra profiles travel next to it as
// <name>-profile-<id>.ini. Import refuses a file that isn't a smooly config. Export,
// import and reset take g_mutex only to snapshot or swap the settings in memory, never
// across file I/O, so call them without it.
bool ExportSettings(const std::wstring& file);
bool ImportSettings(const std::wstring& file, std::wstring* err);
// Every setting back to how a fresh install starts: scrolling, buttons, pointer, cursor
// theme, the Apps list and all profiles. Kept: whether smooly starts at login (the OS's
// own login item, not a setting). The previous config.ini stays as config.ini.bak.
bool ResetSettings(std::wstring* err);

// Which profile should be live: a tray pin, else the settings window's own choice while
// it is in front, else the app in front's rule, else the mouse in use, else Main.
struct ProfileRules {
    int  pin = -1;          // tray: pinned profile index (-1 = follow the Apps list)
    int  edit = 0;          // the profile the settings window shows (and edits)
    bool uiFront = false;   // the settings window is in front
    int  fg = -1;           // profile the app in front asks for (-1 none)
    int  dev = -1;          // profile the mouse in use asks for (-1 none)
    // Last foreground match, captured by the platform matcher under g_mutex.
    std::wstring app, pattern;
    int flags = 0;
    void recordMatch(const std::wstring& id, int index, int bits) {
        app = id;
        pattern = index >= 0 && index < int(g_cfg.exclude.size()) ? g_cfg.exclude[index] : L"";
        flags = bits;
    }
    int wanted() const {
        if (pin >= 0) return pin;
        if (uiFront) return edit;
        if (fg >= 0) return fg;
        if (dev >= 0) return dev;
        return 0;
    }
};
extern ProfileRules g_rules;

// The profile the settings window edits need not be live (a tray pin, or the app in front
// while the window is open behind it). Its settings: g_cfg / g_maps while it is live, else
// its stored copy, whose global fields (copyGlobals) are stale: those stay in g_cfg.
// Under g_mutex.
inline bool editLive() { return g_rules.edit == g_activeProf || g_rules.edit < 0 || g_rules.edit >= int(g_profiles.size()); }
inline Config& editCfg() { return editLive() ? g_cfg : g_profiles[g_rules.edit].cfg; }
inline std::vector<BtnMap>& editMaps() { return editLive() ? g_maps : g_profiles[g_rules.edit].maps; }

// Wildcard match (* and ?), case-insensitive. Shared by the Apps list on both platforms.
bool wildMatch(const wchar_t* pat, const wchar_t* s);
bool isDeviceRule(const std::wstring& e);   // "device:VID_046D&PID_C52B" (Windows) / "device:<evdev name>" (Linux)
