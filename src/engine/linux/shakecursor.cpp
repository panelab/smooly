#include "shakecursor.h"

#include "pixscale.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace smooly { namespace lnx { namespace shakecursor {
namespace {

const uint32_t kImage = 0xfffd0002;

uint32_t rd32(const std::string& b, size_t at) {
    if (at + 4 > b.size()) return 0;
    const auto* p = reinterpret_cast<const unsigned char*>(b.data() + at);
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}
void wr16(std::string& b, uint16_t v) { char c[2] = { (char)v, (char)(v >> 8) }; b.append(c, 2); }
void wr32(std::string& b, uint32_t v) { char c[4] = { (char)v, (char)(v >> 8), (char)(v >> 16), (char)(v >> 24) }; b.append(c, 4); }
void wr32be(std::string& b, uint32_t v) { char c[4] = { (char)(v >> 24), (char)(v >> 16), (char)(v >> 8), (char)v }; b.append(c, 4); }

uint32_t crc32(const uint8_t* data, size_t len, uint32_t seed = 0) {
    uint32_t c = ~seed;
    for (size_t i = 0; i < len; i++) {
        c ^= data[i];
        for (int b = 0; b < 8; b++) c = (c >> 1) ^ (0xedb88320u & (uint32_t)(-(int32_t)(c & 1u)));
    }
    return ~c;
}
uint32_t adler32(const uint8_t* data, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; i++) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

std::string trim(std::string s) {
    size_t a = s.find_first_not_of(" \t\r\n\"'");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n\"'");
    return s.substr(a, b - a + 1);
}

bool readFile(const std::string& path, std::string* out, size_t cap) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss; ss << f.rdbuf();
    *out = ss.str();
    return out->size() <= cap;
}
bool isFile(const std::string& p) { struct stat st; return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode); }
bool isDir(const std::string& p)  { struct stat st; return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode); }

std::string home() { const char* h = std::getenv("HOME"); return h && *h ? h : "/"; }
std::string configHome() {
    const char* x = std::getenv("XDG_CONFIG_HOME");
    return (x && *x == '/') ? std::string(x) : home() + "/.config";
}
bool isShakeName(const std::string& t) { return t == "smooly-shake"; }

std::vector<std::string> searchDirs() {
    std::vector<std::string> d;
    auto split = [&](const std::string& s, const std::string& suffix) {
        size_t a = 0;
        while (a <= s.size()) {
            size_t c = s.find(':', a); if (c == std::string::npos) c = s.size();
            std::string p = s.substr(a, c - a);
            if (!p.empty()) {
                if (p[0] == '~') p = home() + p.substr(1);
                d.push_back(p + suffix);
            }
            a = c + 1;
        }
    };
    if (const char* x = std::getenv("XCURSOR_PATH"); x && *x) { split(x, ""); return d; }
    d.push_back(userIconsDir());
    d.push_back(home() + "/.icons");
    const char* dd = std::getenv("XDG_DATA_DIRS");
    split(dd && *dd ? dd : "/usr/local/share:/usr/share", "/icons");
    d.push_back("/usr/share/pixmaps");
    return d;
}

std::string inheritsOf(const std::string& themeDir) {
    std::string t;
    if (!readFile(themeDir + "/index.theme", &t, 1 << 16)) return "";
    std::istringstream in(t); std::string line;
    while (std::getline(in, line)) {
        if (line.compare(0, 8, "Inherits") != 0) continue;
        size_t eq = line.find('='); if (eq == std::string::npos) continue;
        std::string v = line.substr(eq + 1);
        size_t end = v.find_first_of(",;"); if (end != std::string::npos) v = v.substr(0, end);
        return trim(v);
    }
    return "";
}

bool hasHyprManifest(const std::string& themeDir) {
    return isFile(themeDir + "/manifest.hl") || isFile(themeDir + "/manifest.toml");
}

std::string manifestCursorsDir(const std::string& themeDir) {
    std::string t;
    const bool isToml = !readFile(themeDir + "/manifest.hl", &t, 1 << 16)
                        && readFile(themeDir + "/manifest.toml", &t, 1 << 16);
    if (t.empty()) return "";
    std::istringstream in(t); std::string line, curSec;
    std::string dir = "hyprcursors";
    while (std::getline(in, line)) {
        size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        std::string s = trim(line);
        if (s.empty()) continue;
        if (isToml && s.front() == '[' && s.back() == ']') { curSec = trim(s.substr(1, s.size() - 2)); continue; }
        if (isToml && !curSec.empty() && curSec != "General") continue;
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        if (trim(s.substr(0, eq)) == "cursors_directory") {
            std::string v = trim(s.substr(eq + 1));
            if (!v.empty() && v.find("..") == std::string::npos) dir = v;
        }
    }
    return dir;
}

