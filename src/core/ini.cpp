#include "ini.h"
#include <cstdio>
#include <cwctype>
#include <cstdlib>
#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#else
#  include <fcntl.h>
#  include <unistd.h>
#endif

// ---- encoding ---------------------------------------------------------------------
std::string toUtf8(const std::wstring& w) {
    std::string o; o.reserve(w.size());
    for (size_t i = 0; i < w.size(); i++) {
        unsigned long c = (unsigned long)w[i];
#if WCHAR_MAX <= 0xFFFF
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < w.size()) {          // UTF-16 surrogate pair
            unsigned long lo = (unsigned long)w[i + 1];
            if (lo >= 0xDC00 && lo <= 0xDFFF) { c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00); i++; }
        }
#endif
        if (c < 0x80) o += (char)c;
        else if (c < 0x800) { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { o += (char)(0xE0 | (c >> 12)); o += (char)(0x80 | ((c >> 6) & 0x3F)); o += (char)(0x80 | (c & 0x3F)); }
        else { o += (char)(0xF0 | (c >> 18)); o += (char)(0x80 | ((c >> 12) & 0x3F)); o += (char)(0x80 | ((c >> 6) & 0x3F)); o += (char)(0x80 | (c & 0x3F)); }
    }
    return o;
}

std::wstring fromUtf8(const std::string& s) {
    std::wstring o; o.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        unsigned char b = (unsigned char)s[i];
        unsigned long c; int n;
        if (b < 0x80) { c = b; n = 1; }
        else if ((b >> 5) == 6) { c = b & 0x1F; n = 2; }
        else if ((b >> 4) == 14) { c = b & 0x0F; n = 3; }
        else if ((b >> 3) == 30) { c = b & 0x07; n = 4; }
        else { o += (wchar_t)b; i++; continue; }                  // not UTF-8: take the byte as Latin-1
        if (i + n > s.size()) { o += (wchar_t)b; i++; continue; }
        bool ok = true;
        for (int k = 1; k < n; k++) { unsigned char t = (unsigned char)s[i + k]; if ((t >> 6) != 2) { ok = false; break; } c = (c << 6) | (t & 0x3F); }
        if (!ok) { o += (wchar_t)b; i++; continue; }
#if WCHAR_MAX <= 0xFFFF
        if (c >= 0x10000) { c -= 0x10000; o += (wchar_t)(0xD800 + (c >> 10)); o += (wchar_t)(0xDC00 + (c & 0x3FF)); }
        else
#endif
        o += (wchar_t)c;
        i += n;
    }
    return o;
}

int icmp(const std::wstring& a, const std::wstring& b) {
    size_t n = a.size() < b.size() ? a.size() : b.size();
    for (size_t i = 0; i < n; i++) {
        wint_t x = towlower((wint_t)a[i]), y = towlower((wint_t)b[i]);
        if (x != y) return x < y ? -1 : 1;
    }
    return a.size() == b.size() ? 0 : (a.size() < b.size() ? -1 : 1);
}
bool iequals(const std::wstring& a, const std::wstring& b) { return a.size() == b.size() && icmp(a, b) == 0; }

static std::wstring trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace((wint_t)s[a])) a++;
    while (b > a && iswspace((wint_t)s[b - 1])) b--;
    return s.substr(a, b - a);
}

// ---- file I/O -----------------------------------------------------------------------
static FILE* openFile(const std::wstring& path, const char* mode) {
#ifdef _WIN32
    std::wstring m(mode, mode + std::char_traits<char>::length(mode));
    return _wfopen(path.c_str(), m.c_str());
#else
    return std::fopen(toUtf8(path).c_str(), mode);
#endif
}

bool Ini::load(const std::wstring& path) {
    s_.clear();
    FILE* f = openFile(path, "rb");
    if (!f) return false;
    std::string raw; char buf[8192]; size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) raw.append(buf, n);
    std::fclose(f);

    std::wstring text;
    if (raw.size() >= 2 && (unsigned char)raw[0] == 0xFF && (unsigned char)raw[1] == 0xFE) {   // UTF-16LE
        std::wstring u16;
        for (size_t i = 2; i + 1 < raw.size(); i += 2) u16 += (wchar_t)((unsigned char)raw[i] | ((unsigned char)raw[i + 1] << 8));
#if WCHAR_MAX > 0xFFFF
        for (size_t i = 0; i < u16.size(); i++) {                    // join surrogates on 32-bit wchar_t
            unsigned c = (unsigned)u16[i];
            if (c >= 0xD800 && c <= 0xDBFF && i + 1 < u16.size()) {
                unsigned lo = (unsigned)u16[i + 1];
                if (lo >= 0xDC00 && lo <= 0xDFFF) { text += (wchar_t)(0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00)); i++; continue; }
            }
            text += (wchar_t)c;
        }
#else
        text = u16;
