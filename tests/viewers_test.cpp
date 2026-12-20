// Image viewers that keep their native wheel (src/core/viewers.h, issue #68).
#include "viewers.h"

#include <cstdio>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

using smooly::isWheelZoomViewer;

int main() {
    CHECK(isWheelZoomViewer(L"i_view64.exe", L"IrfanView"));
    CHECK(isWheelZoomViewer(L"Honeyview.exe", L""));                       // any case
    CHECK(isWheelZoomViewer(L"XNVIEWMP.EXE", L"Qt5QWindowIcon"));
    CHECK(isWheelZoomViewer(L"dllhost.exe", L"Photo_Lightweight_Viewer"));  // Windows Photo Viewer
    CHECK(!isWheelZoomViewer(L"dllhost.exe", L"OleMainThreadWndClass"));
    CHECK(!isWheelZoomViewer(L"chrome.exe", L"Chrome_WidgetWin_1"));
    CHECK(!isWheelZoomViewer(L"i_view64.exe.bak", L""));                   // whole name only
    CHECK(!isWheelZoomViewer(L"i_view64", L""));
    CHECK(!isWheelZoomViewer(L"", L""));
    CHECK(smooly::nativeViewerWheel(smooly::kViewerWheel, false, 0));
    CHECK(!smooly::nativeViewerWheel(smooly::kViewerWheel, true, 0));
    for (int mods : {1, 2, 4, 8}) CHECK(!smooly::nativeViewerWheel(smooly::kViewerWheel, false, mods));
    CHECK(!smooly::nativeViewerWheel(0, false, 0));
    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("viewers: ok\n");
    return 0;
}