bool readIniKey(const std::string& path, const std::string& section, const std::string& key, std::string* out) {
    std::string t;
    if (!readFile(path, &t, 1 << 16)) return false;
    std::istringstream in(t); std::string line, curSec;
    while (std::getline(in, line)) {
        std::string s = trim(line);
        if (s.empty() || s[0] == '#' || s[0] == ';') continue;
        if (s.front() == '[' && s.back() == ']') { curSec = trim(s.substr(1, s.size() - 2)); continue; }
        if (!section.empty() && curSec != section) continue;
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        if (trim(s.substr(0, eq)) == key) {
            std::string v = trim(s.substr(eq + 1));
            if (!v.empty()) { *out = v; return true; }
        }
    }
    return false;
}

std::string findIn(const std::string& theme, int depth) {
    if (theme.empty() || depth > 4 || theme.find('/') != std::string::npos) return "";
    static const char* const kNames[] = { "default", "left_ptr", "arrow", "top_left_arrow" };
    const auto dirs = searchDirs();
    for (auto& d : dirs)
        for (auto n : kNames) {
            std::string p = d + "/" + theme + "/cursors/" + n;
            if (isFile(p)) return p;
        }
    // If this theme is a hyprcursor theme with no XCursor cursors/, don't steal an
    // unrelated theme's XCursor arrow via Inherits=.
    for (auto& d : dirs)
        if (hasHyprManifest(d + "/" + theme)) return "";
    for (auto& d : dirs)
        if (isDir(d + "/" + theme)) {
            std::string inh = inheritsOf(d + "/" + theme);
            if (!inh.empty() && inh != theme) {
                std::string p = findIn(inh, depth + 1);
                if (!p.empty()) return p;
            }
        }
    return "";
}

bool writeAtomic(const std::string& path, const std::string& data) {
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    if (std::fclose(f) != 0 || !ok) { ::unlink(tmp.c_str()); return false; }
    return ::rename(tmp.c_str(), path.c_str()) == 0;
}

void mkdirs(const std::string& path) {
    for (size_t i = 1; i <= path.size(); i++)
        if (i == path.size() || path[i] == '/') ::mkdir(path.substr(0, i).c_str(), 0755);
}

bool isDirEmpty(const std::string& dir) {
    DIR* d = opendir(dir.c_str());
    if (!d) return false;
    bool empty = true;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.' && (e->d_name[1] == '\0' || (e->d_name[1] == '.' && e->d_name[2] == '\0'))) continue;
        empty = false;
        break;
    }
    closedir(d);
    return empty;
}

bool canWriteShakeDir(const std::string& dir) {
    if (!isDir(dir)) return true;
    std::string old;
    if (readFile(dir + "/.smooly-stamp", &old, 1 << 16) && old.compare(0, 13, "smooly-shake ") == 0) return true;
    return isDirEmpty(dir);
}

void clearDirFiles(const std::string& dir) {
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d)) {
            if (e->d_name[0] == '.' && (e->d_name[1] == '\0' || (e->d_name[1] == '.' && e->d_name[2] == '\0'))) continue;
            ::unlink((dir + "/" + e->d_name).c_str());
        }
        closedir(d);
    }
}

// ~/.icons/<name> -> the theme, for readers that only look there. Left alone when it is
// already right: unlinking and relinking it on every shake made a window where the theme
// was missing for anyone reading ~/.icons, and woke every inotify watch on the directory.
void linkLegacyIconDir(const std::string& iconsDir, const std::string& name) {
    if (iconsDir != userIconsDir()) return;
    const std::string legacy = home() + "/.icons";
    const std::string link = legacy + "/" + name, target = iconsDir + "/" + name;
    struct stat st{};
    if (::lstat(link.c_str(), &st) == 0) {
        if (!S_ISLNK(st.st_mode)) return;                  // the user's own directory: not ours
        char buf[4096];
        const ssize_t n = ::readlink(link.c_str(), buf, sizeof buf - 1);
        if (n >= 0 && std::string(buf, (size_t)n) == target) return;
        ::unlink(link.c_str());
    } else {
        mkdirs(legacy);
    }
    if (::symlink(target.c_str(), link.c_str()) != 0) {}
}

