#pragma once
// Image viewers that zoom with the plain wheel and count every wheel message as one zoom
// step, whatever its size. Smooth scrolling sends one notch as a dozen small messages, so
// one notch zoomed a dozen steps (issue #68). Their wheel passes through untouched unless
// the Apps list has a rule of its own for them.
#include <cwctype>
#include <string>

namespace smooly {

constexpr int kViewerWheel = 16;
inline bool nativeViewerWheel(int flags, bool horizontal, int modifiers) {
    return (flags & kViewerWheel) && !horizontal && modifiers == 0;
}

static const wchar_t* const kWheelZoomViewers[] = {
    L"i_view32.exe", L"i_view64.exe",       // IrfanView
    L"xnview.exe", L"xnviewmp.exe",         // XnView, XnView MP
    L"fsviewer.exe",                        // FastStone Image Viewer
    L"honeyview.exe", L"bandiview.exe",     // Bandisoft
    L"imageglass.exe", L"jpegview.exe", L"nomacs.exe", L"qimgv.exe", L"picview.exe",
};
// Windows Photo Viewer runs inside dllhost.exe: matched by its window class instead.
static const wchar_t* const kWheelZoomViewerClass = L"Photo_Lightweight_Viewer";

static inline bool sameNoCase(const std::wstring& a, const wchar_t* b) {
    size_t i = 0;
    for (; i < a.size() && b[i]; i++) if (std::towlower(a[i]) != std::towlower(b[i])) return false;
    return i == a.size() && !b[i];
}

// `exe` is the bare file name ("i_view64.exe"), `cls` the top-level window class.
static inline bool isWheelZoomViewer(const std::wstring& exe, const std::wstring& cls) {
    if (sameNoCase(cls, kWheelZoomViewerClass)) return true;
    for (auto* v : kWheelZoomViewers) if (sameNoCase(exe, v)) return true;
    return false;
}

}  // namespace smooly
