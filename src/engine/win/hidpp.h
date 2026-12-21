// hidpp.h: Logitech HID++ 2.0 over the vendor HID collections, on its own thread.
//
// Windows hands a mouse's own HID collection to its driver exclusively, so buttons past
// the fifth never reach a low-level hook. Logitech mice also expose a vendor collection
// (usage page 0xFF00 on receivers and USB, 0xFF43 over Bluetooth) that speaks HID++.
// Through it smooly asks the mouse to "divert" the thumb (gesture) button and the
// wheel-mode button: the mouse then reports their presses as HID++ notifications
// instead of acting on them, and they become buttons 8 and 9. The same channel sets the
// SmartShift wheel mode (ratchet, free spin, or ratchet that frees on a fast flick).
//
// Feature ids follow Logitech's published HID++ 2.0 feature list:
//   0x0000 root (getFeature, ping)   0x0005 device name
//   0x1B04 reprogrammable controls v4 (divert)
//   0x2110 SmartShift                0x2111 SmartShift enhanced
#pragma once
#include <windows.h>
#include <setupapi.h>
// Older MinGW hidsdi.h / hidpi.h lack C linkage guards; nesting extern "C" is harmless
// where they have them (MSVC, newer MinGW).
extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
}
#include <tlhelp32.h>
#include <algorithm>
#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <thread>

namespace logi {

// Wired up by the app before Start().
struct Hooks {
    void (*button)(int btn, bool down) = nullptr;            // 8 thumb · 9 wheel mode
    bool (*wantModeButton)() = nullptr;                      // divert the wheel-mode button?
    int  (*smartShift)() = nullptr;                          // kSmartShiftNames index
    bool (*enabled)() = nullptr;                             // HID++ allowed at all
    void (*found)(const std::wstring& name) = nullptr;       // a mouse with a divertable thumb button
};
static Hooks g_hooks;

static const WORD kCidThumb = 0x00C3, kCidMode = 0x00C4;
static const BYTE kSw = 0x0A;                                // our software id (low nibble)

struct Col { HANDLE h = INVALID_HANDLE_VALUE; int inLen = 0, outLen = 0; OVERLAPPED ov = {}; BYTE buf[64] = {}; bool reading = false; };
struct Dev {
    BYTE idx = 0xFF, rc = 0, ss = 0, ss2 = 0;
    bool thumbOk = false, modeOk = false;                    // the mouse lets us divert them
    bool divThumb = false, divMode = false;                  // currently diverted by us
    bool thumbDown = false, modeDown = false;
    int  ssSet = 0;                                          // SmartShift mode we last wrote (0 = none)
    std::wstring name;
};
struct Port { std::wstring key; std::vector<Col> cols; int wr = -1; std::vector<Dev> devs; ULONGLONG retryAt[7] = {}; };

static std::vector<Port> g_ports;                             // HID thread only
static HANDLE            g_ctl = nullptr;                     // auto-reset: re-apply / rescan / stop
static std::atomic<bool> g_stop{false}, g_rescan{true}, g_apply{false};
static std::thread       g_thr;
static std::mutex        g_stMx;
static std::wstring      g_status;                           // "" = no HID++ mouse

static ULONGLONG nowMs() { return GetTickCount64(); }

static std::wstring portKey(const wchar_t* path) {
    std::wstring s = path;
    for (auto& c : s) c = (wchar_t)towlower(c);
    size_t c = s.find(L"&col");
    if (c != std::wstring::npos && c + 6 <= s.size()) s.erase(c, 6);
    size_t a = s.find(L'#'), b = a == std::wstring::npos ? a : s.find(L'#', a + 1);
    size_t e = b == std::wstring::npos ? b : s.find(L'#', b + 1);
    if (e != std::wstring::npos) {                           // instance id: drop the per-collection tail
        size_t amp = s.rfind(L'&', e);
        if (amp != std::wstring::npos && amp > b) s.erase(amp, e - amp);
    }
    return s;
}

static bool vendorRunning() {                                 // Logitech's own software owns HID++ then
    static const wchar_t* kSoft[] = { L"logioptionsplus_agent.exe", L"LogiOptions.exe", L"LogiOptionsMgr.exe", L"lghub_agent.exe" };
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe = { sizeof(pe) }; bool hit = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !hit; ok = Process32NextW(snap, &pe))
        for (auto* s : kSoft) if (!_wcsicmp(pe.szExeFile, s)) { hit = true; break; }
    CloseHandle(snap);
    return hit;
}

