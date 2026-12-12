#pragma once
#include "hub_types.h"
#include <cstdio>
#include <map>

namespace modhub {

struct HubConfig {
    int  uiLang = 0;       // 0=简体中文, 1=繁體中文, 2=English
    bool autoWatch = false;
    int  winX = -99999;
    int  winY = -99999;
    std::map<std::wstring, std::wstring> gamePaths;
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

inline void LoadHubConfig(HubConfig& cfg) {
    std::wstring path = GetHubConfigPath();
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (s.empty() || s[0] == '[' || s[0] == ';' || s[0] == '#') continue;
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string k = s.substr(0, eq);
        std::string v = s.substr(eq + 1);
        if (k == "uiLang") {
            int x = atoi(v.c_str());
            if (x >= 0 && x <= 2) cfg.uiLang = x;
        } else if (k == "autoWatch") {
            cfg.autoWatch = (atoi(v.c_str()) != 0);
        } else if (k == "winX") {
            cfg.winX = atoi(v.c_str());
        } else if (k == "winY") {
            cfg.winY = atoi(v.c_str());
        } else if (k.rfind("path_", 0) == 0 && k.size() > 5) {
            std::wstring id = Utf8ToWide(k.substr(5));
            std::wstring gp = Utf8ToWide(v);
            if (!id.empty() && !gp.empty()) cfg.gamePaths[id] = gp;
        }
    }
    fclose(f);
}

inline void SaveHubConfig(const HubConfig& cfg) {
    std::wstring path = GetHubConfigPath();
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return;
    fprintf(f, "[ModHub]\n");
    fprintf(f, "uiLang=%d\n", cfg.uiLang);
    fprintf(f, "autoWatch=%d\n", cfg.autoWatch ? 1 : 0);
    if (cfg.winX > -50000 && cfg.winY > -50000) {
        fprintf(f, "winX=%d\n", cfg.winX);
        fprintf(f, "winY=%d\n", cfg.winY);
    }
    for (const auto& kv : cfg.gamePaths) {
        if (kv.first.empty() || kv.second.empty()) continue;
        fprintf(f, "path_%s=%s\n", WideToUtf8(kv.first).c_str(), WideToUtf8(kv.second).c_str());
    }
    fclose(f);
}

} // namespace modhub
