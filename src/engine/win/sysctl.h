// sysctl.h: system actions that need COM or a driver API (audio endpoints, monitor
// brightness, hidden commands). Self-contained Win32; every entry point is safe to call
// from a throwaway worker thread and never from the hook thread.
#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <wbemidl.h>
#include <physicalmonitorenumerationapi.h>
#include <string>
#include <vector>

// GUIDs spelled out here so the build doesn't depend on which uuid libraries a MinGW
// release happens to ship.
static const GUID kCLSID_MMDeviceEnumerator = { 0xBCDE0395, 0xE52F, 0x467C, { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E } };
static const GUID kIID_IMMDeviceEnumerator  = { 0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } };
static const GUID kIID_IAudioEndpointVolume = { 0x5CDF2C82, 0x841E, 0x4546, { 0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A } };
static const GUID kCLSID_PolicyConfig       = { 0x870AF99C, 0x171D, 0x4F9E, { 0xAF, 0x0D, 0xE6, 0x3D, 0xF4, 0x0C, 0x2B, 0xC9 } };
static const GUID kIID_IPolicyConfig        = { 0xF8679F50, 0x850A, 0x41CF, { 0x9C, 0x72, 0x43, 0x0F, 0x29, 0x02, 0x90, 0xC8 } };
static const GUID kCLSID_WbemLocator        = { 0x4590F811, 0x1D3A, 0x11D0, { 0x89, 0x1F, 0x00, 0xAA, 0x00, 0x4B, 0x2E, 0x24 } };
static const GUID kIID_IWbemLocator         = { 0xDC12A687, 0x737F, 0x11CF, { 0x88, 0x4D, 0x00, 0xAA, 0x00, 0x4B, 0x2E, 0x24 } };
static const PROPERTYKEY kPKEY_FriendlyName = { { 0xA45C254E, 0xDF1C, 0x4EFD, { 0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0 } }, 14 };

// Undocumented, but stable since Windows 7 and what every audio-switcher uses: the only
// way to change the default endpoint. Only SetDefaultEndpoint is called; the rest of the
// vtable is declared to keep the slot order right.
struct IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR, ERole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

template <class T> static void comRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

static std::wstring endpointName(IMMDevice* d) {
    std::wstring n;
    IPropertyStore* ps = nullptr;
    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(ps->GetValue(kPKEY_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) n = v.pwszVal;
        PropVariantClear(&v);
        ps->Release();
    }
    return n;
}

// Toggle the default recording device's mute. Returns 1 muted, 0 live, -1 no microphone.
static int SysToggleMicMute() {
    int result = -1;
    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IAudioEndpointVolume* vol = nullptr;
    if (SUCCEEDED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator, (void**)&en))
        && SUCCEEDED(en->GetDefaultAudioEndpoint(eCapture, eCommunications, &dev))
        && SUCCEEDED(dev->Activate(kIID_IAudioEndpointVolume, CLSCTX_ALL, nullptr, (void**)&vol))) {
        BOOL m = FALSE;
        if (SUCCEEDED(vol->GetMute(&m)) && SUCCEEDED(vol->SetMute(!m, nullptr))) result = m ? 0 : 1;
    }
    comRelease(vol); comRelease(dev); comRelease(en);
    return result;
}

