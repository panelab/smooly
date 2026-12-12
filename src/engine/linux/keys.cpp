#include "keys.h"
#include <linux/input-event-codes.h>
#include <cwctype>

namespace smooly { namespace lnx {

int vkToKey(int vk) {
    static const int kLetters[26] = {
        KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M,
        KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z };
    static const int kDigits[10] = { KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9 };
    static const int kF[24] = {
        KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12,
        KEY_F13, KEY_F14, KEY_F15, KEY_F16, KEY_F17, KEY_F18, KEY_F19, KEY_F20, KEY_F21, KEY_F22, KEY_F23, KEY_F24 };
    static const int kPad[10] = { KEY_KP0, KEY_KP1, KEY_KP2, KEY_KP3, KEY_KP4, KEY_KP5, KEY_KP6, KEY_KP7, KEY_KP8, KEY_KP9 };
    if (vk >= 'A' && vk <= 'Z') return kLetters[vk - 'A'];
    if (vk >= '0' && vk <= '9') return kDigits[vk - '0'];
    if (vk >= 0x70 && vk <= 0x87) return kF[vk - 0x70];          // VK_F1..VK_F24
    if (vk >= 0x60 && vk <= 0x69) return kPad[vk - 0x60];        // VK_NUMPAD0..9
    switch (vk) {
    case 0x08: return KEY_BACKSPACE;   case 0x09: return KEY_TAB;
    case 0x0C: return KEY_KP5;         case 0x0D: return KEY_ENTER;
    case 0x10: case 0xA0: return KEY_LEFTSHIFT;   case 0xA1: return KEY_RIGHTSHIFT;
    case 0x11: case 0xA2: return KEY_LEFTCTRL;    case 0xA3: return KEY_RIGHTCTRL;
    case 0x12: case 0xA4: return KEY_LEFTALT;     case 0xA5: return KEY_RIGHTALT;
    case 0x13: return KEY_PAUSE;       case 0x14: return KEY_CAPSLOCK;
    case 0x1B: return KEY_ESC;         case 0x20: return KEY_SPACE;
    case 0x21: return KEY_PAGEUP;      case 0x22: return KEY_PAGEDOWN;
    case 0x23: return KEY_END;         case 0x24: return KEY_HOME;
    case 0x25: return KEY_LEFT;        case 0x26: return KEY_UP;
    case 0x27: return KEY_RIGHT;       case 0x28: return KEY_DOWN;
    case 0x2C: return KEY_SYSRQ;       case 0x2D: return KEY_INSERT;
    case 0x2E: return KEY_DELETE;      case 0x2F: return KEY_HELP;
    case 0x5B: return KEY_LEFTMETA;    case 0x5C: return KEY_RIGHTMETA;
    case 0x5D: return KEY_COMPOSE;     case 0x5F: return KEY_SLEEP;
    case 0x6A: return KEY_KPASTERISK;  case 0x6B: return KEY_KPPLUS;
    case 0x6C: return KEY_KPCOMMA;     case 0x6D: return KEY_KPMINUS;
    case 0x6E: return KEY_KPDOT;       case 0x6F: return KEY_KPSLASH;
    case 0x90: return KEY_NUMLOCK;     case 0x91: return KEY_SCROLLLOCK;
    case 0xA6: return KEY_BACK;        case 0xA7: return KEY_FORWARD;
    case 0xA8: return KEY_REFRESH;     case 0xA9: return KEY_STOP;
    case 0xAA: return KEY_SEARCH;      case 0xAB: return KEY_BOOKMARKS;
    case 0xAC: return KEY_HOMEPAGE;    case 0xAD: return KEY_MUTE;
    case 0xAE: return KEY_VOLUMEDOWN;  case 0xAF: return KEY_VOLUMEUP;
    case 0xB0: return KEY_NEXTSONG;    case 0xB1: return KEY_PREVIOUSSONG;
    case 0xB2: return KEY_STOPCD;      case 0xB3: return KEY_PLAYPAUSE;
    case 0xB4: return KEY_MAIL;        case 0xB5: return KEY_MEDIA;
    case 0xB6: return KEY_COMPUTER;    case 0xB7: return KEY_CALC;
    case 0xBA: return KEY_SEMICOLON;   case 0xBB: return KEY_EQUAL;
    case 0xBC: return KEY_COMMA;       case 0xBD: return KEY_MINUS;
    case 0xBE: return KEY_DOT;         case 0xBF: return KEY_SLASH;
    case 0xC0: return KEY_GRAVE;       case 0xDB: return KEY_LEFTBRACE;
    case 0xDC: return KEY_BACKSLASH;   case 0xDD: return KEY_RIGHTBRACE;
    case 0xDE: return KEY_APOSTROPHE;  case 0xE2: return KEY_102ND;
    }
    return 0;
}

int charToKey(wchar_t c, bool* shift) {
    bool sh = false; int k = 0;
    if (c >= L'a' && c <= L'z') k = vkToKey('A' + (c - L'a'));
    else if (c >= L'A' && c <= L'Z') { k = vkToKey((int)c); sh = true; }
    else if (c >= L'0' && c <= L'9') k = vkToKey((int)c);
    else switch (c) {
    case L' ': k = KEY_SPACE; break;      case L'\n': k = KEY_ENTER; break;
    case L'\t': k = KEY_TAB; break;       case L'-': k = KEY_MINUS; break;
    case L'=': k = KEY_EQUAL; break;      case L'[': k = KEY_LEFTBRACE; break;
    case L']': k = KEY_RIGHTBRACE; break; case L'\\': k = KEY_BACKSLASH; break;
    case L';': k = KEY_SEMICOLON; break;  case L'\'': k = KEY_APOSTROPHE; break;
    case L'`': k = KEY_GRAVE; break;      case L',': k = KEY_COMMA; break;
    case L'.': k = KEY_DOT; break;        case L'/': k = KEY_SLASH; break;
    case L'!': k = KEY_1; sh = true; break;   case L'@': k = KEY_2; sh = true; break;
    case L'#': k = KEY_3; sh = true; break;   case L'$': k = KEY_4; sh = true; break;
    case L'%': k = KEY_5; sh = true; break;   case L'^': k = KEY_6; sh = true; break;
    case L'&': k = KEY_7; sh = true; break;   case L'*': k = KEY_8; sh = true; break;
    case L'(': k = KEY_9; sh = true; break;   case L')': k = KEY_0; sh = true; break;
    case L'_': k = KEY_MINUS; sh = true; break;       case L'+': k = KEY_EQUAL; sh = true; break;
    case L'{': k = KEY_LEFTBRACE; sh = true; break;   case L'}': k = KEY_RIGHTBRACE; sh = true; break;
    case L'|': k = KEY_BACKSLASH; sh = true; break;   case L':': k = KEY_SEMICOLON; sh = true; break;
    case L'"': k = KEY_APOSTROPHE; sh = true; break;  case L'~': k = KEY_GRAVE; sh = true; break;
    case L'<': k = KEY_COMMA; sh = true; break;       case L'>': k = KEY_DOT; sh = true; break;
    case L'?': k = KEY_SLASH; sh = true; break;
    }
    if (shift) *shift = k ? sh : false;
    return k;
}

int vkFromName(const std::wstring& n) {
    if (n.empty()) return 0;
    std::wstring lo = n;
    for (auto& c : lo) c = (wchar_t)towlower((wint_t)c);
    static const struct { const wchar_t* n; int vk; } kKeys[] = {
        { L"enter", 0x0D }, { L"return", 0x0D }, { L"tab", 0x09 }, { L"esc", 0x1B }, { L"escape", 0x1B },
        { L"space", 0x20 }, { L"backspace", 0x08 }, { L"delete", 0x2E }, { L"del", 0x2E },
        { L"insert", 0x2D }, { L"ins", 0x2D }, { L"home", 0x24 }, { L"end", 0x23 },
        { L"pgup", 0x21 }, { L"pageup", 0x21 }, { L"pgdn", 0x22 }, { L"pagedown", 0x22 },
        { L"up", 0x26 }, { L"down", 0x28 }, { L"left", 0x25 }, { L"right", 0x27 },
        { L"printscreen", 0x2C }, { L"prtsc", 0x2C }, { L"menu", 0x5D }, { L"capslock", 0x14 },
        { L"volumeup", 0xAF }, { L"volumedown", 0xAE }, { L"mute", 0xAD },
        { L"playpause", 0xB3 }, { L"nexttrack", 0xB0 }, { L"prevtrack", 0xB1 },
        { L"ctrl", 0x11 }, { L"control", 0x11 }, { L"shift", 0x10 }, { L"alt", 0x12 }, { L"win", 0x5B },
        { L"super", 0x5B }, { L"meta", 0x5B },
    };
    for (auto& k : kKeys) if (lo == k.n) return k.vk;
    if (lo[0] == L'f' && lo.size() >= 2 && lo.size() <= 3 && iswdigit((wint_t)lo[1])) {
        int f = std::stoi(lo.substr(1));
        if (f >= 1 && f <= 24) return 0x70 + f - 1;
    }
    if (lo.size() == 1) {
        wchar_t c = lo[0];
        if (c >= L'a' && c <= L'z') return 'A' + (c - L'a');
        if (c >= L'0' && c <= L'9') return (int)c;
        switch (c) {    // US-layout punctuation (VK_OEM_*)
        case L';': return 0xBA; case L'=': return 0xBB; case L',': return 0xBC; case L'-': return 0xBD;
        case L'.': return 0xBE; case L'/': return 0xBF; case L'`': return 0xC0; case L'[': return 0xDB;
        case L'\\': return 0xDC; case L']': return 0xDD; case L'\'': return 0xDE;
        }
    }
    return 0;
}

}} // namespace smooly::lnx
