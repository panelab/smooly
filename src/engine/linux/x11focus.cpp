#include "x11focus.h"
#include <cstdint>
#include <type_traits>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

namespace smooly { namespace lnx {

namespace {
// The few libxcb types used, laid out as in xproto.h / xcb.h.
struct xcb_connection_t;
typedef uint32_t xcb_window_t, xcb_atom_t;
struct xcb_cookie { unsigned int sequence; };
struct xcb_screen_t { xcb_window_t root; /* ... */ };
struct xcb_screen_iterator_t { xcb_screen_t* data; int rem; int index; };
struct xcb_setup_t;
struct xcb_intern_atom_reply_t { uint8_t response_type, pad0; uint16_t sequence; uint32_t length; xcb_atom_t atom; };
struct xcb_get_property_reply_t {
    uint8_t response_type, format; uint16_t sequence; uint32_t length;
    xcb_atom_t type; uint32_t bytes_after, value_len; uint8_t pad0[12];
};
struct xcb_generic_event_t { uint8_t response_type, pad0; uint16_t sequence; uint32_t pad[7]; uint32_t full_sequence; };
struct xcb_property_notify_event_t { uint8_t response_type, pad0; uint16_t sequence; xcb_window_t window; xcb_atom_t atom; };
struct xcb_generic_error_t;
const uint8_t  XCB_PROPERTY_NOTIFY = 28;
const uint32_t XCB_CW_EVENT_MASK = 2048, XCB_EVENT_MASK_PROPERTY_CHANGE = 4194304;
const xcb_atom_t XCB_ATOM_STRING = 31, XCB_ATOM_WINDOW = 33, XCB_ATOM_WM_NAME = 39, XCB_ATOM_WM_CLASS = 67, XCB_ANY = 0;
} // namespace

struct X11Focus::Impl {
    void* lib = nullptr;
    xcb_connection_t* c = nullptr;
    xcb_window_t root = 0;
    xcb_window_t watched = 0;          // the active window, whose title changes we listen to
    xcb_atom_t active = 0, netName = 0, utf8 = 0;
    int stopfd = -1;
    xcb_connection_t* (*connect)(const char*, int*);
    void (*disconnect)(xcb_connection_t*);
    int (*has_error)(xcb_connection_t*);
    int (*get_fd)(xcb_connection_t*);
    int (*flush)(xcb_connection_t*);
    const xcb_setup_t* (*get_setup)(xcb_connection_t*);
    xcb_screen_iterator_t (*roots)(const xcb_setup_t*);
    xcb_cookie (*intern)(xcb_connection_t*, uint8_t, uint16_t, const char*);
    xcb_intern_atom_reply_t* (*intern_reply)(xcb_connection_t*, xcb_cookie, xcb_generic_error_t**);
    xcb_cookie (*change_attrs)(xcb_connection_t*, xcb_window_t, uint32_t, const void*);
    xcb_cookie (*get_prop)(xcb_connection_t*, uint8_t, xcb_window_t, xcb_atom_t, xcb_atom_t, uint32_t, uint32_t);
    xcb_get_property_reply_t* (*get_prop_reply)(xcb_connection_t*, xcb_cookie, xcb_generic_error_t**);
    void* (*prop_value)(const xcb_get_property_reply_t*);
    int (*prop_len)(const xcb_get_property_reply_t*);
    xcb_generic_event_t* (*poll_event)(xcb_connection_t*);

