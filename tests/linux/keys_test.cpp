// VK -> KEY_* translation, character -> key (US layout), macro key names.
#include "keys.h"
#include "check.h"
#include <linux/input-event-codes.h>

using namespace smooly::lnx;

int main() {
    CHECK_EQ(vkToKey('A'), KEY_A);
    CHECK_EQ(vkToKey('Z'), KEY_Z);
    CHECK_EQ(vkToKey('0'), KEY_0);
    CHECK_EQ(vkToKey('9'), KEY_9);
    CHECK_EQ(vkToKey(0x70), KEY_F1);
    CHECK_EQ(vkToKey(0x7B), KEY_F12);
    CHECK_EQ(vkToKey(0x87), KEY_F24);
    CHECK_EQ(vkToKey(0x0D), KEY_ENTER);
    CHECK_EQ(vkToKey(0x09), KEY_TAB);
    CHECK_EQ(vkToKey(0x25), KEY_LEFT);
    CHECK_EQ(vkToKey(0x28), KEY_DOWN);
    CHECK_EQ(vkToKey(0x21), KEY_PAGEUP);
    CHECK_EQ(vkToKey(0x22), KEY_PAGEDOWN);
    CHECK_EQ(vkToKey(0x2E), KEY_DELETE);
    CHECK_EQ(vkToKey(0x11), KEY_LEFTCTRL);
    CHECK_EQ(vkToKey(0xA3), KEY_RIGHTCTRL);
    CHECK_EQ(vkToKey(0x5B), KEY_LEFTMETA);
    CHECK_EQ(vkToKey(0xAF), KEY_VOLUMEUP);
    CHECK_EQ(vkToKey(0xB3), KEY_PLAYPAUSE);
    CHECK_EQ(vkToKey(0xBE), KEY_DOT);
    CHECK_EQ(vkToKey(0xDE), KEY_APOSTROPHE);
    CHECK_EQ(vkToKey(0x60), KEY_KP0);
    CHECK_EQ(vkToKey(0x2C), KEY_SYSRQ);
    CHECK_EQ(vkToKey(0xFF), 0);
    CHECK_EQ(vkToKey(0), 0);
    // Every VK the Windows "Keyboard shortcut" capture box can produce for letters,
    // digits and F-keys maps to something.
    for (int vk = 'A'; vk <= 'Z'; vk++) CHECK(vkToKey(vk) != 0);
    for (int vk = 0x70; vk <= 0x87; vk++) CHECK(vkToKey(vk) != 0);

    bool sh = true;
    CHECK_EQ(charToKey(L'a', &sh), KEY_A); CHECK(!sh);
    CHECK_EQ(charToKey(L'A', &sh), KEY_A); CHECK(sh);
    CHECK_EQ(charToKey(L'@', &sh), KEY_2); CHECK(sh);
    CHECK_EQ(charToKey(L'.', &sh), KEY_DOT); CHECK(!sh);
    CHECK_EQ(charToKey(L' ', &sh), KEY_SPACE); CHECK(!sh);
    CHECK_EQ(charToKey(L'\n', &sh), KEY_ENTER);
    CHECK_EQ(charToKey(L'?', &sh), KEY_SLASH); CHECK(sh);
    CHECK_EQ(charToKey(L'"', &sh), KEY_APOSTROPHE); CHECK(sh);
    CHECK_EQ(charToKey(L'0', &sh), KEY_0); CHECK(!sh);
    CHECK_EQ(charToKey(L')', &sh), KEY_0); CHECK(sh);
    CHECK_EQ(charToKey(L'é', &sh), 0); CHECK(!sh);   // not on a US layout: skipped
    // All printable ASCII is typeable.
    for (wchar_t c = 0x20; c < 0x7F; c++) CHECK(charToKey(c, nullptr) != 0);

    CHECK_EQ(vkFromName(L"enter"), 0x0D);
    CHECK_EQ(vkFromName(L"Ctrl"), 0x11);
    CHECK_EQ(vkFromName(L"f5"), 0x74);
    CHECK_EQ(vkFromName(L"t"), 'T');
    CHECK_EQ(vkFromName(L"nope"), 0);
    CHECK_EQ(vkToKey(vkFromName(L"pgdn")), KEY_PAGEDOWN);
    return finish("linux_keys");
}
