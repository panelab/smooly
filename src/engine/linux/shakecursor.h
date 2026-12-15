// shakecursor.h: the small XCursor theme shake-to-locate animates through on Hyprland.
//
// Hyprland changes cursor size only through `setcursor <theme> <size>`, which reloads the
// whole theme: every cursor file, at the new size (5-29 ms of compositor time a call with
// a full theme, measured on Hyprland 0.56). Doing that every frame stalls the desktop, and
// a full theme only holds a handful of sizes anyway, so the pointer jumped between them.
// This theme holds only the arrow, at every size the zoom passes through, so each step
// loads one small file and the pointer grows a pixel or two a frame.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace smooly { namespace lnx { namespace shakecursor {

struct Image { int w = 0, h = 0, hotX = 0, hotY = 0, nominal = 0; std::vector<uint8_t> px; };   // premultiplied BGRA
struct CursorInfo {
    std::string theme = "default";
    int size = 24;
    bool explicitTheme = false;
};

// The largest image (first frame) of an XCursor file.
bool readLargest(const std::string& path, Image* out);
// An XCursor file holding `frames` (one image each, in the order given).
std::string encode(const std::vector<Image>& frames);
// Encode `im` (premultiplied BGRA) as a square RGBA PNG, and package it as a hyprcursor .hlc archive.
std::string encodePng(const Image& im);
std::string encodeHlc(const Image& im);
// Detect the desktop's active cursor theme and size from environment, GTK/KDE configs, and
// user default icon theme. `explicitTheme` is false when nothing configured a theme.
CursorInfo detectDesktopCursor();
// The arrow's compiled .hlc file in a hyprcursor theme (`manifest.hl` + cursors_directory).
std::string findHyprArrow(const std::string& theme);
// The arrow's file in `theme`, following index.theme's Inherits= (a few levels), searching
// the places libXcursor and Hyprland look. Empty when the theme has none (a hyprcursor-only
// theme, or not installed).
std::string findArrow(const std::string& theme);
// The sizes the zoom shows from `base` to `base` x `factor`, at each monitor scale in
// `scales` (Hyprland asks for size x scale): one every couple of pixels.
std::vector<int> sizesFor(int base, double factor, const std::vector<int>& scales);
// Snap a size to the nearest one sizesFor() produced (so each step is an exact image).
int snap(const std::vector<int>& sizes, int px);

// Write (or keep, when already current) the theme `name` under `iconsDir`, its arrow drawn
// from `arrowFile` at `sizes` (both XCursor and Hyprcursor `.hlc` formats). Returns false
// when the arrow can't be read or written.
bool build(const std::string& iconsDir, const std::string& name, const std::string& arrowFile,
           const std::vector<int>& sizes);
// Write (or keep, when already current) a single-shape Hyprcursor theme `name` under
// `iconsDir` copied directly from a Hyprcursor theme's arrow `.hlc` file.
bool buildHypr(const std::string& iconsDir, const std::string& name, const std::string& hlcFile);

// $XDG_DATA_HOME/icons (~/.local/share/icons), where smooly writes its themes.
std::string userIconsDir();

}}} // namespace smooly::lnx::shakecursor
