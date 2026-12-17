#include "display.h"
#include "hypr.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <type_traits>

namespace smooly { namespace lnx {

// ---- pure ------------------------------------------------------------------------------
double pickHz(const std::vector<Monitor>& mons, bool havePtr, double px, double py) {
    if (havePtr)
        for (const Monitor& m : mons)
            if (m.hz > 0 && m.w > 0 && m.h > 0 && px >= m.x && py >= m.y && px < m.x + m.w && py < m.y + m.h) return m.hz;
    for (const Monitor& m : mons) if (m.focused && m.hz > 0) return m.hz;
    double best = 0;
    for (const Monitor& m : mons) best = std::max(best, m.hz);
    return best;
}

bool ratesDiffer(const std::vector<Monitor>& mons) {
    double lo = 0, hi = 0;
    for (const Monitor& m : mons) {
        if (m.hz <= 0) continue;
        if (lo == 0 || m.hz < lo) lo = m.hz;
        hi = std::max(hi, m.hz);
    }
    return hi - lo > 0.01;
}

double modeHz(uint32_t dotClock, uint32_t htotal, uint32_t vtotal, uint32_t flags) {
    if (!dotClock || !htotal || !vtotal) return 0.0;
    double v = vtotal;
    if (flags & 32) v *= 2;                 // double scan: every line twice
    double hz = (double)dotClock / ((double)htotal * v);
    if (flags & 16) hz *= 2;                // interlaced: a field per pass
    return hz;
}

namespace hypr {
namespace {
// Just enough JSON for hyprctl's replies: objects, arrays, strings, numbers, literals.
struct Json {
    const std::string& s;
    size_t i = 0;
    void ws() { while (i < s.size() && std::isspace((unsigned char)s[i])) i++; }
    bool eat(char c) { ws(); if (i < s.size() && s[i] == c) { i++; return true; } return false; }
    bool str(std::string* out) {
        ws();
        if (i >= s.size() || s[i] != '"') return false;
        std::string v;
        for (i++; i < s.size() && s[i] != '"'; i++) {
            if (s[i] == '\\' && i + 1 < s.size()) { i++; v += s[i] == 'n' ? '\n' : s[i] == 't' ? '\t' : s[i]; }
            else v += s[i];
        }
        if (i >= s.size()) return false;
        i++;
        if (out) *out = std::move(v);
        return true;
    }
    bool num(double* out) {
        ws();
        const char* b = s.c_str() + i;
        char* e = nullptr;
        const double v = std::strtod(b, &e);
        if (e == b) return false;
        i += (size_t)(e - b);
        *out = v;
        return true;
    }
    bool boolean(bool* out) {
        ws();
        if (!s.compare(i, 4, "true")) { i += 4; *out = true; return true; }
        if (!s.compare(i, 5, "false")) { i += 5; *out = false; return true; }
        return false;
    }
    bool skip() {
        ws();
        if (i >= s.size()) return false;
        const char c = s[i];
        if (c == '"') return str(nullptr);
        if (c == '{' || c == '[') {
            const char close = c == '{' ? '}' : ']';
            i++;
            if (eat(close)) return true;
            for (;;) {
                if (c == '{') { if (!str(nullptr) || !eat(':')) return false; }
                if (!skip()) return false;
                if (eat(',')) continue;
                return eat(close);
            }
        }
        while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' && !std::isspace((unsigned char)s[i])) i++;
        return true;
    }
};
} // namespace

std::vector<Monitor> parseMonitors(const std::string& json) {
    std::vector<Monitor> out;
    Json j{ json };
    if (!j.eat('[')) return out;
    if (j.eat(']')) return out;
    for (;;) {
        if (!j.eat('{')) return out;
        Monitor m;
        double width = 0, height = 0, scale = 1, transform = 0;
        bool disabled = false;
        if (!j.eat('}')) {
            for (;;) {
                std::string key;
                if (!j.str(&key) || !j.eat(':')) return out;
                bool ok = true;
                if (key == "name") ok = j.str(&m.name);
                else if (key == "x") ok = j.num(&m.x);
                else if (key == "y") ok = j.num(&m.y);
                else if (key == "width") ok = j.num(&width);
                else if (key == "height") ok = j.num(&height);
                else if (key == "scale") ok = j.num(&scale);
                else if (key == "transform") ok = j.num(&transform);
                else if (key == "refreshRate") ok = j.num(&m.hz);
                else if (key == "focused") ok = j.boolean(&m.focused);
                else if (key == "disabled") ok = j.boolean(&disabled);
                else ok = j.skip();
                if (!ok) return out;
                if (j.eat(',')) continue;
                if (j.eat('}')) break;
                return out;
            }
        }
        if (scale <= 0) scale = 1;
        m.scale = scale;
        const bool sideways = ((int)transform & 1) != 0;     // 90 / 270, flipped or not
        m.w = (sideways ? height : width) / scale;
        m.h = (sideways ? width : height) / scale;
        if (!disabled) out.push_back(std::move(m));
        if (j.eat(',')) continue;
        j.eat(']');
        return out;
    }
}

bool parseCursorPos(const std::string& json, double* x, double* y) {
    Json j{ json };
    if (!j.eat('{')) return false;
    bool hx = false, hy = false;
    for (;;) {
        std::string key;
        if (!j.str(&key) || !j.eat(':')) return false;
        if (key == "x") hx = j.num(x);
        else if (key == "y") hy = j.num(y);
        else if (!j.skip()) return false;
        if (j.eat(',')) continue;
        break;
    }
    return hx && hy;
}
} // namespace hypr

// ---- Hyprland --------------------------------------------------------------------------
namespace {
class HyprDisplay : public Display {
public:
    const char* name() const override { return "Hyprland"; }
    bool monitors(std::vector<Monitor>* out) override {
        std::string r;
        if (!hypr::request("j/monitors", &r)) return false;
        *out = hypr::parseMonitors(r);
        return !out->empty();
    }
    bool pointer(double* x, double* y) override {
        std::string r;
        return hypr::request("j/cursorpos", &r) && hypr::parseCursorPos(r, x, y);
    }
};

// Resolve every symbol in `syms` from `lib`; false when one is missing.
template <class... P> bool resolve(void* lib, std::pair<P*, const char*>... syms) {
    bool ok = true;
    auto one = [&](auto p) { void* s = dlsym(lib, p.second); if (!s) ok = false; *p.first = reinterpret_cast<std::remove_pointer_t<decltype(p.first)>>(s); };
    (one(syms), ...);
    return ok;
}

// ---- Wayland: wl_output ----------------------------------------------------------------
// The few libwayland-client types used, as wayland-client-core.h declares them.
struct wl_proxy; struct wl_display;
struct wl_interface { const char* name; int version; /* methods, events: not read here */ };

class WaylandDisplay : public Display {
public:
    ~WaylandDisplay() override {
        if (d_) {
            for (auto& o : outs_) if (o.proxy) destroy_(o.proxy);
            if (reg_) destroy_(reg_);
            disconnect_(d_);
        }
        if (lib_) dlclose(lib_);
    }
    bool init() {
        lib_ = dlopen("libwayland-client.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!lib_) return false;
        if (!resolve(lib_, std::make_pair(&connect_, "wl_display_connect"), std::make_pair(&disconnect_, "wl_display_disconnect"),
                     std::make_pair(&getFd_, "wl_display_get_fd"), std::make_pair(&roundtrip_, "wl_display_roundtrip"),
                     std::make_pair(&dispatch_, "wl_display_dispatch"), std::make_pair(&flush_, "wl_display_flush"),
                     std::make_pair(&marshalCtor_, "wl_proxy_marshal_constructor"),
                     std::make_pair(&marshalCtorV_, "wl_proxy_marshal_constructor_versioned"),
                     std::make_pair(&addListener_, "wl_proxy_add_listener"), std::make_pair(&destroy_, "wl_proxy_destroy")))
            return false;
        registryIface_ = static_cast<const wl_interface*>(dlsym(lib_, "wl_registry_interface"));
        outputIface_ = static_cast<const wl_interface*>(dlsym(lib_, "wl_output_interface"));
        if (!registryIface_ || !outputIface_) return false;
        d_ = connect_(nullptr);
        if (!d_) return false;
        // wl_display_get_registry (opcode 1) and its listener, as the inline wrappers in
        // wayland-client-protocol.h do it.
        reg_ = marshalCtor_(reinterpret_cast<wl_proxy*>(d_), 1, registryIface_, nullptr);
        if (!reg_) return false;
        addListener_(reg_, reinterpret_cast<void (**)(void)>(const_cast<RegistryListener*>(&kRegistry)), this);
        // Twice: the first delivers the globals, the second the outputs' events.
        return roundtrip_(d_) >= 0 && roundtrip_(d_) >= 0;
    }
    const char* name() const override { return "Wayland"; }
    int fd() const override { return d_ && !dead_ ? getFd_(d_) : -1; }
    bool dispatch() override {
        changed_ = false;
        if (dispatch_(d_) < 0) { dead_ = true; return false; }   // the compositor went away
        flush_(d_);                                              // binds made for new outputs
        return changed_;
    }
    bool monitors(std::vector<Monitor>* out) override {
        out->clear();
        for (const Out& o : outs_) if (o.m.hz > 0) out->push_back(o.m);
        return !out->empty();
    }

private:
    struct Out { uint32_t global = 0; wl_proxy* proxy = nullptr; Monitor m; };
    void* lib_ = nullptr;
    wl_display* d_ = nullptr;
    wl_proxy* reg_ = nullptr;
    const wl_interface* registryIface_ = nullptr;
    const wl_interface* outputIface_ = nullptr;
    std::vector<Out> outs_;
    bool changed_ = false, dead_ = false;

    wl_display* (*connect_)(const char*) = nullptr;
    void (*disconnect_)(wl_display*) = nullptr;
    int (*getFd_)(wl_display*) = nullptr;
    int (*roundtrip_)(wl_display*) = nullptr;
    int (*dispatch_)(wl_display*) = nullptr;
    int (*flush_)(wl_display*) = nullptr;
    wl_proxy* (*marshalCtor_)(wl_proxy*, uint32_t, const wl_interface*, ...) = nullptr;
    wl_proxy* (*marshalCtorV_)(wl_proxy*, uint32_t, const wl_interface*, uint32_t, ...) = nullptr;
    int (*addListener_)(wl_proxy*, void (**)(void), void*) = nullptr;
    void (*destroy_)(wl_proxy*) = nullptr;

    Out* find(wl_proxy* p) { for (auto& o : outs_) if (o.proxy == p) return &o; return nullptr; }

    // wl_registry events
    static void onGlobal(void* data, wl_proxy* reg, uint32_t name, const char* iface, uint32_t version) {
        auto* self = static_cast<WaylandDisplay*>(data);
        if (std::strcmp(iface, "wl_output") != 0) return;
        const uint32_t v = std::min<uint32_t>(version, 4);
        // wl_registry_bind (opcode 0): new_id with its interface name and version spelled out.
        wl_proxy* o = self->marshalCtorV_(reg, 0, self->outputIface_, v, name, self->outputIface_->name, v, nullptr);
        if (!o) return;
        Out out; out.global = name; out.proxy = o;
        self->outs_.push_back(out);
        self->addListener_(o, reinterpret_cast<void (**)(void)>(const_cast<OutputListener*>(&kOutput)), self);
        self->changed_ = true;
    }
    static void onGlobalRemove(void* data, wl_proxy*, uint32_t name) {
        auto* self = static_cast<WaylandDisplay*>(data);
        for (auto it = self->outs_.begin(); it != self->outs_.end(); ++it)
            if (it->global == name) { self->destroy_(it->proxy); self->outs_.erase(it); self->changed_ = true; return; }
    }
    // wl_output events (version 4)
    static void onGeometry(void* data, wl_proxy* o, int32_t x, int32_t y, int32_t, int32_t, int32_t, const char*, const char*, int32_t) {
        if (Out* out = static_cast<WaylandDisplay*>(data)->find(o)) { out->m.x = x; out->m.y = y; }
    }
    static void onMode(void* data, wl_proxy* o, uint32_t flags, int32_t w, int32_t h, int32_t refresh) {
        auto* self = static_cast<WaylandDisplay*>(data);
        if (!(flags & 1)) return;                               // WL_OUTPUT_MODE_CURRENT
        if (Out* out = self->find(o)) {
            const double hz = refresh / 1000.0;                 // mHz
            if (hz != out->m.hz) self->changed_ = true;
            out->m.hz = hz; out->m.w = w; out->m.h = h;
        }
    }
    static void onDone(void* data, wl_proxy*) { static_cast<WaylandDisplay*>(data)->changed_ = true; }
    static void onScale(void*, wl_proxy*, int32_t) {}
    static void onName(void* data, wl_proxy* o, const char* n) {
        if (Out* out = static_cast<WaylandDisplay*>(data)->find(o)) out->m.name = n ? n : "";
    }
    static void onDescription(void*, wl_proxy*, const char*) {}

    struct RegistryListener {
        void (*global)(void*, wl_proxy*, uint32_t, const char*, uint32_t);
        void (*globalRemove)(void*, wl_proxy*, uint32_t);
    };
    struct OutputListener {
        void (*geometry)(void*, wl_proxy*, int32_t, int32_t, int32_t, int32_t, int32_t, const char*, const char*, int32_t);
        void (*mode)(void*, wl_proxy*, uint32_t, int32_t, int32_t, int32_t);
        void (*done)(void*, wl_proxy*);
        void (*scale)(void*, wl_proxy*, int32_t);
        void (*name)(void*, wl_proxy*, const char*);
        void (*description)(void*, wl_proxy*, const char*);
    };
    static const RegistryListener kRegistry;
    static const OutputListener kOutput;
};
const WaylandDisplay::RegistryListener WaylandDisplay::kRegistry = { onGlobal, onGlobalRemove };
const WaylandDisplay::OutputListener WaylandDisplay::kOutput = { onGeometry, onMode, onDone, onScale, onName, onDescription };

// ---- X11: RandR ------------------------------------------------------------------------
// The libxcb / libxcb-randr types used, laid out as in xcb.h, xproto.h and randr.h.
struct xcb_connection_t;
struct xcb_cookie { unsigned int sequence; };
struct xcb_screen_t { uint32_t root; };
struct xcb_screen_iterator_t { xcb_screen_t* data; int rem; int index; };
struct xcb_setup_t;
struct xcb_generic_event_t;
struct xcb_generic_error_t;
struct xcb_query_pointer_reply_t {
    uint8_t response_type, same_screen; uint16_t sequence; uint32_t length;
    uint32_t root, child; int16_t root_x, root_y, win_x, win_y; uint16_t mask; uint8_t pad0[2];
};
struct xcb_randr_query_version_reply_t {
    uint8_t response_type, pad0; uint16_t sequence; uint32_t length; uint32_t major_version, minor_version;
};
struct xcb_randr_get_screen_resources_current_reply_t {
    uint8_t response_type, pad0; uint16_t sequence; uint32_t length;
    uint32_t timestamp, config_timestamp; uint16_t num_crtcs, num_outputs, num_modes, names_len; uint8_t pad1[8];
};
struct xcb_randr_mode_info_t {
    uint32_t id; uint16_t width, height; uint32_t dot_clock;
    uint16_t hsync_start, hsync_end, htotal, hskew, vsync_start, vsync_end, vtotal, name_len; uint32_t mode_flags;
};
struct xcb_randr_get_crtc_info_reply_t {
    uint8_t response_type, status; uint16_t sequence; uint32_t length; uint32_t timestamp;
    int16_t x, y; uint16_t width, height; uint32_t mode; uint16_t rotation, rotations, num_outputs, num_possible_outputs;
};
static_assert(sizeof(xcb_randr_mode_info_t) == 32, "RandR ModeInfo is 32 bytes on the wire");
static_assert(sizeof(xcb_randr_get_screen_resources_current_reply_t) == 32, "reply header");
static_assert(sizeof(xcb_randr_get_crtc_info_reply_t) == 32, "reply header");

class X11Display : public Display {
public:
    ~X11Display() override {
        if (c_) disconnect_(c_);
        if (randr_) dlclose(randr_);
        if (xcb_) dlclose(xcb_);
    }
    bool init() {
        xcb_ = dlopen("libxcb.so.1", RTLD_NOW | RTLD_LOCAL);
        randr_ = dlopen("libxcb-randr.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!xcb_ || !randr_) return false;
        if (!resolve(xcb_, std::make_pair(&connect_, "xcb_connect"), std::make_pair(&disconnect_, "xcb_disconnect"),
                     std::make_pair(&hasError_, "xcb_connection_has_error"), std::make_pair(&getFd_, "xcb_get_file_descriptor"),
                     std::make_pair(&flush_, "xcb_flush"), std::make_pair(&getSetup_, "xcb_get_setup"),
                     std::make_pair(&roots_, "xcb_setup_roots_iterator"), std::make_pair(&pollEvent_, "xcb_poll_for_event"),
                     std::make_pair(&queryPointer_, "xcb_query_pointer"), std::make_pair(&queryPointerReply_, "xcb_query_pointer_reply")))
            return false;
        if (!resolve(randr_, std::make_pair(&version_, "xcb_randr_query_version"), std::make_pair(&versionReply_, "xcb_randr_query_version_reply"),
                     std::make_pair(&resources_, "xcb_randr_get_screen_resources_current"),
                     std::make_pair(&resourcesReply_, "xcb_randr_get_screen_resources_current_reply"),
                     std::make_pair(&crtcs_, "xcb_randr_get_screen_resources_current_crtcs"),
                     std::make_pair(&crtcsLen_, "xcb_randr_get_screen_resources_current_crtcs_length"),
                     std::make_pair(&modes_, "xcb_randr_get_screen_resources_current_modes"),
                     std::make_pair(&modesLen_, "xcb_randr_get_screen_resources_current_modes_length"),
                     std::make_pair(&crtcInfo_, "xcb_randr_get_crtc_info"), std::make_pair(&crtcInfoReply_, "xcb_randr_get_crtc_info_reply"),
                     std::make_pair(&selectInput_, "xcb_randr_select_input")))
            return false;
        int screen = 0;
        c_ = connect_(nullptr, &screen);
        if (!c_ || hasError_(c_)) return false;
        xcb_screen_iterator_t it = roots_(getSetup_(c_));
        for (int i = 0; i < screen && it.rem > 0; i++) { it.data++; it.rem--; }   // xcb_screen_next, for the plain case
        if (!it.data) return false;
        root_ = it.data->root;
        // GetScreenResourcesCurrent is RandR 1.3.
        xcb_randr_query_version_reply_t* v = versionReply_(c_, version_(c_, 1, 3), nullptr);
        const bool ok = v && (v->major_version > 1 || (v->major_version == 1 && v->minor_version >= 3));
        std::free(v);
        if (!ok) return false;
        selectInput_(c_, root_, 1 | 2 | 4);       // screen, CRTC and output changes
        flush_(c_);
        return true;
    }
    const char* name() const override { return "X11"; }
    int fd() const override { return c_ && !hasError_(c_) ? getFd_(c_) : -1; }
    bool dispatch() override {
        bool any = false;
        while (xcb_generic_event_t* e = pollEvent_(c_)) { any = true; std::free(e); }   // only RandR events are selected
        return any;
    }
    bool monitors(std::vector<Monitor>* out) override {
        out->clear();
        auto* res = resourcesReply_(c_, resources_(c_, root_), nullptr);
        if (!res) return false;
        const uint32_t* crtcs = crtcs_(res);
        const int ncrtc = crtcsLen_(res);
        const xcb_randr_mode_info_t* modes = modes_(res);
        const int nmode = modesLen_(res);
        std::vector<xcb_cookie> cookies;
        for (int i = 0; i < ncrtc; i++) cookies.push_back(crtcInfo_(c_, crtcs[i], res->config_timestamp));
        for (int i = 0; i < ncrtc; i++) {
            auto* ci = crtcInfoReply_(c_, cookies[(size_t)i], nullptr);
            if (!ci) continue;
            if (ci->status == 0 && ci->mode != 0 && ci->width && ci->height) {
                for (int k = 0; k < nmode; k++) {
                    if (modes[k].id != ci->mode) continue;
                    Monitor m;
                    m.name = "crtc" + std::to_string(crtcs[i]);
                    m.x = ci->x; m.y = ci->y; m.w = ci->width; m.h = ci->height;
                    m.hz = modeHz(modes[k].dot_clock, modes[k].htotal, modes[k].vtotal, modes[k].mode_flags);
                    if (m.hz > 0) out->push_back(m);
                    break;
                }
            }
            std::free(ci);
        }
        std::free(res);
        return !out->empty();
    }
    bool pointer(double* x, double* y) override {
        auto* r = queryPointerReply_(c_, queryPointer_(c_, root_), nullptr);
        if (!r) return false;
        const bool ok = r->same_screen != 0;
        *x = r->root_x; *y = r->root_y;
        std::free(r);
        return ok;
    }

private:
    void* xcb_ = nullptr; void* randr_ = nullptr;
    xcb_connection_t* c_ = nullptr;
    uint32_t root_ = 0;
    xcb_connection_t* (*connect_)(const char*, int*) = nullptr;
    void (*disconnect_)(xcb_connection_t*) = nullptr;
    int (*hasError_)(xcb_connection_t*) = nullptr;
    int (*getFd_)(xcb_connection_t*) = nullptr;
    int (*flush_)(xcb_connection_t*) = nullptr;
    const xcb_setup_t* (*getSetup_)(xcb_connection_t*) = nullptr;
    xcb_screen_iterator_t (*roots_)(const xcb_setup_t*) = nullptr;
    xcb_generic_event_t* (*pollEvent_)(xcb_connection_t*) = nullptr;
    xcb_cookie (*queryPointer_)(xcb_connection_t*, uint32_t) = nullptr;
    xcb_query_pointer_reply_t* (*queryPointerReply_)(xcb_connection_t*, xcb_cookie, xcb_generic_error_t**) = nullptr;
    xcb_cookie (*version_)(xcb_connection_t*, uint32_t, uint32_t) = nullptr;
    xcb_randr_query_version_reply_t* (*versionReply_)(xcb_connection_t*, xcb_cookie, xcb_generic_error_t**) = nullptr;
    xcb_cookie (*resources_)(xcb_connection_t*, uint32_t) = nullptr;
    xcb_randr_get_screen_resources_current_reply_t* (*resourcesReply_)(xcb_connection_t*, xcb_cookie, xcb_generic_error_t**) = nullptr;
    uint32_t* (*crtcs_)(const xcb_randr_get_screen_resources_current_reply_t*) = nullptr;
    int (*crtcsLen_)(const xcb_randr_get_screen_resources_current_reply_t*) = nullptr;
    xcb_randr_mode_info_t* (*modes_)(const xcb_randr_get_screen_resources_current_reply_t*) = nullptr;
    int (*modesLen_)(const xcb_randr_get_screen_resources_current_reply_t*) = nullptr;
    xcb_cookie (*crtcInfo_)(xcb_connection_t*, uint32_t, uint32_t) = nullptr;
    xcb_randr_get_crtc_info_reply_t* (*crtcInfoReply_)(xcb_connection_t*, xcb_cookie, xcb_generic_error_t**) = nullptr;
    xcb_cookie (*selectInput_)(xcb_connection_t*, uint32_t, uint16_t) = nullptr;
};
} // namespace

std::unique_ptr<Display> Display::createHyprland() {
    if (!hypr::available()) return nullptr;
    return std::make_unique<HyprDisplay>();
}
std::unique_ptr<Display> Display::createWayland() {
    const char* w = std::getenv("WAYLAND_DISPLAY");
    if (!w || !*w) return nullptr;
    auto d = std::make_unique<WaylandDisplay>();
    if (!d->init()) return nullptr;
    return d;
}
std::unique_ptr<Display> Display::createX11() {
    const char* x = std::getenv("DISPLAY");
    if (!x || !*x) return nullptr;
    auto d = std::make_unique<X11Display>();
    if (!d->init()) return nullptr;
    return d;
}
std::unique_ptr<Display> Display::create(bool hyprland) {
    if (hyprland) if (auto d = createHyprland()) return d;
    // On a Wayland session DISPLAY is Xwayland, whose RandR only mirrors the outputs:
    // ask the compositor itself first.
    if (auto d = createWayland()) return d;
    return createX11();
}

}} // namespace smooly::lnx