// A held control on a device that goes away (unplugged, link lost, rescan) never reports
// its release: say so here, or its press stays held (Ctrl, Precision, auto-click).
static void releaseHeld(Dev& d) {
    if (d.thumbDown) { d.thumbDown = false; if (g_hooks.button) g_hooks.button(8, false); }
    if (d.modeDown)  { d.modeDown = false;  if (g_hooks.button) g_hooks.button(9, false); }
}

static void closePorts() {
    for (auto& p : g_ports) for (auto& d : p.devs) releaseHeld(d);
    for (auto& p : g_ports)
        for (auto& c : p.cols) {
            if (c.h != INVALID_HANDLE_VALUE) {
                CancelIo(c.h);
                DWORD got = 0;                               // the read owns c.buf / c.ov until it finishes
                if (c.reading) GetOverlappedResult(c.h, &c.ov, &got, TRUE);
                CloseHandle(c.h);
            }
            if (c.ov.hEvent) CloseHandle(c.ov.hEvent);
        }
    g_ports.clear();
}

static void openPorts() {
    closePorts();
    GUID hidGuid; HidD_GetHidGuid(&hidGuid);
    HDEVINFO set = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return;
    SP_DEVICE_INTERFACE_DATA ifd = { sizeof(ifd) };
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &hidGuid, i, &ifd); i++) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
        if (!need) continue;
        std::vector<BYTE> mem(need);
        auto* det = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)mem.data();
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, det, need, nullptr, nullptr)) continue;
        if (!wcsstr(det->DevicePath, L"046d") && !wcsstr(det->DevicePath, L"046D")) continue;   // Logitech only
        HANDLE h = CreateFileW(det->DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES at = { sizeof(at) };
        PHIDP_PREPARSED_DATA pp = nullptr; HIDP_CAPS caps = {};
        bool ok = HidD_GetAttributes(h, &at) && at.VendorID == 0x046D && HidD_GetPreparsedData(h, &pp);
        if (ok) { ok = HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS; HidD_FreePreparsedData(pp); }
        ok = ok && (caps.UsagePage == 0xFF00 || caps.UsagePage == 0xFF43)
                && (caps.InputReportByteLength == 7 || caps.InputReportByteLength == 20);
        if (!ok) { CloseHandle(h); continue; }
        std::wstring key = portKey(det->DevicePath);
        Port* port = nullptr;
        for (auto& p : g_ports) if (p.key == key) port = &p;
        if (!port) { g_ports.push_back(Port{}); port = &g_ports.back(); port->key = key; }
        Col c; c.h = h; c.inLen = caps.InputReportByteLength; c.outLen = caps.OutputReportByteLength;
        c.ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        port->cols.push_back(c);
        if (c.outLen == 20) port->wr = (int)port->cols.size() - 1;
    }
    SetupDiDestroyDeviceInfoList(set);
    for (auto it = g_ports.begin(); it != g_ports.end();) {   // no long-report output: no HID++ 2.0 here
        if (it->wr < 0) {
            for (auto& c : it->cols) { CloseHandle(c.h); CloseHandle(c.ov.hEvent); }
            it = g_ports.erase(it);
        } else ++it;
    }
}

static void armRead(Col& c) {
    if (c.reading) return;
    ResetEvent(c.ov.hEvent);
    DWORD got = 0;
    if (ReadFile(c.h, c.buf, c.inLen, &got, &c.ov) || GetLastError() == ERROR_IO_PENDING) c.reading = true;
}

static void onReport(Port& p, const BYTE* r, int n);