// Make the next active playback device the default for every role. Returns its name,
// or "" when there is only one device (or switching failed).
static std::wstring SysNextAudioOutput() {
    std::wstring name;
    IMMDeviceEnumerator* en = nullptr; IMMDeviceCollection* col = nullptr; IMMDevice* def = nullptr;
    if (FAILED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator, (void**)&en))) return name;
    LPWSTR defId = nullptr;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &def))) def->GetId(&defId);
    UINT n = 0;
    if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && SUCCEEDED(col->GetCount(&n)) && n > 1) {
        UINT cur = 0;
        for (UINT i = 0; i < n; i++) {
            IMMDevice* d = nullptr; LPWSTR id = nullptr;
            if (SUCCEEDED(col->Item(i, &d)) && SUCCEEDED(d->GetId(&id)) && defId && !lstrcmpW(id, defId)) cur = i;
            if (id) CoTaskMemFree(id);
            comRelease(d);
        }
        IMMDevice* next = nullptr; LPWSTR nextId = nullptr;
        if (SUCCEEDED(col->Item((cur + 1) % n, &next)) && SUCCEEDED(next->GetId(&nextId))) {
            IPolicyConfig* pc = nullptr;
            if (SUCCEEDED(CoCreateInstance(kCLSID_PolicyConfig, nullptr, CLSCTX_ALL, kIID_IPolicyConfig, (void**)&pc))) {
                bool ok = SUCCEEDED(pc->SetDefaultEndpoint(nextId, eConsole));
                pc->SetDefaultEndpoint(nextId, eMultimedia);
                pc->SetDefaultEndpoint(nextId, eCommunications);
                if (ok) name = endpointName(next);
                pc->Release();
            }
        }
        if (nextId) CoTaskMemFree(nextId);
        comRelease(next);
    }
    if (defId) CoTaskMemFree(defId);
    comRelease(def); comRelease(col); comRelease(en);
    return name;
}

// ---- brightness --------------------------------------------------------------
// External monitors take brightness over DDC/CI (dxva2); laptop panels only through the
// WMI WmiMonitorBrightness classes. Try DDC/CI on the monitor under the cursor first,
// then WMI. Returns the new level 0..100, or -1 when neither path works here.
typedef BOOL (WINAPI *PFN_NumPhys)(HMONITOR, LPDWORD);
typedef BOOL (WINAPI *PFN_GetPhys)(HMONITOR, DWORD, LPPHYSICAL_MONITOR);
typedef BOOL (WINAPI *PFN_DestroyPhys)(DWORD, LPPHYSICAL_MONITOR);
typedef BOOL (WINAPI *PFN_GetBright)(HANDLE, LPDWORD, LPDWORD, LPDWORD);
typedef BOOL (WINAPI *PFN_SetBright)(HANDLE, DWORD);

static int ddcBrightnessStep(int pct) {
    static HMODULE dx = LoadLibraryW(L"dxva2.dll");
    if (!dx) return -1;
    auto numPhys = (PFN_NumPhys)GetProcAddress(dx, "GetNumberOfPhysicalMonitorsFromHMONITOR");
    auto getPhys = (PFN_GetPhys)GetProcAddress(dx, "GetPhysicalMonitorsFromHMONITOR");
    auto destroy = (PFN_DestroyPhys)GetProcAddress(dx, "DestroyPhysicalMonitors");
    auto getB    = (PFN_GetBright)GetProcAddress(dx, "GetMonitorBrightness");
    auto setB    = (PFN_SetBright)GetProcAddress(dx, "SetMonitorBrightness");
    if (!numPhys || !getPhys || !destroy || !getB || !setB) return -1;
    POINT pt; GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    DWORD n = 0;
    if (!numPhys(mon, &n) || n == 0) return -1;
    std::vector<PHYSICAL_MONITOR> pm(n);
    if (!getPhys(mon, n, pm.data())) return -1;
    int result = -1;
    for (DWORD i = 0; i < n; i++) {
        DWORD lo = 0, cur = 0, hi = 0;
        if (!getB(pm[i].hPhysicalMonitor, &lo, &cur, &hi) || hi <= lo) continue;
        int span = (int)(hi - lo);
        int v = (int)cur + pct * span / 100;
        if (v < (int)lo) v = (int)lo;
        if (v > (int)hi) v = (int)hi;
        if (setB(pm[i].hPhysicalMonitor, (DWORD)v)) result = (v - (int)lo) * 100 / span;
    }
    destroy(n, pm.data());
    return result;
}

