// keycheck.cpp: compile-time proof that the constants mirrored in mac_keys.h
// (kept Apple-free so the tests build on Linux) match the macOS SDK. No code, no symbols.
// Carbon.h stays out of engine_mac.mm on purpose: it declares many old global names.
// The scroll-phase values of mac_logic.h are checked in engine_mac.mm.
#include <Carbon/Carbon.h>                 // kVK_* (HIToolbox/Events.h)
#include <IOKit/hidsystem/ev_keymap.h>     // NX_KEYTYPE_*
#include "mac_keys.h"

namespace mk = smooly::mac::mk;
namespace nx = smooly::mac::nx;

#define SAME(a, b) static_assert((int)(a) == (int)(b), #a " != " #b)
SAME(mk::A, kVK_ANSI_A); SAME(mk::S, kVK_ANSI_S); SAME(mk::D, kVK_ANSI_D); SAME(mk::F, kVK_ANSI_F);
SAME(mk::H, kVK_ANSI_H); SAME(mk::G, kVK_ANSI_G); SAME(mk::Z, kVK_ANSI_Z); SAME(mk::X, kVK_ANSI_X);
SAME(mk::C, kVK_ANSI_C); SAME(mk::V, kVK_ANSI_V); SAME(mk::IsoSection, kVK_ISO_Section);
SAME(mk::B, kVK_ANSI_B); SAME(mk::Q, kVK_ANSI_Q); SAME(mk::W, kVK_ANSI_W); SAME(mk::E, kVK_ANSI_E);
SAME(mk::R, kVK_ANSI_R); SAME(mk::Y, kVK_ANSI_Y); SAME(mk::T, kVK_ANSI_T);
SAME(mk::N1, kVK_ANSI_1); SAME(mk::N2, kVK_ANSI_2); SAME(mk::N3, kVK_ANSI_3); SAME(mk::N4, kVK_ANSI_4);
SAME(mk::N6, kVK_ANSI_6); SAME(mk::N5, kVK_ANSI_5); SAME(mk::Equal, kVK_ANSI_Equal); SAME(mk::N9, kVK_ANSI_9);
SAME(mk::N7, kVK_ANSI_7); SAME(mk::Minus, kVK_ANSI_Minus); SAME(mk::N8, kVK_ANSI_8); SAME(mk::N0, kVK_ANSI_0);
SAME(mk::RightBracket, kVK_ANSI_RightBracket); SAME(mk::O, kVK_ANSI_O); SAME(mk::U, kVK_ANSI_U);
SAME(mk::LeftBracket, kVK_ANSI_LeftBracket); SAME(mk::I, kVK_ANSI_I); SAME(mk::P, kVK_ANSI_P);
SAME(mk::Return, kVK_Return); SAME(mk::L, kVK_ANSI_L); SAME(mk::J, kVK_ANSI_J); SAME(mk::Quote, kVK_ANSI_Quote);
SAME(mk::K, kVK_ANSI_K); SAME(mk::Semicolon, kVK_ANSI_Semicolon); SAME(mk::Backslash, kVK_ANSI_Backslash);
SAME(mk::Comma, kVK_ANSI_Comma); SAME(mk::Slash, kVK_ANSI_Slash); SAME(mk::N, kVK_ANSI_N); SAME(mk::M, kVK_ANSI_M);
SAME(mk::Period, kVK_ANSI_Period); SAME(mk::Tab, kVK_Tab); SAME(mk::Space, kVK_Space); SAME(mk::Grave, kVK_ANSI_Grave);
SAME(mk::Delete, kVK_Delete); SAME(mk::Escape, kVK_Escape); SAME(mk::RightCommand, kVK_RightCommand);
SAME(mk::Command, kVK_Command); SAME(mk::Shift, kVK_Shift); SAME(mk::CapsLock, kVK_CapsLock);
SAME(mk::Option, kVK_Option); SAME(mk::Control, kVK_Control); SAME(mk::RightShift, kVK_RightShift);
SAME(mk::RightOption, kVK_RightOption); SAME(mk::RightControl, kVK_RightControl); SAME(mk::Function, kVK_Function);
SAME(mk::F17, kVK_F17); SAME(mk::KeypadDecimal, kVK_ANSI_KeypadDecimal); SAME(mk::KeypadMultiply, kVK_ANSI_KeypadMultiply);
SAME(mk::KeypadPlus, kVK_ANSI_KeypadPlus); SAME(mk::KeypadClear, kVK_ANSI_KeypadClear);
SAME(mk::KeypadDivide, kVK_ANSI_KeypadDivide); SAME(mk::KeypadEnter, kVK_ANSI_KeypadEnter);
SAME(mk::KeypadMinus, kVK_ANSI_KeypadMinus); SAME(mk::F18, kVK_F18); SAME(mk::F19, kVK_F19);
SAME(mk::Keypad0, kVK_ANSI_Keypad0); SAME(mk::Keypad1, kVK_ANSI_Keypad1); SAME(mk::Keypad2, kVK_ANSI_Keypad2);
SAME(mk::Keypad3, kVK_ANSI_Keypad3); SAME(mk::Keypad4, kVK_ANSI_Keypad4); SAME(mk::Keypad5, kVK_ANSI_Keypad5);
SAME(mk::Keypad6, kVK_ANSI_Keypad6); SAME(mk::Keypad7, kVK_ANSI_Keypad7); SAME(mk::F20, kVK_F20);
SAME(mk::Keypad8, kVK_ANSI_Keypad8); SAME(mk::Keypad9, kVK_ANSI_Keypad9);
SAME(mk::F5, kVK_F5); SAME(mk::F6, kVK_F6); SAME(mk::F7, kVK_F7); SAME(mk::F3, kVK_F3); SAME(mk::F8, kVK_F8);
SAME(mk::F9, kVK_F9); SAME(mk::F11, kVK_F11); SAME(mk::F13, kVK_F13); SAME(mk::F16, kVK_F16); SAME(mk::F14, kVK_F14);
SAME(mk::F10, kVK_F10); SAME(mk::F12, kVK_F12); SAME(mk::F15, kVK_F15); SAME(mk::Help, kVK_Help);
SAME(mk::Home, kVK_Home); SAME(mk::PageUp, kVK_PageUp); SAME(mk::ForwardDelete, kVK_ForwardDelete);
SAME(mk::F4, kVK_F4); SAME(mk::End, kVK_End); SAME(mk::F2, kVK_F2); SAME(mk::PageDown, kVK_PageDown);
SAME(mk::F1, kVK_F1); SAME(mk::LeftArrow, kVK_LeftArrow); SAME(mk::RightArrow, kVK_RightArrow);
SAME(mk::DownArrow, kVK_DownArrow); SAME(mk::UpArrow, kVK_UpArrow);

SAME(nx::SoundUp, NX_KEYTYPE_SOUND_UP); SAME(nx::SoundDown, NX_KEYTYPE_SOUND_DOWN);
SAME(nx::BrightnessUp, NX_KEYTYPE_BRIGHTNESS_UP); SAME(nx::BrightnessDown, NX_KEYTYPE_BRIGHTNESS_DOWN);
SAME(nx::Mute, NX_KEYTYPE_MUTE); SAME(nx::Play, NX_KEYTYPE_PLAY); SAME(nx::Next, NX_KEYTYPE_NEXT);
SAME(nx::Previous, NX_KEYTYPE_PREVIOUS);

#undef SAME