    xcb_atom_t atom(const char* name) {
        xcb_generic_error_t* e = nullptr;
        xcb_intern_atom_reply_t* r = intern_reply(c, intern(c, 0, (uint16_t)std::strlen(name), name), &e);
        xcb_atom_t a = r ? r->atom : 0;
        std::free(r); std::free(e);
        return a;
    }
    std::string prop(xcb_window_t w, xcb_atom_t p, xcb_atom_t type) {
        xcb_generic_error_t* e = nullptr;
        xcb_get_property_reply_t* r = get_prop_reply(c, get_prop(c, 0, w, p, type, 0, 1024), &e);
        std::string v;
        if (r) { int n = prop_len(r); if (n > 0) v.assign(static_cast<const char*>(prop_value(r)), (size_t)n); }
        std::free(r); std::free(e);
        return v;
    }
    void report(const std::function<void(const std::string&, const std::string&)>& cb) {
        std::string a = prop(root, active, XCB_ATOM_WINDOW);
        xcb_window_t w = 0;
        if (a.size() >= 4) std::memcpy(&w, a.data(), 4);
        if (w != watched) {
            // Our own event mask on that window (other clients keep theirs). The old one may
            // be gone already: its BadWindow error arrives as an event and is dropped.
            uint32_t none = 0, mask = XCB_EVENT_MASK_PROPERTY_CHANGE;
            if (watched && watched != root) change_attrs(c, watched, XCB_CW_EVENT_MASK, &none);
            if (w && w != root) change_attrs(c, w, XCB_CW_EVENT_MASK, &mask);
            watched = w;                 // before reading its title, so a change after it is seen
        }
        std::string cls, title;
        if (w) {
            std::string wc = prop(w, XCB_ATOM_WM_CLASS, XCB_ATOM_STRING);   // "instance\0Class\0"
            size_t z = wc.find('\0');
            if (z != std::string::npos) { cls = wc.substr(z + 1); size_t z2 = cls.find('\0'); if (z2 != std::string::npos) cls.resize(z2); }
            else cls = wc;
            title = prop(w, netName, utf8);
            if (title.empty()) title = prop(w, XCB_ATOM_WM_NAME, XCB_ANY);
        }
        cb(cls, title);
    }
};

std::unique_ptr<X11Focus> X11Focus::create() {
    void* lib = dlopen("libxcb.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return nullptr;
    auto* d = new Impl();
    d->lib = lib;
    bool ok = true;
    auto sym = [&](auto& fn, const char* name) { void* p = dlsym(lib, name); if (!p) ok = false; fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(p); };
    sym(d->connect, "xcb_connect");               sym(d->disconnect, "xcb_disconnect");
    sym(d->has_error, "xcb_connection_has_error"); sym(d->get_fd, "xcb_get_file_descriptor");
    sym(d->flush, "xcb_flush");                   sym(d->get_setup, "xcb_get_setup");
    sym(d->roots, "xcb_setup_roots_iterator");    sym(d->intern, "xcb_intern_atom");
    sym(d->intern_reply, "xcb_intern_atom_reply"); sym(d->change_attrs, "xcb_change_window_attributes");
    sym(d->get_prop, "xcb_get_property");         sym(d->get_prop_reply, "xcb_get_property_reply");
    sym(d->prop_value, "xcb_get_property_value"); sym(d->prop_len, "xcb_get_property_value_length");
    sym(d->poll_event, "xcb_poll_for_event");
    if (ok) {
        int screen = 0;
        d->c = d->connect(nullptr, &screen);
        if (!d->c || d->has_error(d->c)) ok = false;
    }
    if (ok) {
        xcb_screen_iterator_t it = d->roots(d->get_setup(d->c));
        if (!it.data) ok = false; else d->root = it.data->root;
    }
    if (ok) {
        d->active = d->atom("_NET_ACTIVE_WINDOW");
        d->netName = d->atom("_NET_WM_NAME");
        d->utf8 = d->atom("UTF8_STRING");
        ok = d->active != 0;
    }
    if (ok) {
        uint32_t mask = XCB_EVENT_MASK_PROPERTY_CHANGE;
        d->change_attrs(d->c, d->root, XCB_CW_EVENT_MASK, &mask);
        d->flush(d->c);
        d->stopfd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    }
    if (!ok) {
        if (d->c && d->disconnect) d->disconnect(d->c);
        dlclose(lib); delete d;
        return nullptr;
    }
    std::unique_ptr<X11Focus> f(new X11Focus());
    f->d_ = d;
    return f;
}

X11Focus::~X11Focus() {
    if (!d_) return;
    if (d_->c) d_->disconnect(d_->c);
    if (d_->stopfd >= 0) ::close(d_->stopfd);
    dlclose(d_->lib);
    delete d_;
}

void X11Focus::stop() { if (d_ && d_->stopfd >= 0) { uint64_t one = 1; ssize_t r = ::write(d_->stopfd, &one, 8); (void)r; } }

void X11Focus::run(const std::function<void(const std::string&, const std::string&)>& cb) {
    Impl& d = *d_;
    d.report(cb);
    pollfd pf[2] = { { d.get_fd(d.c), POLLIN, 0 }, { d.stopfd, POLLIN, 0 } };
    for (;;) {
        bool changed = false;
        while (xcb_generic_event_t* ev = d.poll_event(d.c)) {
            if ((ev->response_type & 0x7f) == XCB_PROPERTY_NOTIFY) {
                const auto* pe = reinterpret_cast<xcb_property_notify_event_t*>(ev);
                if (pe->window == d.root && pe->atom == d.active) changed = true;   // focus moved
                else if (pe->window == d.watched && (pe->atom == d.netName || pe->atom == XCB_ATOM_WM_NAME)) changed = true;   // its title
            }
            std::free(ev);
        }
        // report() waits for replies, and xcb queues any event that comes meanwhile where
        // poll() can't see it: drain again before sleeping, or that focus change waits.
        if (changed) { d.report(cb); continue; }
        if (d.has_error(d.c)) return;                   // the X server went away
        if (poll(pf, 2, -1) < 0) continue;
        if (pf[1].revents) return;
    }
}

}} // namespace smooly::lnx