std::string buildStoredZip(const std::vector<std::pair<std::string, std::string>>& entries) {
    std::string out, cd;
    for (const auto& [name, data] : entries) {
        const uint32_t off = (uint32_t)out.size();
        const uint32_t crc = crc32(reinterpret_cast<const uint8_t*>(data.data()), data.size());
        const uint32_t sz = (uint32_t)data.size();
        const uint16_t nlen = (uint16_t)name.size();
        // Local file header
        wr32(out, 0x04034b50u); wr16(out, 20); wr16(out, 0); wr16(out, 0);
        wr16(out, 0); wr16(out, 0); wr32(out, crc); wr32(out, sz); wr32(out, sz);
        wr16(out, nlen); wr16(out, 0);
        out.append(name); out.append(data);
        // Central directory header
        wr32(cd, 0x02014b50u); wr16(cd, 20); wr16(cd, 20); wr16(cd, 0); wr16(cd, 0);
        wr16(cd, 0); wr16(cd, 0); wr32(cd, crc); wr32(cd, sz); wr32(cd, sz);
        wr16(cd, nlen); wr16(cd, 0); wr16(cd, 0); wr16(cd, 0); wr16(cd, 0); wr32(cd, 0); wr32(cd, off);
        cd.append(name);
    }
    const uint32_t cdOff = (uint32_t)out.size(), cdSz = (uint32_t)cd.size();
    out.append(cd);
    // End of central directory
    wr32(out, 0x06054b50u); wr16(out, 0); wr16(out, 0);
    wr16(out, (uint16_t)entries.size()); wr16(out, (uint16_t)entries.size());
    wr32(out, cdSz); wr32(out, cdOff); wr16(out, 0);
    return out;
}

}  // namespace

std::string userIconsDir() {
    const char* x = std::getenv("XDG_DATA_HOME");
    return (x && *x == '/' ? std::string(x) : home() + "/.local/share") + "/icons";
}

bool readLargest(const std::string& path, Image* out) {
    std::string b;
    if (!readFile(path, &b, 64u << 20) || b.size() < 16 || b.compare(0, 4, "Xcur") != 0) return false;
    const uint32_t hdr = rd32(b, 4), n = rd32(b, 12);
    if (n == 0 || n > 4096 || hdr + 12ull * n > b.size()) return false;
    uint32_t best = 0, pos = 0;
    for (uint32_t i = 0; i < n; i++) {
        const size_t e = hdr + 12ull * i;
        if (rd32(b, e) != kImage) continue;
        const uint32_t sub = rd32(b, e + 4);
        if (sub > best) { best = sub; pos = rd32(b, e + 8); }   // first frame of the largest size
    }
    if (!best) return false;
    const uint32_t w = rd32(b, pos + 16), h = rd32(b, pos + 20);
    if (rd32(b, pos + 4) != kImage || w == 0 || h == 0 || w > 1024 || h > 1024) return false;
    const size_t at = pos + rd32(b, pos), bytes = 4ull * w * h;
    if (at + bytes > b.size()) return false;
    out->w = (int)w; out->h = (int)h; out->nominal = (int)best;
    out->hotX = (int)std::min(rd32(b, pos + 24), w - 1); out->hotY = (int)std::min(rd32(b, pos + 28), h - 1);
    out->px.assign(b.begin() + at, b.begin() + at + bytes);   // little-endian ARGB = B G R A bytes
    return true;
}

std::string encode(const std::vector<Image>& frames) {
    std::string out;
    out.append("Xcur", 4); wr32(out, 16); wr32(out, 0x10000); wr32(out, (uint32_t)frames.size());
    uint32_t pos = 16 + 12 * (uint32_t)frames.size();
    for (auto& f : frames) { wr32(out, kImage); wr32(out, (uint32_t)f.nominal); wr32(out, pos); pos += 36 + 4 * f.w * f.h; }
    for (auto& f : frames) {
        wr32(out, 36); wr32(out, kImage); wr32(out, (uint32_t)f.nominal); wr32(out, 1);
        wr32(out, (uint32_t)f.w); wr32(out, (uint32_t)f.h); wr32(out, (uint32_t)f.hotX); wr32(out, (uint32_t)f.hotY); wr32(out, 0);
        out.append(reinterpret_cast<const char*>(f.px.data()), f.px.size());
    }
    return out;
}

