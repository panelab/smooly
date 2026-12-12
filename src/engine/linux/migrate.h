// migrate.h: carry settings over from the retired Rust smooly-linux (config.toml).
#pragma once
#include <string>

namespace smooly {

// On first run, when ~/.config/smooly/config.toml (the Rust daemon's file) exists and
// config.ini doesn't, write a config.ini holding the keys that map. The app calls this
// before LoadConfig(). Safe to call every launch: it does nothing once config.ini exists.
void migrateLegacyLinuxConfig();

// The conversion itself, for tests: TOML text in, config.ini path out. False when
// nothing could be read.
bool migrateLegacyToml(const std::string& toml, const std::wstring& iniPath);

} // namespace smooly
