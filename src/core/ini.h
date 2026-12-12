// ini.h: a small, portable INI file — what config.ini has always been, without the Win32
// GetPrivateProfile* calls (which reopen and reparse the whole file for every key).
//
// The file is read once into memory, edited there and written back in one go, atomically
// (temp file + rename), so a crash mid-save can never leave a half-written config.
// Section and key names compare case-insensitively, like the Win32 API did.
// Reads UTF-8 (with or without BOM) and UTF-16LE (what WritePrivateProfileStringW wrote
// when the file started with a BOM); always writes UTF-8.
#pragma once
#include <string>
#include <vector>

class Ini {
public:
    bool load(const std::wstring& path);          // false: missing or unreadable (the Ini is then empty)
    bool save(const std::wstring& path) const;    // atomic replace

    int          getInt(const wchar_t* sec, const wchar_t* key, int def) const;
    std::wstring getStr(const wchar_t* sec, const wchar_t* key, const wchar_t* def = L"") const;
    bool         has(const wchar_t* sec, const wchar_t* key) const;
    bool         hasSection(const wchar_t* sec) const;

    void setInt(const wchar_t* sec, const wchar_t* key, int v);
    void setStr(const wchar_t* sec, const wchar_t* key, const std::wstring& v);
    void removeSection(const wchar_t* sec);        // WritePrivateProfileString(sec, nullptr, ...)
    std::vector<std::wstring> sections() const;

private:
    struct Entry { std::wstring key, val; };
    struct Section { std::wstring name; std::vector<Entry> e; };
    std::vector<Section> s_;
    const Section* find(const wchar_t* sec) const;
    Section& findOrAdd(const wchar_t* sec);
};

// Encoding helpers shared by the core and both engines.
std::string  toUtf8(const std::wstring& w);
std::wstring fromUtf8(const std::string& s);
int          icmp(const std::wstring& a, const std::wstring& b);   // case-insensitive compare (0 = equal)
bool         iequals(const std::wstring& a, const std::wstring& b);