// Wait up to `ms` for reports, handing each to onReport. Returns early once *done is set,
// or (withCtl) when the control event fires. A request never watches the control event:
// it stays signalled until the main loop has acted on it.
static void pump(DWORD ms, const bool* done, bool withCtl) {
    ULONGLONG until = nowMs() + ms;
    for (;;) {
        std::vector<HANDLE> evs; std::vector<std::pair<int, int>> who;
        for (int pi = 0; pi < (int)g_ports.size(); pi++)
            for (int ci = 0; ci < (int)g_ports[pi].cols.size(); ci++) {
                Col& c = g_ports[pi].cols[ci];
                armRead(c);
                if (c.reading && evs.size() < MAXIMUM_WAIT_OBJECTS - 1) { evs.push_back(c.ov.hEvent); who.push_back({ pi, ci }); }
            }
        if (withCtl) evs.push_back(g_ctl);
        ULONGLONG now = nowMs();
        DWORD left = now >= until ? 0 : (DWORD)(until - now);
        DWORD w = WaitForMultipleObjects((DWORD)evs.size(), evs.data(), FALSE, left);
        if (w == WAIT_TIMEOUT || w == WAIT_FAILED || evs.empty()) return;
        DWORD k = w - WAIT_OBJECT_0;
        if (k >= who.size()) { SetEvent(g_ctl); return; }    // control (auto-reset): signal it again for the main loop
        Col& c = g_ports[who[k].first].cols[who[k].second];
        DWORD got = 0;
        bool ok = GetOverlappedResult(c.h, &c.ov, &got, FALSE) != 0;
        c.reading = false;
        if (!ok) { CancelIo(c.h); return; }                  // unplugged: the next rescan drops it
        onReport(g_ports[who[k].first], c.buf, (int)got);
        if (done && *done) return;
    }
}

// The request in flight and its answer.
static BYTE g_qIdx, g_qFeat, g_qFn;
static bool g_qDone = true, g_qOk = false;                   // g_qDone: nothing in flight
static BYTE g_qAns[16];

static bool request(Port& p, BYTE idx, BYTE feat, BYTE fn, const BYTE* par, int n, BYTE* out = nullptr, DWORD ms = 400) {
    Col& c = p.cols[p.wr];
    BYTE rep[20] = { 0x11, idx, feat, (BYTE)((fn << 4) | kSw) };
    for (int i = 0; i < n && i < 16; i++) rep[4 + i] = par[i];
    OVERLAPPED wo = {}; wo.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD wrote = 0;
    BOOL wok = WriteFile(c.h, rep, 20, &wrote, &wo);
    if (!wok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(wo.hEvent, 300) == WAIT_OBJECT_0) wok = GetOverlappedResult(c.h, &wo, &wrote, FALSE);
        else { CancelIo(c.h); wok = FALSE; }
    }
    CloseHandle(wo.hEvent);
    if (!wok) return false;
    g_qIdx = idx; g_qFeat = feat; g_qFn = (BYTE)((fn << 4) | kSw); g_qDone = false; g_qOk = false;
    pump(ms, &g_qDone, false);
    bool ok = g_qDone && g_qOk;
    if (ok && out) memcpy(out, g_qAns, 16);
    g_qDone = true;
    return ok;
}

static BYTE featureIndex(Port& p, BYTE idx, WORD id) {
    BYTE par[2] = { (BYTE)(id >> 8), (BYTE)id }, a[16];
    return request(p, idx, 0x00, 0, par, 2, a) ? a[0] : 0;
}

static void setDivert(Port& p, Dev& d, WORD cid, bool on) {
    BYTE par[5] = { (BYTE)(cid >> 8), (BYTE)cid, (BYTE)(on ? 0x03 : 0x02), 0, 0 };   // divert + valid / valid only
    if (request(p, d.idx, d.rc, 3, par, 5)) {
        if (cid == kCidThumb) d.divThumb = on; else d.divMode = on;
    }
}