std::string encodePng(const Image& im) {
    if (im.w <= 0 || im.h <= 0 || im.px.size() < (size_t)im.w * (size_t)im.h * 4) return "";
    const int sz = std::max(im.w, im.h);
    std::string raw;
    raw.reserve((size_t)sz * (1 + (size_t)sz * 4));
    for (int y = 0; y < sz; y++) {
        raw.push_back(0);   // filter type 0 (None)
        for (int x = 0; x < sz; x++) {
            if (x < im.w && y < im.h) {
                const uint8_t* p = &im.px[((size_t)y * (size_t)im.w + (size_t)x) * 4];
                const uint8_t b = p[0], g = p[1], r = p[2], a = p[3];
                if (a == 0) {
                    raw.append("\0\0\0\0", 4);
                } else if (a == 255) {
                    raw.push_back((char)r); raw.push_back((char)g); raw.push_back((char)b); raw.push_back((char)255);
                } else {
                    raw.push_back((char)std::min(255u, (r * 255u + a / 2u) / a));
                    raw.push_back((char)std::min(255u, (g * 255u + a / 2u) / a));
                    raw.push_back((char)std::min(255u, (b * 255u + a / 2u) / a));
                    raw.push_back((char)a);
                }
            } else {
                raw.append("\0\0\0\0", 4);
            }
        }
    }
    std::string z;
    z.push_back('\x78'); z.push_back('\x01');   // zlib header (DEFLATE, 32K, valid checksum)
    for (size_t off = 0; off < raw.size(); ) {
        const size_t n = std::min<size_t>(65535, raw.size() - off);
        z.push_back(off + n == raw.size() ? '\x01' : '\x00');
        wr16(z, (uint16_t)n);
        wr16(z, (uint16_t)~(uint16_t)n);
        z.append(raw.data() + off, n);
        off += n;
    }
    wr32be(z, adler32(reinterpret_cast<const uint8_t*>(raw.data()), raw.size()));

    std::string png("\x89PNG\r\n\x1a\n", 8);
    auto chunk = [&](const char type[4], const std::string& body) {
        wr32be(png, (uint32_t)body.size());
        const size_t start = png.size();
        png.append(type, 4);
        png.append(body);
        wr32be(png, crc32(reinterpret_cast<const uint8_t*>(png.data() + start), png.size() - start));
    };
    std::string ihdr;
    wr32be(ihdr, (uint32_t)sz); wr32be(ihdr, (uint32_t)sz);
    ihdr.push_back(8); ihdr.push_back(6); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
    chunk("IHDR", ihdr);
    chunk("IDAT", z);
    chunk("IEND", "");
    return png;
}

std::string encodeHlc(const Image& im) {
    const std::string png = encodePng(im);
    if (png.empty()) return "";
    const int sz = std::max(im.w, im.h);
    const double nom = im.nominal > 0 ? (double)im.nominal / sz : 1.0;
    char metaBuf[256];
    std::snprintf(metaBuf, sizeof metaBuf,
                  "resize_algorithm = bilinear\nhotspot_x = %.6f\nhotspot_y = %.6f\nnominal_size = %.6f\n",
                  (double)im.hotX / sz, (double)im.hotY / sz, nom);
    std::string meta = metaBuf;
    static const char* const kOverrides[] = {
        "default", "arrow", "top_left_arrow", "left_arrow",
        "text", "xterm", "ibeam", "pointer", "hand", "hand1", "hand2", "pointing_hand",
        "grab", "grabbing", "openhand", "closedhand", "crosshair", "move", "all-scroll",
        "ns-resize", "ew-resize", "nesw-resize", "nwse-resize", "not-allowed", "wait", "progress", "help",
    };
    for (const char* ov : kOverrides) meta += std::string("define_override = ") + ov + "\n";
    meta += "define_size = " + std::to_string(sz) + ", arrow.png\n";
    return buildStoredZip({ { "meta.hl", meta }, { "arrow.png", png } });
}