#endif
    } else {
        size_t off = (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) ? 3 : 0;
        text = fromUtf8(raw.substr(off));
    }

    Section* cur = nullptr;
    size_t i = 0;
    while (i <= text.size()) {
        size_t e = text.find_first_of(L"\r\n", i);
        if (e == std::wstring::npos) e = text.size();
        std::wstring line = trim(text.substr(i, e - i));
        i = e + 1;
        if (line.empty() || line[0] == L';' || line[0] == L'#') { if (e == text.size()) break; continue; }
        if (line[0] == L'[') {
            size_t c = line.find(L']');
            std::wstring name = trim(line.substr(1, c == std::wstring::npos ? std::wstring::npos : c - 1));
            cur = &findOrAdd(name.c_str());
        } else if (cur) {
            size_t eq = line.find(L'=');
            if (eq == std::wstring::npos) continue;
            std::wstring k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
            if (v.size() >= 2 && ((v.front() == L'"' && v.back() == L'"') || (v.front() == L'\'' && v.back() == L'\''))) v = v.substr(1, v.size() - 2);
            bool dup = false;
            for (auto& en : cur->e) if (iequals(en.key, k)) { dup = true; break; }   // first one wins, like Win32
            if (!dup) cur->e.push_back({ k, v });
        }
        if (e == text.size()) break;
    }
    return true;
}

bool Ini::save(const std::wstring& path) const {
    std::string out;
    for (size_t i = 0; i < s_.size(); i++) {
        if (i) out += "\n";
        out += "[" + toUtf8(s_[i].name) + "]\n";
        for (auto& en : s_[i].e) {
            // The loader trims a value and drops one pair of quotes around it, so a value that
            // starts or ends with a space or a quote is written quoted to come back the same
            // (a Run command like "C:\Program Files\x.exe" --a "b").
            const std::wstring& v = en.val;
            auto edge = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'"' || c == L'\''; };
            const bool wrap = !v.empty() && (edge(v.front()) || edge(v.back()));
            out += toUtf8(en.key) + "=" + (wrap ? "\"" + toUtf8(v) + "\"" : toUtf8(v)) + "\n";
        }
    }
    std::wstring tmp = path + L".tmp";
    FILE* f = openFile(tmp, "wb");
    if (!f) return false;
    bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
    ok = (std::fflush(f) == 0) && ok;
#ifndef _WIN32
    if (ok) fsync(fileno(f));
#endif
    std::fclose(f);
    if (!ok) return false;
#ifdef _WIN32
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    if (std::rename(toUtf8(tmp).c_str(), toUtf8(path).c_str()) != 0) return false;
    // The rename lives in the directory: synced too, or a power cut can undo it.
    const std::string p8 = toUtf8(path);
    const size_t slash = p8.find_last_of('/');
    const std::string dir = slash == std::string::npos ? std::string(".") : slash == 0 ? std::string("/") : p8.substr(0, slash);
    if (int dfd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); dfd >= 0) { ::fsync(dfd); ::close(dfd); }
    return true;
#endif
}

// ---- access -------------------------------------------------------------------------
const Ini::Section* Ini::find(const wchar_t* sec) const {
    for (auto& s : s_) if (iequals(s.name, sec)) return &s;
    return nullptr;
}
Ini::Section& Ini::findOrAdd(const wchar_t* sec) {
    for (auto& s : s_) if (iequals(s.name, sec)) return s;
    s_.push_back({ sec, {} });
    return s_.back();
}
bool Ini::hasSection(const wchar_t* sec) const { return find(sec) != nullptr; }
bool Ini::has(const wchar_t* sec, const wchar_t* key) const {
    const Section* s = find(sec);
    if (!s) return false;
    for (auto& en : s->e) if (iequals(en.key, key)) return true;
    return false;
}
std::wstring Ini::getStr(const wchar_t* sec, const wchar_t* key, const wchar_t* def) const {
    if (const Section* s = find(sec))
        for (auto& en : s->e) if (iequals(en.key, key)) return en.val;
    return def;
}
int Ini::getInt(const wchar_t* sec, const wchar_t* key, int def) const {
    if (!has(sec, key)) return def;
    std::wstring v = getStr(sec, key);
    // GetPrivateProfileInt semantics: a leading integer, anything after it ignored.
    size_t i = 0; bool neg = false;
    if (i < v.size() && (v[i] == L'-' || v[i] == L'+')) { neg = v[i] == L'-'; i++; }
    if (i >= v.size() || v[i] < L'0' || v[i] > L'9') return 0;                                  // present but not a number
    long long n = 0;
    while (i < v.size() && v[i] >= L'0' && v[i] <= L'9' && n < 100000000000LL) n = n * 10 + (v[i++] - L'0');
    return (int)(neg ? -n : n);
}
void Ini::setStr(const wchar_t* sec, const wchar_t* key, const std::wstring& v) {
    Section& s = findOrAdd(sec);
    for (auto& en : s.e) if (iequals(en.key, key)) { en.val = v; return; }
    s.e.push_back({ key, v });
}
void Ini::setInt(const wchar_t* sec, const wchar_t* key, int v) { setStr(sec, key, std::to_wstring(v)); }
void Ini::removeSection(const wchar_t* sec) {
    for (size_t i = 0; i < s_.size(); i++) if (iequals(s_[i].name, sec)) { s_.erase(s_.begin() + i); return; }
}
std::vector<std::wstring> Ini::sections() const {
    std::vector<std::wstring> v;
    for (auto& s : s_) v.push_back(s.name);
    return v;
}
