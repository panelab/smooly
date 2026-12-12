// mac_keys.h: Windows virtual-key codes (what smooly stores in a captured shortcut) to
// macOS virtual key codes (kVK_* from Carbon's HIToolbox/Events.h), and macro key names.
//
// Pure C++ with no Apple headers, so tests/mac can build it on any machine. The values
// are mirrored here under smooly::mac::mk; keycheck.cpp static_asserts every one of them
// against the real SDK constants when the engine is built on macOS.
#pragma once
#include <cwctype>
#include <cwchar>
#include <string>

namespace smooly { namespace mac {

namespace mk {   // kVK_* (ANSI layout positions)
enum : int {
    A = 0x00, S = 0x01, D = 0x02, F = 0x03, H = 0x04, G = 0x05, Z = 0x06, X = 0x07, C = 0x08, V = 0x09,
    IsoSection = 0x0A, B = 0x0B, Q = 0x0C, W = 0x0D, E = 0x0E, R = 0x0F, Y = 0x10, T = 0x11,
    N1 = 0x12, N2 = 0x13, N3 = 0x14, N4 = 0x15, N6 = 0x16, N5 = 0x17, Equal = 0x18, N9 = 0x19, N7 = 0x1A,
    Minus = 0x1B, N8 = 0x1C, N0 = 0x1D, RightBracket = 0x1E, O = 0x1F, U = 0x20, LeftBracket = 0x21,
    I = 0x22, P = 0x23, Return = 0x24, L = 0x25, J = 0x26, Quote = 0x27, K = 0x28, Semicolon = 0x29,
    Backslash = 0x2A, Comma = 0x2B, Slash = 0x2C, N = 0x2D, M = 0x2E, Period = 0x2F,
    Tab = 0x30, Space = 0x31, Grave = 0x32, Delete = 0x33, Escape = 0x35,
    RightCommand = 0x36, Command = 0x37, Shift = 0x38, CapsLock = 0x39, Option = 0x3A, Control = 0x3B,
    RightShift = 0x3C, RightOption = 0x3D, RightControl = 0x3E, Function = 0x3F,
    F17 = 0x40, KeypadDecimal = 0x41, KeypadMultiply = 0x43, KeypadPlus = 0x45, KeypadClear = 0x47,
    KeypadDivide = 0x4B, KeypadEnter = 0x4C, KeypadMinus = 0x4E, F18 = 0x4F, F19 = 0x50,
    Keypad0 = 0x52, Keypad1 = 0x53, Keypad2 = 0x54, Keypad3 = 0x55, Keypad4 = 0x56, Keypad5 = 0x57,
    Keypad6 = 0x58, Keypad7 = 0x59, F20 = 0x5A, Keypad8 = 0x5B, Keypad9 = 0x5C,
    F5 = 0x60, F6 = 0x61, F7 = 0x62, F3 = 0x63, F8 = 0x64, F9 = 0x65, F11 = 0x67, F13 = 0x69,
    F16 = 0x6A, F14 = 0x6B, F10 = 0x6D, F12 = 0x6F, F15 = 0x71, Help = 0x72, Home = 0x73,
    PageUp = 0x74, ForwardDelete = 0x75, F4 = 0x76, End = 0x77, F2 = 0x78, PageDown = 0x79, F1 = 0x7A,
    LeftArrow = 0x7B, RightArrow = 0x7C, DownArrow = 0x7D, UpArrow = 0x7E,
};
}

// Media keys are not key codes on macOS: they are NX_KEYTYPE_* (IOKit/hidsystem/ev_keymap.h)
// sent as system-defined events. winVkToMac returns them as kMedia | NX_KEYTYPE_*.
namespace nx {
enum : int { SoundUp = 0, SoundDown = 1, BrightnessUp = 2, BrightnessDown = 3, Mute = 7,
             Play = 16, Next = 17, Previous = 18 };
}
static const int kMedia = 0x1000;
inline bool isMedia(int code) { return code >= kMedia && code < kMedia + 0x100; }

// Windows VK -> kVK (or kMedia | NX_KEYTYPE_*). -1 = no macOS equivalent.
inline int winVkToMac(int vk) {
    if (vk >= 'A' && vk <= 'Z') {
        static const int letters[26] = { mk::A, mk::B, mk::C, mk::D, mk::E, mk::F, mk::G, mk::H, mk::I, mk::J,
                                         mk::K, mk::L, mk::M, mk::N, mk::O, mk::P, mk::Q, mk::R, mk::S, mk::T,
                                         mk::U, mk::V, mk::W, mk::X, mk::Y, mk::Z };
        return letters[vk - 'A'];
    }
    if (vk >= '0' && vk <= '9') {
        static const int digits[10] = { mk::N0, mk::N1, mk::N2, mk::N3, mk::N4, mk::N5, mk::N6, mk::N7, mk::N8, mk::N9 };
        return digits[vk - '0'];
    }
    if (vk >= 0x60 && vk <= 0x69) {   // VK_NUMPAD0..9
        static const int pad[10] = { mk::Keypad0, mk::Keypad1, mk::Keypad2, mk::Keypad3, mk::Keypad4,
                                     mk::Keypad5, mk::Keypad6, mk::Keypad7, mk::Keypad8, mk::Keypad9 };
        return pad[vk - 0x60];
    }
    if (vk >= 0x70 && vk <= 0x83) {   // VK_F1..VK_F20 (F21-F24 have no macOS key)
        static const int fk[20] = { mk::F1, mk::F2, mk::F3, mk::F4, mk::F5, mk::F6, mk::F7, mk::F8, mk::F9, mk::F10,
                                    mk::F11, mk::F12, mk::F13, mk::F14, mk::F15, mk::F16, mk::F17, mk::F18, mk::F19, mk::F20 };
        return fk[vk - 0x70];
    }
    switch (vk) {
    case 0x08: return mk::Delete;          // VK_BACK (Mac "delete" is backspace)
    case 0x09: return mk::Tab;
    case 0x0C: return mk::KeypadClear;     // VK_CLEAR
    case 0x0D: return mk::Return;
    case 0x10: case 0xA0: return mk::Shift;
    case 0xA1: return mk::RightShift;
    case 0x11: case 0xA2: return mk::Control;
    case 0xA3: return mk::RightControl;
    case 0x12: case 0xA4: return mk::Option;
    case 0xA5: return mk::RightOption;
    case 0x14: return mk::CapsLock;
    case 0x1B: return mk::Escape;
    case 0x20: return mk::Space;
    case 0x21: return mk::PageUp;          // VK_PRIOR
    case 0x22: return mk::PageDown;        // VK_NEXT
    case 0x23: return mk::End;
    case 0x24: return mk::Home;
    case 0x25: return mk::LeftArrow;
    case 0x26: return mk::UpArrow;
    case 0x27: return mk::RightArrow;
    case 0x28: return mk::DownArrow;
    case 0x2D: return mk::Help;            // VK_INSERT: the Help key sits where Insert does
    case 0x2E: return mk::ForwardDelete;   // VK_DELETE
    case 0x5B: return mk::Command;         // VK_LWIN
    case 0x5C: return mk::RightCommand;    // VK_RWIN
    case 0x6A: return mk::KeypadMultiply;
    case 0x6B: return mk::KeypadPlus;
    case 0x6D: return mk::KeypadMinus;
    case 0x6E: return mk::KeypadDecimal;
    case 0x6F: return mk::KeypadDivide;
    case 0xBA: return mk::Semicolon;       // VK_OEM_1
    case 0xBB: return mk::Equal;           // VK_OEM_PLUS
    case 0xBC: return mk::Comma;
    case 0xBD: return mk::Minus;
    case 0xBE: return mk::Period;
    case 0xBF: return mk::Slash;           // VK_OEM_2
    case 0xC0: return mk::Grave;           // VK_OEM_3
    case 0xDB: return mk::LeftBracket;     // VK_OEM_4
    case 0xDC: return mk::Backslash;       // VK_OEM_5
    case 0xDD: return mk::RightBracket;    // VK_OEM_6
    case 0xDE: return mk::Quote;           // VK_OEM_7
    case 0xE2: return mk::IsoSection;      // VK_OEM_102
    case 0xAD: return kMedia | nx::Mute;
    case 0xAE: return kMedia | nx::SoundDown;
    case 0xAF: return kMedia | nx::SoundUp;
    case 0xB0: return kMedia | nx::Next;
    case 0xB1: return kMedia | nx::Previous;
    case 0xB3: return kMedia | nx::Play;
    }
    return -1;   // VK_PAUSE, VK_SNAPSHOT, VK_APPS, VK_SCROLL...: no macOS key
}

// Modifier key codes (they go out as flags-changed events, not key presses).
inline bool isModifierKey(int k) {
    return k >= mk::RightCommand && k <= mk::Function;
}
// Real arrow-key events carry the NumericPad and Fn flags, and the navigation / function
// keys carry Fn. Synthetic ones need the same flags or system shortcuts (Ctrl+Left to
// switch Spaces, Ctrl+Up for Mission Control) do not recognise them.
inline bool isArrowKey(int k) { return k >= mk::LeftArrow && k <= mk::UpArrow; }
inline bool hasFnFlag(int k) {
    switch (k) {
    case mk::Home: case mk::End: case mk::PageUp: case mk::PageDown: case mk::ForwardDelete: case mk::Help:
    case mk::F1: case mk::F2: case mk::F3: case mk::F4: case mk::F5: case mk::F6: case mk::F7: case mk::F8:
    case mk::F9: case mk::F10: case mk::F11: case mk::F12: case mk::F13: case mk::F14: case mk::F15:
    case mk::F16: case mk::F17: case mk::F18: case mk::F19: case mk::F20:
        return true;
    }
    return isArrowKey(k);
}

// Macro step names (see the Windows RunMacro) -> Windows VK, so macros read the same on
// every platform. "cmd" / "command" are accepted as Win. 0 = unknown.
inline int winVkFromName(const std::wstring& n) {
    static const struct { const wchar_t* n; int vk; } kKeys[] = {
        { L"enter", 0x0D }, { L"return", 0x0D }, { L"tab", 0x09 }, { L"esc", 0x1B }, { L"escape", 0x1B },
        { L"space", 0x20 }, { L"backspace", 0x08 }, { L"delete", 0x2E }, { L"del", 0x2E },
        { L"insert", 0x2D }, { L"ins", 0x2D }, { L"home", 0x24 }, { L"end", 0x23 },
        { L"pgup", 0x21 }, { L"pageup", 0x21 }, { L"pgdn", 0x22 }, { L"pagedown", 0x22 },
        { L"up", 0x26 }, { L"down", 0x28 }, { L"left", 0x25 }, { L"right", 0x27 },
        { L"capslock", 0x14 },
        { L"volumeup", 0xAF }, { L"volumedown", 0xAE }, { L"mute", 0xAD },
        { L"playpause", 0xB3 }, { L"nexttrack", 0xB0 }, { L"prevtrack", 0xB1 },
        { L"ctrl", 0x11 }, { L"control", 0x11 }, { L"shift", 0x10 }, { L"alt", 0x12 }, { L"option", 0x12 },
        { L"win", 0x5B }, { L"cmd", 0x5B }, { L"command", 0x5B },
    };
    if (n.empty()) return 0;
    std::wstring lo = n; for (auto& c : lo) c = (wchar_t)std::towlower((wint_t)c);
    for (auto& k : kKeys) if (lo == k.n) return k.vk;
    if (lo[0] == L'f' && lo.size() >= 2 && lo.size() <= 3 && std::iswdigit((wint_t)lo[1])) {
        int f = (int)std::wcstol(lo.c_str() + 1, nullptr, 10);
        if (f >= 1 && f <= 20) return 0x70 + f - 1;
    }
    if (lo.size() == 1) {
        wchar_t c = lo[0];
        if (c >= L'a' && c <= L'z') return (int)(c - L'a' + 'A');
        if (c >= L'0' && c <= L'9') return (int)c;
        switch (c) {
        case L';': return 0xBA; case L'=': return 0xBB; case L',': return 0xBC; case L'-': return 0xBD;
        case L'.': return 0xBE; case L'/': return 0xBF; case L'`': return 0xC0; case L'[': return 0xDB;
        case L'\\': return 0xDC; case L']': return 0xDD; case L'\'': return 0xDE;
        }
    }
    return 0;
}

}} // namespace smooly::mac
