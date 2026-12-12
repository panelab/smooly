#include "hypr.h"
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

namespace smooly { namespace lnx { namespace hypr {

static std::string dir() {
    const char* rt = std::getenv("XDG_RUNTIME_DIR");
    const char* sig = std::getenv("HYPRLAND_INSTANCE_SIGNATURE");
    if (!rt || !sig || !*rt || !*sig) return {};
    return std::string(rt) + "/hypr/" + sig;
}

static int connectTo(const std::string& path, int timeoutMs) {
    sockaddr_un a;
    std::memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    if (path.empty() || path.size() >= sizeof a.sun_path) return -1;
    std::memcpy(a.sun_path, path.c_str(), path.size());
    int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    if (timeoutMs > 0) {
        timeval tv{ timeoutMs / 1000, (timeoutMs % 1000) * 1000 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    }
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) < 0) { ::close(fd); return -1; }
    return fd;
}

bool available() {
    std::string d = dir();
    struct stat st;
    return !d.empty() && ::stat((d + "/.socket.sock").c_str(), &st) == 0;
}

bool request(const std::string& cmd, std::string* reply) {
    int fd = connectTo(dir() + "/.socket.sock", 1000);
    if (fd < 0) return false;
    bool ok = ::send(fd, cmd.data(), cmd.size(), MSG_NOSIGNAL) == (ssize_t)cmd.size();
    if (ok && reply) {
        reply->clear();
        char buf[4096];
        for (;;) {
            ssize_t n = ::recv(fd, buf, sizeof buf, 0);
            if (n > 0) { reply->append(buf, (size_t)n); continue; }
            if (n < 0 && errno == EINTR) continue;
            break;
        }
    } else if (ok) {
        char buf[64];
        while (::recv(fd, buf, sizeof buf, 0) > 0) {}   // wait for Hyprland to finish with it
    }
    ::close(fd);
    return ok;
}

bool dispatch(const std::string& args) { return request("dispatch " + args); }
bool keyword(const std::string& key, const std::string& value) { return request("keyword " + key + " " + value); }
int  connectEvents() { return connectTo(dir() + "/.socket2.sock", 0); }

std::vector<std::string> jsonStrings(const std::string& j, const char* key) {
    std::vector<std::string> out;
    std::string pat = std::string("\"") + key + "\"";
    size_t p = 0;
    while ((p = j.find(pat, p)) != std::string::npos) {
        p += pat.size();
        while (p < j.size() && (j[p] == ' ' || j[p] == ':' || j[p] == '\t')) p++;
        if (p >= j.size() || j[p] != '"') continue;
        std::string v;
        for (p++; p < j.size() && j[p] != '"'; p++) {
            if (j[p] == '\\' && p + 1 < j.size()) { p++; v += j[p] == 'n' ? '\n' : j[p]; }
            else v += j[p];
        }
        out.push_back(v);
    }
    return out;
}

bool parseActiveWindow(const std::string& line, std::string* cls, std::string* title) {
    static const char kTag[] = "activewindow>>";
    if (line.compare(0, sizeof kTag - 1, kTag) != 0) return false;
    std::string payload = line.substr(sizeof kTag - 1);
    size_t comma = payload.find(',');                   // the title may contain commas, the class can't
    *cls = comma == std::string::npos ? payload : payload.substr(0, comma);
    *title = comma == std::string::npos ? std::string() : payload.substr(comma + 1);
    return true;
}

}}} // namespace smooly::lnx::hypr
