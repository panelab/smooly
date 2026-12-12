// keys.h: keyboard shortcuts as smooly stores them.
//
// config.ini packs a shortcut as (mods << 8) | vk, with Windows virtual-key codes and mods
// 1 Ctrl · 2 Shift · 4 Alt · 8 Win/Super/Command. Every engine translates from that, so the
// app only needs Qt key -> VK (capturing) and VK -> label (showing).
#pragma once
#include <QString>

namespace keys {
int     packFromQt(int qtKey, int qtModifiers, quint32 nativeVirtualKey);   // 0 = not a usable key
QString label(int packed, bool mac);                                        // "Ctrl+Shift+T", "⌘⇧T"
bool    isModifierOnly(int qtKey);
}