static void applySmartShift(Port& p, Dev& d) {
    int m = g_hooks.smartShift ? g_hooks.smartShift() : 0;
    if (m <= 0 || m == d.ssSet || (!d.ss && !d.ss2)) return;
    static const int thr[6] = { 0, 0, 0, 8, 16, 30 };
    BYTE mode = (BYTE)(m == 2 ? 1 : 2);                       // 1 free spin · 2 ratchet
    BYTE dis  = (BYTE)(m == 1 ? 0xFF : m == 2 ? 0 : thr[m]);  // 0xFF: never frees itself
    BYTE par[3] = { mode, dis, 0 };
    bool ok = d.ss2 ? request(p, d.idx, d.ss2, 2, par, 3)    // enhanced: setStatus (mode, threshold, torque)
                    : request(p, d.idx, d.ss, 1, par, 3);    // setRatchetControlMode
    if (ok) d.ssSet = m;
}

static void applyDevice(Port& p, Dev& d) {
    bool on = g_hooks.enabled && g_hooks.enabled();
    bool wantThumb = on && d.thumbOk;
    bool wantMode  = on && d.modeOk && g_hooks.wantModeButton && g_hooks.wantModeButton();
    if (d.rc) {
        if (wantThumb != d.divThumb) setDivert(p, d, kCidThumb, wantThumb);
        if (wantMode != d.divMode)   setDivert(p, d, kCidMode, wantMode);
    }
    if (on) applySmartShift(p, d);
}

// Probe one device index: HID++ 2.0? which features? which controls can be diverted?
static void initDevice(Port& p, BYTE idx) {
    for (auto it = p.devs.begin(); it != p.devs.end(); ++it) if (it->idx == idx) { p.devs.erase(it); break; }
    BYTE par[3] = { 0, 0, 0x5A }, a[16];
    if (!request(p, idx, 0x00, 1, par, 3, a, 250) || a[0] < 2) return;   // ping: protocol major >= 2
    Dev d; d.idx = idx;
    d.rc  = featureIndex(p, idx, 0x1B04);
    d.ss  = featureIndex(p, idx, 0x2110);
    d.ss2 = featureIndex(p, idx, 0x2111);
    if (BYTE nm = featureIndex(p, idx, 0x0005)) {             // device name, 16 characters at a time
        if (request(p, idx, nm, 0, nullptr, 0, a)) {
            int len = a[0];
            for (int at = 0; at < len && at < 64;) {
                BYTE q[1] = { (BYTE)at }, b[16];
                if (!request(p, idx, nm, 1, q, 1, b)) break;
                int k = 0;
                for (; k < 16 && at < len; k++, at++) d.name += (wchar_t)b[k];
                if (!k) break;
            }
        }
    }
    if (d.rc && request(p, idx, d.rc, 0, nullptr, 0, a)) {
        int n = a[0];
        for (int i = 0; i < n && i < 64; i++) {
            BYTE q[1] = { (BYTE)i }, b[16];
            if (!request(p, idx, d.rc, 1, q, 1, b)) continue;
            WORD cid = (WORD)((b[0] << 8) | b[1]);
            bool divertable = (b[4] & 0x20) != 0;
            if (cid == kCidThumb && divertable) d.thumbOk = true;
            if (cid == kCidMode && divertable)  d.modeOk = true;
        }
    }
    p.devs.push_back(d);
    Dev& dd = p.devs.back();
    applyDevice(p, dd);
    if (dd.thumbOk && g_hooks.found) g_hooks.found(dd.name.empty() ? L"Logitech mouse" : dd.name);
    std::lock_guard<std::mutex> lk(g_stMx);
    g_status = dd.name.empty() ? L"Logitech mouse" : dd.name;
}

static void initPort(Port& p) {
    initDevice(p, 0xFF);                                     // Bluetooth / USB cable: the mouse itself
    bool direct = false;
    for (auto& d : p.devs) if (d.idx == 0xFF) direct = true;
    if (!direct) for (BYTE i = 1; i <= 6; i++) initDevice(p, i);   // a receiver: paired slots 1-6
}

