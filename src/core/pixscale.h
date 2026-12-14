// Resampling for cursor art (shake to locate, pointer size). Portable, no platform code.
#pragma once
#include <cstdint>
#include <vector>

namespace smooly::pix {

// Redraw a top-down BGRA8 image (4 bytes a pixel, B G R A in memory, which is also
// little-endian 0xAARRGGBB) at dw x dh. `premul` says whether colour is premultiplied by
// alpha, in and out (Windows art is straight, XCursor is premultiplied).
//
// Shrinking uses a Lanczos-3 filter widened to the scale, so detail averages instead of
// aliasing. Enlarging uses Catmull-Rom (no smoothing beyond the pixel grid, unlike GDI+'s
// "high quality bicubic") and then an unsharp mask sized to the scale, so edges stay
// about a pixel wide instead of smearing over `scale` pixels. Edges clamp, so no dark
// fringe bleeds in from outside the image.
std::vector<uint8_t> resample(const uint8_t* src, int sw, int sh, int dw, int dh, bool premul);

}  // namespace smooly::pix
