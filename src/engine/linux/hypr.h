// hypr.h: Hyprland IPC, the only way an evdev-level engine learns which window is in
// front, and how desktop actions (workspaces, overview) are dispatched there.
#pragma once
#include <string>
#include <vector>

namespace smooly { namespace lnx { namespace hypr {

bool available();                                   // a Hyprland session with its request socket
// Send one request on .socket.sock and read the whole reply. Blocking (1 s timeout):
// never call from the input or frame thread.
bool request(const std::string& cmd, std::string* reply = nullptr);
bool dispatch(const std::string& args);             // "dispatch <args>"
bool keyword(const std::string& key, const std::string& value);
int  connectEvents();                               // .socket2.sock, or -1
// Pull every "key": "value" string out of hyprctl's JSON (no JSON library needed).
std::vector<std::string> jsonStrings(const std::string& json, const char* key);
// Parse one event-socket line "activewindow>>class,title".
bool parseActiveWindow(const std::string& line, std::string* cls, std::string* title);

}}} // namespace smooly::lnx::hypr
