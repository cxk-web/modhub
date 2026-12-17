#pragma once
#include "hub_types.h"
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <climits>

namespace modhub {

struct HubConfig {
    int  uiLang = 0;       // 0=简体中文, 1=繁體中文, 2=English
    bool autoWatch = false;
    int  winX = -99999;
    int  winY = -99999;
};

inline const wchar_t* T(int lang, const wchar_t* sc, const wchar_t* tc, const wchar_t* en) {
    if (lang == 1) return tc;
    if (lang == 2) return en;
    return sc;
}

inline std::wstring GetHubConfigDir() {
    wchar_t base[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    if (!n || n >= MAX_PATH - 40) GetTempPathW(MAX_PATH, base);
    std::wstring dir = std::wstring(base) + L"\\ModHub";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

inline std::wstring GetHubConfigPath() {
    return GetHubConfigDir() + L"\\hub.ini";
}

inline bool ReadHubConfig(const std::wstring& path, HubConfig& cfg, bool forBackup = false) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    HubConfig next = cfg;
    unsigned fields = 0;
    bool valid = true, firstLine = true, marked = false, complete = false;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        if (s.find('\n') == std::string::npos && !feof(f)) { valid = false; break; }
        if (firstLine && s.size() >= 3 &&
            (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF)
            s.erase(0, 3);
        firstLine = false;
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (s == ";format=1") { marked = true; continue; }
        if (s == ";complete") { complete = true; continue; }
        if (s.empty() || s == "[ModHub]" || s[0] == ';' || s[0] == '#') continue;
        auto eq = s.find('=');
        if (eq == std::string::npos || !eq) { valid = false; break; }
        auto k = s.substr(0, eq);
        if (k != "uiLang" && k != "autoWatch" && k != "winX" && k != "winY") continue;
        const char* v = s.c_str() + eq + 1;
        char* end = nullptr;
        errno = 0;
        long x = strtol(v, &end, 10);
        if (errno || end == v || *end || x < INT_MIN || x > INT_MAX) { valid = false; break; }
        if (k == "uiLang") {
            if (x < 0 || x > 2) { valid = false; break; }
            next.uiLang = (int)x; fields |= 1;
        } else if (k == "autoWatch") {
            if (x != 0 && x != 1) { valid = false; break; }
            next.autoWatch = x != 0; fields |= 2;
        } else if (k == "winX") { next.winX = (int)x; fields |= 4; }
        else { next.winY = (int)x; fields |= 8; }
    }
    if (ferror(f)) valid = false;
    if (fclose(f) || !valid || !fields || (marked && !complete)) return false;
    if ((fields & 12) != 0 && (fields & 12) != 12) return false;
    if (forBackup && (fields & 3) != 3) return false;
    cfg = next;
    return true;
}

inline void LoadHubConfig(HubConfig& cfg) {
    auto path = GetHubConfigPath();
    if (!ReadHubConfig(path, cfg)) ReadHubConfig(path + L".bak", cfg, true);
}

inline bool SaveHubConfig(const HubConfig& cfg) {
    const auto path = GetHubConfigPath();
    wchar_t tmp[MAX_PATH]{};
    if (!GetTempFileNameW(GetHubConfigDir().c_str(), L"hub", 0, tmp)) return false;
    FILE* f = _wfopen(tmp, L"wb");
    bool ok = f != nullptr;
    if (f) {
        ok = fprintf(f, ";format=1\n[ModHub]\nuiLang=%d\nautoWatch=%d\n", cfg.uiLang, cfg.autoWatch ? 1 : 0) >= 0;
        if (cfg.winX > -50000 && cfg.winY > -50000)
            ok = ok && fprintf(f, "winX=%d\nwinY=%d\n", cfg.winX, cfg.winY) >= 0;
        ok = ok && fprintf(f, ";complete\n") >= 0;
        if (fclose(f)) ok = false;
    }
    HubConfig check;
    ok = ok && ReadHubConfig(tmp, check, true);
    const auto staged = std::wstring(tmp) + L".bak";
    const bool rotate = ok && ReadHubConfig(path, check, true);
    if (rotate) ok = CopyFileW(path.c_str(), staged.c_str(), TRUE) != FALSE;
    if (!ok || !MoveFileExW(tmp, path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp);
        if (rotate && ok) DeleteFileW(staged.c_str());
        return false;
    }
    if (rotate && !MoveFileExW(staged.c_str(), (path + L".bak").c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(staged.c_str());
        return false;
    }
    return true;
}

} // namespace modhub