CursorInfo detectDesktopCursor() {
    CursorInfo ci;
    auto parseSz = [](const std::string& s, int* out) {
        if (s.empty()) return false;
        int v = std::atoi(s.c_str());
        if (v >= 8 && v <= 256) { *out = v; return true; }
        return false;
    };
    bool hasSize = false;
    for (const char* k : { "HYPRCURSOR_SIZE", "XCURSOR_SIZE" }) {
        if (const char* v = std::getenv(k); v && *v && parseSz(v, &ci.size)) { hasSize = true; break; }
    }
    for (const char* k : { "HYPRCURSOR_THEME", "XCURSOR_THEME" }) {
        if (const char* v = std::getenv(k); v && *v && !isShakeName(v)) {
            ci.theme = v; ci.explicitTheme = true;
            break;
        }
    }
    const std::string cfg = configHome();
    if (!ci.explicitTheme || !hasSize) {
        for (const std::string& p : { cfg + "/gtk-3.0/settings.ini", cfg + "/gtk-4.0/settings.ini" }) {
            std::string t, sz;
            if (!ci.explicitTheme && readIniKey(p, "Settings", "gtk-cursor-theme-name", &t) && !isShakeName(t)) {
                ci.theme = t; ci.explicitTheme = true;
            }
            if (!hasSize && readIniKey(p, "Settings", "gtk-cursor-theme-size", &sz) && parseSz(sz, &ci.size))
                hasSize = true;
        }
    }
    if (!ci.explicitTheme || !hasSize) {
        const std::string kde = cfg + "/kcminputrc";
        std::string t, sz;
        if (!ci.explicitTheme && readIniKey(kde, "Mouse", "cursorTheme", &t) && !isShakeName(t)) {
            ci.theme = t; ci.explicitTheme = true;
        }
        if (!hasSize && readIniKey(kde, "Mouse", "cursorSize", &sz) && parseSz(sz, &ci.size))
            hasSize = true;
    }
    if (!ci.explicitTheme) {
        for (const std::string& d : { userIconsDir() + "/default", home() + "/.icons/default" }) {
            std::string inh = inheritsOf(d);
            if (!inh.empty() && inh != "default" && !isShakeName(inh)) {
                ci.theme = inh; ci.explicitTheme = true;
                break;
            }
        }
    }
    return ci;
}

std::string findHyprArrow(const std::string& theme) {
    if (theme.empty() || theme.find('/') != std::string::npos) return "";
    static const char* const kNames[] = { "left_ptr.hlc", "default.hlc", "arrow.hlc", "top_left_arrow.hlc" };
    for (const auto& d : searchDirs()) {
        const std::string td = d + "/" + theme;
        if (!hasHyprManifest(td)) continue;
        const std::string cd = td + "/" + manifestCursorsDir(td);
        for (const char* n : kNames) {
            std::string p = cd + "/" + n;
            if (isFile(p)) return p;
        }
    }
    return "";
}

std::string findArrow(const std::string& theme) { return findIn(theme, 0); }

