// store_test: config.ini round trips, legacy keys, profiles and the INI reader's edge
// cases. Runs in a throwaway SMOOLY_HOME so it never touches real settings.
#include "store.h"
#include "ini.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#ifdef _WIN32
#  include <windows.h>
#  include <process.h>
#else
#  include <unistd.h>
#endif

static int g_fail = 0, g_n = 0;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static bool fileExists(const std::wstring& p) {
#ifdef _WIN32
    FILE* f = _wfopen(p.c_str(), L"rb");
#else
    FILE* f = std::fopen(toUtf8(p).c_str(), "rb");
#endif
    if (f) std::fclose(f);
    return f != nullptr;
}

static void writeFile(const std::wstring& p, const std::string& s) {
#ifdef _WIN32
    FILE* f = _wfopen(p.c_str(), L"wb");
#else
    FILE* f = std::fopen(toUtf8(p).c_str(), "wb");
#endif
    std::fwrite(s.data(), 1, s.size(), f); std::fclose(f);
}

int main() {
    char dir[256];
#ifdef _WIN32
    std::snprintf(dir, sizeof dir, "%s\\smooly-store-test-%d", std::getenv("TEMP") ? std::getenv("TEMP") : ".", (int)_getpid());
    _putenv_s("SMOOLY_HOME", dir);
#else
    std::snprintf(dir, sizeof dir, "/tmp/smooly-store-test-%d", (int)getpid());
    setenv("SMOOLY_HOME", dir, 1);
#endif

    // ---- Ini basics
    {
        Ini a;
        a.setInt(L"Scroll", L"speedPx", 222);
        a.setStr(L"exclude", L"e0", L"title:*Figma* — ünïcode");
        std::wstring p = cfgDir() + L"/t.ini";
        CHECK(a.save(p));
        Ini b; CHECK(b.load(p));
        CHECK(b.getInt(L"scroll", L"SPEEDPX", 0) == 222);                 // case-insensitive
        CHECK(b.getStr(L"EXCLUDE", L"e0") == L"title:*Figma* — ünïcode");  // UTF-8 round trip
        CHECK(b.getInt(L"scroll", L"missing", 7) == 7);
        writeFile(p, "\xEF\xBB\xBF[a]\r\nx = 12abc\r\ny=\r\n; note\r\n[b]\nz=-3\n");
        CHECK(b.load(p));
        CHECK(b.getInt(L"a", L"x", 0) == 12);                              // leading integer, like Win32
        CHECK(b.getInt(L"a", L"y", 5) == 0);                               // present but empty -> 0
        CHECK(b.getInt(L"b", L"z", 0) == -3);
        // UTF-16LE with BOM, as WritePrivateProfileStringW writes it
        std::string u16 = "\xFF\xFE";
        for (char c : std::string("[cursor]\r\ntheme=macOS Dark\r\n")) { u16 += c; u16 += '\0'; }
        writeFile(p, u16);
        CHECK(b.load(p));
        CHECK(b.getStr(L"cursor", L"theme") == L"macOS Dark");
    }

    // ---- first run seeds the default buttons
    LoadConfig();
    CHECK(g_firstRun);
    CHECK(g_maps.size() == 3 && g_maps[0].button == 3 && g_maps[0].drag == 7 && g_maps[0].act[T_GU] == 20
          && g_maps[1].button == 4 && g_maps[2].button == 5 && g_maps[2].scroll == 2);
    CHECK(g_profiles.size() == 1);

    // ---- round trip of every kind of field
    g_cfg.smoothness = 5; g_cfg.speedPx = 333; g_cfg.zoomSpeed = 65; g_cfg.reverse = 1; g_cfg.modAlt = 4;
    g_cfg.tpDir = 2; g_cfg.tpSpeed = 175; g_cfg.tpMods = 0;
    g_cfg.theme = L"macOS Dark"; g_cfg.exclude = { L"valorant.exe", L"class:SunAwtFrame" };
    g_cfg.exclMode = { kExclSmooth, kExclWholeNotch }; g_cfg.exclProf = { 0, 0 };
    BtnMap m; m.button = 3; m.mods = 1; m.name = L"Wheel"; m.act[T_CLICK] = ACT_SHORTCUT; m.key[T_CLICK] = (1 << 8) | 'T';
    m.act[T_SH0 + 3] = 4; m.txt[T_HOLD] = L"hello"; m.drag = 7; m.rep = 1;
    g_maps.push_back(m);
    SaveConfig();
    CHECK(!g_firstRun);
    LoadConfig();
    CHECK(g_cfg.smoothness == 5 && g_cfg.zoomSpeed == 65 && g_cfg.speedPx == 333 && g_cfg.reverse == 1 && g_cfg.modAlt == 4);
    CHECK(g_cfg.theme == L"macOS Dark");
    CHECK(g_cfg.tpDir == 2 && g_cfg.tpSpeed == 175 && g_cfg.tpMods == 0);   // trackpad settings
    CHECK(g_cfg.exclude.size() == 2 && g_cfg.exclMode[0] == kExclSmooth && g_cfg.exclMode[1] == kExclWholeNotch);
    CHECK(g_maps.size() == 4);
    if (g_maps.size() == 4) {
        CHECK(g_maps[0].act[T_GL] == 23 && g_maps[0].act[T_GR] == 22);   // default gestures survive a round trip
        const BtnMap& r = g_maps[3];
        CHECK(r.button == 3 && r.mods == 1 && r.name == L"Wheel");
        CHECK(r.act[T_CLICK] == ACT_SHORTCUT && r.key[T_CLICK] == ((1 << 8) | 'T'));
        CHECK(r.act[T_SH0 + 3] == 4 && r.txt[T_HOLD] == L"hello" && r.drag == 7 && r.rep == 1);
    }

    // ---- profiles: create (copy), swap, globals stay global, delete
    int k = CreateProfile(L"Games");
    CHECK(k == 1 && g_profiles.size() == 2);
    CHECK(SwapProfile(1));
    g_cfg.smoothness = 1; g_cfg.theme = L"Amber";            // smoothness is per profile, theme is global
    SaveConfig();
    CHECK(SwapProfile(0));
    CHECK(g_cfg.smoothness == 5);
    CHECK(g_cfg.theme == L"Amber");
    LoadConfig();
    CHECK(g_profiles.size() == 2 && g_profiles[1].name == L"Games" && g_profiles[1].cfg.smoothness == 1);
    CHECK(g_cfg.theme == L"Amber" && g_cfg.smoothness == 5);
    g_cfg.exclude.push_back(L"game.exe"); g_cfg.exclMode.push_back(kExclUseProfile); g_cfg.exclProf.push_back(g_profiles[1].id);
    CHECK(DeleteProfile(1));
    CHECK(g_profiles.size() == 1 && g_cfg.exclProf.back() == 0);

    // ---- a swap between an edit and its save keeps the edit (the app in front changed)
    k = CreateProfile(L"Work");
    CHECK(SwapProfile(k));
    g_cfg.speedPx = 555;
    CHECK(SwapProfile(0));                                   // before the 400 ms save
    SaveConfig();
    LoadConfig();
    CHECK(g_profiles.size() == 2 && g_profiles[1].cfg.speedPx == 555);
    CHECK(DeleteProfile(1));

    // ---- text with quotes and edge spaces comes back as written
    {
        BtnMap q; q.button = 6; q.act[T_CLICK] = 4;
        q.txt[T_CLICK] = L"\"C:\\Program Files\\x.exe\" --a \"b\"";
        q.txt[T_HOLD]  = L"  hi  ";
        g_maps.push_back(q);
        SaveConfig();
        LoadConfig();
        bool found = false;
        for (auto& r : g_maps) if (r.button == 6) {
            found = true;
            CHECK(r.txt[T_CLICK] == L"\"C:\\Program Files\\x.exe\" --a \"b\"");
            CHECK(r.txt[T_HOLD] == L"  hi  ");
        }
        CHECK(found);
    }

    // ---- 0.6.22's wheel-feel reset: once for a config saved by 0.4-0.6.21, never again
    writeFile(cfgPath(), "[scroll]\nsmoothness=5\nspeedPx=400\nglide=200\naccelAmt=30\nspeed=1\naccel=2\n");
    LoadConfig();
    CHECK(g_cfg.speedPx != 400 && g_cfg.glide == 100 && g_cfg.smoothness == 3);
    g_cfg.speedPx = 410; g_cfg.glide = 180;
    SaveConfig();
    LoadConfig();
    CHECK(g_cfg.speedPx == 410 && g_cfg.glide == 180);

    // ---- an emptied config.ini comes back from .bak, and doesn't overwrite it
    g_cfg.speedPx = 222; SaveConfig(); SaveConfig();          // the second save backs up the first
    writeFile(cfgPath(), "");
    LoadConfig();
    CHECK(g_cfg.speedPx == 222 && !g_firstRun);

    // ---- legacy migrations (0.3.x keys)
    writeFile(cfgPath(), "[scroll]\nenabled=0\nspeed=3\naccel=1\nctrlTurbo=1\nhorizontal=0\n[buttons]\ncount=1\nb0=4\ngu0=1\n");
    LoadConfig();
    CHECK(g_cfg.scrollOn == 0 && g_cfg.enabled == 1);       // old "enabled" was the smooth-scroll switch
    CHECK(g_cfg.speedPx == 360);
    CHECK(g_cfg.modCtrl == 1);
    CHECK(g_cfg.tilt == 1);
    CHECK(g_maps.size() == 1 && g_maps[0].act[T_GU] == kGestureToAction[1]);

    // ---- shake size: the old three steps become a percentage, and back for older smooly
    writeFile(cfgPath(), "[pointer]\nshakeSize=2\n");
    LoadConfig();
    CHECK(g_cfg.shakeZoom == 320);                          // "Large" was 3.2x
    g_cfg.shakeZoom = 450;
    SaveConfig();
    LoadConfig();
    CHECK(g_cfg.shakeZoom == 450 && g_cfg.shakeSize == 2);  // nearest old step written alongside
    writeFile(cfgPath(), "[pointer]\nshakeZoom=9000\n");
    LoadConfig();
    CHECK(g_cfg.shakeZoom == kShakeZoomMax);

    // ---- shake motion blur: on by default, saved and read back, global like the rest of shake
    CHECK(g_cfg.shakeBlur == 1);                            // the file above doesn't mention it
    g_cfg.shakeBlur = 0;
    SaveConfig();
    LoadConfig();
    CHECK(g_cfg.shakeBlur == 0);
    writeFile(cfgPath(), "[pointer]\nshakeBlur=7\n");
    LoadConfig();
    CHECK(g_cfg.shakeBlur == 1);                            // anything non-zero is on
    {
        Config a, b; a.shakeBlur = 0; b.shakeBlur = 1;
        copyGlobals(b, a);
        CHECK(b.shakeBlur == 0);
    }

    // ---- import refuses a stranger's ini
    std::wstring junk = cfgDir() + L"/junk.ini", err;
    writeFile(junk, "[foo]\nbar=1\n");
    CHECK(!ImportSettings(junk, &err) && !err.empty());

    // ---- reset all: defaults everywhere, profiles gone, login item kept, old file as .bak
    {
        LoadConfig();
        g_cfg.smoothness = 5; g_cfg.shakeZoom = 450; g_cfg.theme = L"Mint"; g_cfg.startup = 1;
        g_cfg.exclude = { L"*figma*" }; g_cfg.exclMode = { 1 }; g_cfg.exclProf = { 0 };
        g_maps.clear();
        CHECK(CreateProfile(L"Games") >= 0);
        SaveConfig();
        int profId = g_profiles.size() > 1 ? g_profiles[1].id : 0;
        CHECK(profId > 0 && fileExists(profPath(profId)));
        std::wstring e2;
        CHECK(ResetSettings(&e2));
        Config def;
        std::vector<BtnMap> defMaps; DefaultMaps(defMaps);
        CHECK(g_cfg.smoothness == def.smoothness && g_cfg.shakeZoom == 240 && g_cfg.theme.empty());
        CHECK(g_cfg.exclude.empty() && g_profiles.size() == 1);
        CHECK(g_maps.size() == defMaps.size());
        CHECK(g_cfg.startup == 1);
        CHECK(!fileExists(profPath(profId)));
        CHECK(fileExists(cfgPath() + L".bak") && !g_firstRun);
    }

    // ---- one-shot flags: set once, saved, survive a reload and a later settings save
    {
        LoadConfig();
        CHECK(FlagSetOnce(L"warned", L"Logi Options+"));
        CHECK(!FlagSetOnce(L"warned", L"Logi Options+"));
        LoadConfig();
        CHECK(FlagGet(L"warned", L"Logi Options+"));
        g_cfg.smoothness = 2;
        SaveConfig();
        LoadConfig();
        CHECK(FlagGet(L"warned", L"Logi Options+") && g_cfg.smoothness == 2);
    }

    // ---- saves built under the lock and written later: the newest snapshot of a file
    // wins even when an older one reaches the writer after it
    {
        LoadConfig();
        g_cfg.smoothness = 1;
        PendingSave older = BuildSave();
        g_cfg.smoothness = 4;
        PendingSave newer = BuildSave();
        WriteSave(newer);
        WriteSave(older);                                   // lost the race: must not put 1 back
        LoadConfig();
        CHECK(g_cfg.smoothness == 4);
    }

    // ---- the active profile's file is merged off the lock: keys smooly doesn't model survive
    {
        LoadConfig();
        int k = CreateProfile(L"Work");
        CHECK(k == 1);
        std::wstring pp = profPath(g_profiles[1].id);
        Ini pf; CHECK(pf.load(pp));
        pf.setStr(L"extra", L"note", L"keep me");
        CHECK(pf.save(pp));
        CHECK(SwapProfile(1));
        g_cfg.smoothness = 3;
        PendingSave ps = BuildSave();
        CHECK(ps.profiles.size() == 1 && ps.profiles[0].path == pp);   // no disk read while building
        WriteSave(ps);
        Ini back; CHECK(back.load(pp));
        CHECK(back.getStr(L"extra", L"note") == L"keep me" && back.getInt(L"scroll", L"smoothness", 0) == 3);
        CHECK(SwapProfile(0));
        CHECK(DeleteProfile(1));
        CHECK(!fileExists(pp));
    }

    // ---- an import makes every snapshot built before it stale
    {
        LoadConfig();
        g_cfg.smoothness = 5;
        SaveConfig();
        std::wstring bk = cfgDir() + L"/backup.ini";
        CHECK(ExportSettings(bk));
        g_cfg.smoothness = 1;
        PendingSave stale = BuildSave();                   // built before the import
        std::wstring e3;
        CHECK(ImportSettings(bk, &e3));
        CHECK(g_cfg.smoothness == 5);
        WriteSave(stale);                                  // arrives late: dropped
        LoadConfig();
        CHECK(g_cfg.smoothness == 5);
    }

    // ---- wildcard rules
    CHECK(wildMatch(L"*figma*", L"Untitled - Figma Desktop"));
    CHECK(wildMatch(L"steam_app_*", L"steam_app_570"));
    CHECK(!wildMatch(L"steam_app_?", L"steam_app_570"));
    CHECK(isDeviceRule(L"DEVICE:VID_046D&PID_C52B") && !isDeviceRule(L"device:"));

    std::printf("%d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