static int wmiBrightnessStep(int pct) {
    int result = -1;
    IWbemLocator* loc = nullptr; IWbemServices* svc = nullptr;
    IEnumWbemClassObject* en = nullptr; IWbemClassObject* obj = nullptr;
    BSTR ns = SysAllocString(L"ROOT\\WMI"), lang = SysAllocString(L"WQL");
    BSTR q1 = SysAllocString(L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE");
    BSTR q2 = SysAllocString(L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=TRUE");
    BSTR method = SysAllocString(L"WmiSetBrightness"), cls = SysAllocString(L"WmiMonitorBrightnessMethods");
    do {
        if (FAILED(CoCreateInstance(kCLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, kIID_IWbemLocator, (void**)&loc))) break;
        if (FAILED(loc->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc))) break;
        CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                          RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        ULONG got = 0; int cur = -1;
        if (FAILED(svc->ExecQuery(lang, q1, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en))) break;
        if (en->Next(2000, 1, &obj, &got) == S_OK && got) {
            VARIANT v; VariantInit(&v);
            if (SUCCEEDED(obj->Get(L"CurrentBrightness", 0, &v, nullptr, nullptr))) cur = (v.vt == VT_UI1) ? v.bVal : (int)v.lVal;
            VariantClear(&v);
        }
        comRelease(obj); comRelease(en);
        if (cur < 0) break;
        int target = cur + pct; if (target < 0) target = 0; if (target > 100) target = 100;
        if (FAILED(svc->ExecQuery(lang, q2, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en))) break;
        if (en->Next(2000, 1, &obj, &got) != S_OK || !got) break;
        VARIANT path; VariantInit(&path);
        if (FAILED(obj->Get(L"__PATH", 0, &path, nullptr, nullptr))) break;
        IWbemClassObject* def = nullptr; IWbemClassObject* in = nullptr;
        if (SUCCEEDED(svc->GetObject(cls, 0, nullptr, &def, nullptr))) {
            IWbemClassObject* sig = nullptr;
            if (SUCCEEDED(def->GetMethod(method, 0, &sig, nullptr)) && sig) {
                if (SUCCEEDED(sig->SpawnInstance(0, &in))) {
                    VARIANT a; VariantInit(&a); a.vt = VT_I4; a.lVal = 0;          // Timeout
                    in->Put(L"Timeout", 0, &a, 0);
                    a.vt = VT_UI1; a.bVal = (BYTE)target;                         // Brightness
                    in->Put(L"Brightness", 0, &a, 0);
                    if (SUCCEEDED(svc->ExecMethod(path.bstrVal, method, 0, nullptr, in, nullptr, nullptr))) result = target;
                    in->Release();
                }
                sig->Release();
            }
            def->Release();
        }
        VariantClear(&path);
    } while (false);
    comRelease(obj); comRelease(en); comRelease(svc); comRelease(loc);
    SysFreeString(ns); SysFreeString(lang); SysFreeString(q1); SysFreeString(q2); SysFreeString(method); SysFreeString(cls);
    return result;
}

// Step the brightness of the screen under the cursor by `pct` points (positive = brighter).
static int SysBrightnessStep(int pct) {
    static int path = 0;   // 0 unknown · 1 DDC/CI works here · 2 WMI works here
    int r = -1;
    if (path != 2) { r = ddcBrightnessStep(pct); if (r >= 0) { path = 1; return r; } }
    r = wmiBrightnessStep(pct);
    if (r >= 0) path = 2;
    return r;
}

// Run a command line with no console window (cmd.exe /c, so pipes and built-ins work).
static void SysRunHidden(const std::wstring& cmd) {
    if (cmd.empty()) return;
    wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring line = L"\"" + std::wstring(sys) + L"\\cmd.exe\" /d /c " + cmd;
    std::vector<wchar_t> buf(line.begin(), line.end()); buf.push_back(0);
    STARTUPINFOW si = { sizeof(si) }; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    if (CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
}
