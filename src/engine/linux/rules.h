// rules.h: matching the Apps list against the window in front and the mouse in use.
#pragma once
#include <string>
#include "store.h"
#include "ini.h"

namespace smooly { namespace lnx {

// First Apps-list entry (not a device: rule) matching the window: a bare pattern matches
// the window class, "class:" and "title:" say which one explicitly. -1 = none.
inline int ruleIndexFor(const Config& c, const std::wstring& cls, const std::wstring& title) {
    if (cls.empty() && title.empty()) return -1;
    for (size_t i = 0; i < c.exclude.size(); i++) {
        const std::wstring& e = c.exclude[i];
        bool hit;
        if (e.size() > 6 && iequals(e.substr(0, 6), L"class:"))      hit = wildMatch(e.c_str() + 6, cls.c_str());
        else if (e.size() > 6 && iequals(e.substr(0, 6), L"title:")) hit = wildMatch(e.c_str() + 6, title.c_str());
        else if (isDeviceRule(e)) hit = false;
        else hit = !cls.empty() && wildMatch(e.c_str(), cls.c_str());
        if (hit) return (int)i;
    }
    return -1;
}
// What the app in front opted out of: 1 scrolling, 2 buttons (3 = everything), 4 whole
// notches. With "Only in listed apps" anything not on the list is left alone entirely.
inline int exclFlagsFor(const Config& c, int idx, bool known) {
    if (!known) return 0;
    if (idx < 0) return c.onlyListed ? 3 : 0;
    int md = idx < (int)c.exclMode.size() ? c.exclMode[idx] : 0;
    return md == 0 ? 3 : md == 1 ? 1 : md == 2 ? 2 : md == kExclWholeNotch ? 4 : 0;
}
// g_profiles index of the profile an entry asks for (kExclUseProfile), else -1. Under g_mutex.
inline int profileFor(const Config& c, int idx) {
    if (idx < 0 || idx >= (int)c.exclMode.size() || c.exclMode[idx] != kExclUseProfile) return -1;
    int id = idx < (int)c.exclProf.size() ? c.exclProf[idx] : 0;
    for (size_t k = 0; k < g_profiles.size(); k++) if (g_profiles[k].id == id) return (int)k;
    return -1;
}
// The profile a mouse asks for: a "device:<evdev name>" entry set to use a profile.
inline int deviceProfileFor(const Config& c, const std::wstring& name) {
    for (size_t i = 0; i < c.exclude.size(); i++)
        if (isDeviceRule(c.exclude[i]) && wildMatch(c.exclude[i].c_str() + 7, name.c_str())) return profileFor(c, (int)i);
    return -1;
}

}} // namespace smooly::lnx
