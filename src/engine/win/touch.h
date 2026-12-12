// touch.h: a two-finger rotation, injected as touch input (Windows 8+).
//
// No mouse message means "rotate". Apps that rotate (photo viewers, maps, PDF and
// drawing apps) take it from a touch gesture, so the Rotate actions draw one: two
// contacts on either side of a centre point, turned by the requested angle, then
// lifted. Loaded at run time; the structs are spelled out because the SDK only
// declares them for _WIN32_WINNT >= 0x0602.
#pragma once
#include <windows.h>
#include <cmath>

namespace touch {

struct PtrInfo {
    DWORD pointerType; UINT32 pointerId, frameId, pointerFlags;
    HANDLE sourceDevice; HWND hwndTarget;
    POINT ptPixelLocation, ptHimetricLocation, ptPixelLocationRaw, ptHimetricLocationRaw;
    DWORD dwTime; UINT32 historyCount; INT32 InputData; DWORD dwKeyStates;
    UINT64 PerformanceCount; int ButtonChangeType;
};
struct TouchInfo {
    PtrInfo pointerInfo; UINT32 touchFlags, touchMask;
    RECT rcContact, rcContactRaw; UINT32 orientation, pressure;
};
enum : UINT32 { kPtTouch = 2, kInRange = 0x2, kInContact = 0x4, kDown = 0x10000, kUpdate = 0x20000, kUp = 0x40000,
                kMaskArea = 0x1, kMaskOrient = 0x2, kMaskPressure = 0x4, kFeedbackNone = 0x3 };

typedef BOOL (WINAPI *InitFn)(UINT32, DWORD);
typedef BOOL (WINAPI *InjectFn)(UINT32, const TouchInfo*);
static InjectFn g_inject = nullptr;
static int      g_state = 0;                   // 0 not tried · 1 ready · -1 unavailable

static bool Ready() {
    if (g_state) return g_state > 0;
    g_state = -1;
    HMODULE u = GetModuleHandleW(L"user32.dll");
    auto init = u ? (InitFn)GetProcAddress(u, "InitializeTouchInjection") : nullptr;
    g_inject  = u ? (InjectFn)GetProcAddress(u, "InjectTouchInput") : nullptr;
    if (init && g_inject && init(2, kFeedbackNone)) g_state = 1;
    return g_state > 0;
}

// Two contacts `r` px from `c`, at angle `deg` (0 = side by side).
static bool Send(POINT c, double deg, UINT32 flags, int r = 70) {
    if (!Ready()) return false;
    TouchInfo t[2] = {};
    double a = deg * 3.14159265358979 / 180.0;
    for (int i = 0; i < 2; i++) {
        double s = i ? -1.0 : 1.0;
        LONG x = c.x + (LONG)std::lround(s * r * std::cos(a)), y = c.y + (LONG)std::lround(s * r * std::sin(a));
        PtrInfo& p = t[i].pointerInfo;
        p.pointerType = kPtTouch; p.pointerId = (UINT32)i; p.pointerFlags = flags;
        p.ptPixelLocation = { x, y };
        t[i].touchMask = kMaskArea | kMaskOrient | kMaskPressure;
        t[i].rcContact = { x - 3, y - 3, x + 3, y + 3 };
        t[i].orientation = 90; t[i].pressure = (flags & kUp) ? 0 : 32000;
    }
    return g_inject(2, t) != 0;
}
static bool Down(POINT c, double deg)   { return Send(c, deg, kDown | kInRange | kInContact); }
static bool Move(POINT c, double deg)   { return Send(c, deg, kUpdate | kInRange | kInContact); }
static bool Up(POINT c, double deg)     { return Send(c, deg, kUp); }

} // namespace touch