std::vector<int> sizesFor(int base, double factor, const std::vector<int>& scales) {
    std::vector<int> out;
    base = std::clamp(base, 8, 256);
    const int top = std::min(512, (int)std::lround(base * std::max(1.0, factor)));
    const int step = std::max(1, (int)std::lround(base / 12.0));
    for (int s : scales.empty() ? std::vector<int>{ 1 } : scales) {
        s = std::clamp(s, 1, 4);
        for (int px = base; ; px += step) {
            const int v = std::min(px, top) * s;
            if (v <= 1024) out.push_back(v);
            if (px >= top) break;
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

int ShakeSteps::step(int want, double now, bool settled) {
    if (mode == FullTheme) {
        const int q = std::max(2, base / 8);
        const int px = settled ? want : std::max(base, (int)std::lround((double)want / q) * q);
        if (px == last || now - lastMs < kFullThemeStepMs) return 0;
        last = px; lastMs = now;
        return px;
    }
    const int px = sizes.empty() ? want : snap(sizes, want);
    if (!redraw.want(px, 0, 0, now, settled)) return 0;
    redraw.drew(px, 0, 0, now);
    last = px; lastMs = now;
    return px;
}

double ShakeSteps::periodMs(double frameHz) const {
    const double frame = 1000.0 / std::max(1.0, frameHz);
    return std::max(frame, 1000.0 / smooly::CursorRedraw::kRedrawHz);
}

int snap(const std::vector<int>& sizes, int px) {
    int best = px, bd = 1 << 30;
    for (int s : sizes) if (std::abs(s - px) < bd) { bd = std::abs(s - px); best = s; }
    return best;
}

bool build(const std::string& iconsDir, const std::string& name, const std::string& arrowFile,
           const std::vector<int>& sizes) {
    struct stat st{};
    if (arrowFile.empty() || ::stat(arrowFile.c_str(), &st) != 0 || sizes.empty()) return false;
    const std::string dir = iconsDir + "/" + name, cur = dir + "/cursors", hcur = dir + "/hyprcursors";
    std::string stamp = "smooly-shake 2 xcur\n" + arrowFile + "\n" + std::to_string((long long)st.st_mtime) + " " +
                        std::to_string((long long)st.st_size) + "\n";
    for (int s : sizes) stamp += std::to_string(s) + " ";
    std::string old;
    if (readFile(dir + "/.smooly-stamp", &old, 1 << 16) && old == stamp
        && isFile(cur + "/default") && isFile(hcur + "/left_ptr.hlc") && isFile(dir + "/manifest.hl")) {
        linkLegacyIconDir(iconsDir, name);
        return true;
    }
    if (!canWriteShakeDir(dir)) return false;

    Image src;
    if (!readLargest(arrowFile, &src)) return false;
    std::vector<Image> frames;
    frames.reserve(sizes.size());
    for (int s : sizes) {
        const double k = (double)s / std::max(1, src.nominal);
        Image f;
        f.w = std::max(1, (int)std::lround(src.w * k)); f.h = std::max(1, (int)std::lround(src.h * k));
        f.hotX = std::clamp((int)std::lround(src.hotX * k), 0, f.w - 1);
        f.hotY = std::clamp((int)std::lround(src.hotY * k), 0, f.h - 1);
        f.nominal = s;
        f.px = (f.w == src.w && f.h == src.h) ? src.px : pix::resample(src.px.data(), src.w, src.h, f.w, f.h, true);
        if (f.px.empty()) return false;
        frames.push_back(std::move(f));
    }
    const std::string hlc = encodeHlc(src);
    if (hlc.empty()) return false;

    mkdirs(cur);
    mkdirs(hcur);
    clearDirFiles(hcur);
    if (!writeAtomic(cur + "/default", encode(frames))) return false;
    for (const char* alias : { "left_ptr", "arrow", "top_left_arrow", "left_arrow" }) {
        const std::string p = cur + "/" + alias;
        ::unlink(p.c_str());
        if (::symlink("default", p.c_str()) != 0) { /* the default name alone still works */ }
    }
    if (!writeAtomic(hcur + "/left_ptr.hlc", hlc)) return false;
    if (!writeAtomic(dir + "/manifest.hl",
                     "name = " + name + "\ndescription = smooly shake to locate\nversion = 0.1\ncursors_directory = hyprcursors\n"))
        return false;
    writeAtomic(dir + "/index.theme",
                "[Icon Theme]\nName=" + name + "\nComment=smooly: the arrow at every size shake to locate passes through\n");
    linkLegacyIconDir(iconsDir, name);
    return writeAtomic(dir + "/.smooly-stamp", stamp);
}

bool buildHypr(const std::string& iconsDir, const std::string& name, const std::string& hlcFile) {
    struct stat st{};
    if (hlcFile.empty() || ::stat(hlcFile.c_str(), &st) != 0) return false;
    const size_t sl = hlcFile.find_last_of('/');
    const std::string baseName = sl == std::string::npos ? hlcFile : hlcFile.substr(sl + 1);
    if (baseName.empty()) return false;
    const std::string dir = iconsDir + "/" + name, hcur = dir + "/hyprcursors", cur = dir + "/cursors";
    const std::string stamp = "smooly-shake 2 hypr\n" + hlcFile + "\n" + std::to_string((long long)st.st_mtime) + " " +
                              std::to_string((long long)st.st_size) + "\n";
    std::string old;
    if (readFile(dir + "/.smooly-stamp", &old, 1 << 16) && old == stamp
        && isFile(hcur + "/" + baseName) && isFile(dir + "/manifest.hl")) {
        linkLegacyIconDir(iconsDir, name);
        return true;
    }
    if (!canWriteShakeDir(dir)) return false;

    std::string data;
    if (!readFile(hlcFile, &data, 32u << 20) || data.empty()) return false;
    mkdirs(hcur);
    clearDirFiles(hcur);
    clearDirFiles(cur);
    ::rmdir(cur.c_str());
    ::unlink((dir + "/index.theme").c_str());
    if (!writeAtomic(hcur + "/" + baseName, data)) return false;
    if (!writeAtomic(dir + "/manifest.hl",
                     "name = " + name + "\ndescription = smooly shake to locate\nversion = 0.1\ncursors_directory = hyprcursors\n"))
        return false;
    linkLegacyIconDir(iconsDir, name);
    return writeAtomic(dir + "/.smooly-stamp", stamp);
}

}}} // namespace smooly::lnx::shakecursor
