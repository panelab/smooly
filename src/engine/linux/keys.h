// keys.h: Windows virtual-key codes and characters -> Linux evdev KEY_* codes.
//
// The settings store shortcuts the way the Windows build always has: packed
// (mods << 8) | vk with Windows VK codes and mods 1 Ctrl 2 Shift 4 Alt 8 Win. The
// Linux engine translates them here, so config.ini stays the same file on both.
#pragma once
#include <string>

namespace smooly { namespace lnx {

// Linux KEY_* for a Windows VK code, 0 when there is no equivalent.
int vkToKey(int vk);
// The key (and whether Shift is needed) that types `c` on a US layout. 0 = not typeable
// (anything outside ASCII: an evdev-level device cannot know the user's layout).
int charToKey(wchar_t c, bool* shift);
// A macro step's key name ("enter", "f5", "ctrl", "a", ...) -> Windows VK, 0 = unknown.
int vkFromName(const std::wstring& name);

}} // namespace smooly::lnx