static void onReport(Port& p, const BYTE* r, int n) {
    if (n < 7) return;
    // The answer we are waiting for, or its error (2.0: 0xFF ...; 1.0 receiver: 0x8F ...).
    if (!g_qDone && r[1] == g_qIdx) {
        if (r[0] == 0x11 && r[2] == g_qFeat && r[3] == g_qFn) {
            memset(g_qAns, 0, 16); memcpy(g_qAns, r + 4, n - 4 > 16 ? 16 : n - 4);
            g_qOk = true; g_qDone = true; return;
        }
        if ((r[2] == 0xFF || r[2] == 0x8F) && r[3] == g_qFeat && r[4] == g_qFn) { g_qOk = false; g_qDone = true; return; }
    }
    // Receiver: a paired device connected or woke up. Its diverts are gone; set them again.
    if (r[0] == 0x10 && r[2] == 0x41 && r[1] >= 1 && r[1] <= 6) {
        if (!(r[4] & 0x40)) { p.retryAt[r[1]] = nowMs() + 1200; SetEvent(g_ctl); }   // the main loop times the retry
        else for (auto& d : p.devs) if (d.idx == r[1]) releaseHeld(d);   // link lost
        return;
    }
    // Diverted buttons: the controls held down right now, up to four.
    if (r[0] == 0x11 && (r[3] & 0x0F) == 0)
        for (auto& d : p.devs) {
            if (d.idx != r[1] || !d.rc || r[2] != d.rc || (r[3] >> 4) != 0) continue;
            bool thumb = false, mode = false;
            for (int i = 0; i < 4; i++) {
                WORD cid = (WORD)((r[4 + 2 * i] << 8) | r[5 + 2 * i]);
                if (cid == kCidThumb) thumb = true;
                if (cid == kCidMode)  mode = true;
            }
            if (thumb != d.thumbDown) { d.thumbDown = thumb; if (g_hooks.button) g_hooks.button(8, thumb); }
            if (mode != d.modeDown)   { d.modeDown = mode;   if (g_hooks.button) g_hooks.button(9, mode); }
        }
}

static void undivertAll() {
    for (auto& p : g_ports)
        for (auto& d : p.devs) {
            if (d.divThumb) setDivert(p, d, kCidThumb, false);
            if (d.divMode)  setDivert(p, d, kCidMode, false);
        }
}

static void threadMain() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    while (!g_stop.load()) {
        bool on = g_hooks.enabled && g_hooks.enabled();
        if (g_rescan.exchange(false)) {
            undivertAll();
            closePorts();
            { std::lock_guard<std::mutex> lk(g_stMx); g_status.clear(); }
            if (on && !vendorRunning()) {
                openPorts();
                for (auto& p : g_ports) initPort(p);
            }
            g_apply.store(false);
        }
        if (g_apply.exchange(false))
            for (auto& p : g_ports) for (auto& d : p.devs) applyDevice(p, d);
        ULONGLONG now = nowMs();
        DWORD wait = INFINITE;                       // idle: sleep until a report, a request or a retry is due
        for (auto& p : g_ports)
            for (BYTE i = 1; i <= 6; i++)
                if (p.retryAt[i] && now >= p.retryAt[i]) { p.retryAt[i] = 0; initDevice(p, i); }
        now = nowMs();
        for (auto& p : g_ports)
            for (BYTE i = 1; i <= 6; i++)
                if (p.retryAt[i]) wait = std::min<DWORD>(wait, p.retryAt[i] > now ? (DWORD)(p.retryAt[i] - now) : 0);
        if (g_ports.empty()) { WaitForSingleObject(g_ctl, INFINITE); continue; }
        pump(wait, nullptr, true);
        if (WaitForSingleObject(g_ctl, 0) == WAIT_OBJECT_0) continue;
    }
    undivertAll();
    closePorts();
}

// Public API (any thread).
static void Start() {
    if (g_thr.joinable()) return;
    g_ctl = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_stop.store(false); g_rescan.store(true);
    g_thr = std::thread(threadMain);
}
static void Rescan() { g_rescan.store(true); if (g_ctl) SetEvent(g_ctl); }   // devices came or went, or the switch flipped
static void Apply()  { g_apply.store(true);  if (g_ctl) SetEvent(g_ctl); }   // maps or SmartShift changed
static void Stop() {
    if (!g_thr.joinable()) return;
    g_stop.store(true); SetEvent(g_ctl);
    g_thr.join();
}
static std::wstring Status() { std::lock_guard<std::mutex> lk(g_stMx); return g_status; }

} // namespace logi
