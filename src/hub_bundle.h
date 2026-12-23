#pragma once
#include "hub_types.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace modhub {

namespace json_lite {

inline void SkipWs(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
}

inline bool ParseString(const std::string& s, size_t& i, std::string& out) {
    SkipWs(s, i);
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"') return true;
        if (c == '\\' && i < s.size()) {
            char e = s[i++];
            switch (e) {
                case '"':  out.push_back('"');  break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/');  break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u': {
                    if (i + 4 <= s.size()) {
                        unsigned int cp = 0;
                        for (int k = 0; k < 4; ++k) {
                            char h = s[i++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= (unsigned int)(h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= (unsigned int)(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= (unsigned int)(h - 'A' + 10);
                        }
                        if (cp < 0x80) {
                            out.push_back((char)cp);
                        } else if (cp < 0x800) {
                            out.push_back((char)(0xC0 | (cp >> 6)));
                            out.push_back((char)(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back((char)(0xE0 | (cp >> 12)));
                            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back((char)(0x80 | (cp & 0x3F)));
                        }
                    }
                    break;
                }
                default: out.push_back(e); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

inline void SkipValue(const std::string& s, size_t& i) {
    SkipWs(s, i);
    if (i >= s.size()) return;
    char c = s[i];
    if (c == '"') {
        std::string dummy;
        ParseString(s, i, dummy);
    } else if (c == '{') {
        ++i;
        int depth = 1;
        while (i < s.size() && depth > 0) {
            if (s[i] == '"') { std::string d; ParseString(s, i, d); continue; }
            if (s[i] == '{') ++depth;
            else if (s[i] == '}') --depth;
            ++i;
        }
    } else if (c == '[') {
        ++i;
        int depth = 1;
        while (i < s.size() && depth > 0) {
            if (s[i] == '"') { std::string d; ParseString(s, i, d); continue; }
            if (s[i] == '[') ++depth;
            else if (s[i] == ']') --depth;
            ++i;
        }
    } else {
        while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' &&
               s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n') ++i;
    }
}

inline bool ParseUint64(const std::string& s, size_t& i, uint64_t& out) {
    SkipWs(s, i);
    size_t start = i;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
    if (i == start) return false;
    out = _strtoui64(s.substr(start, i - start).c_str(), nullptr, 10);
    return true;
}

inline std::wstring ResolveRelPath(const std::wstring& baseDir, const std::wstring& rel) {
    if (rel.empty()) return {};
    if (rel.size() >= 2 && rel[1] == L':') return rel;
    std::wstring combined = baseDir + L"\\" + rel;
    for (auto& ch : combined) if (ch == L'/') ch = L'\\';
    wchar_t full[MAX_PATH]{};
    if (GetFullPathNameW(combined.c_str(), MAX_PATH, full, nullptr)) return full;
    return combined;
}

inline bool ParseGameObject(const std::string& s, size_t& i, const std::wstring& baseDir, GameEntry& g) {
    SkipWs(s, i);
    if (i >= s.size() || s[i] != '{') return false;
    ++i;
    while (i < s.size()) {
        SkipWs(s, i);
        if (i < s.size() && s[i] == '}') { ++i; return !g.id.empty(); }
        std::string key;
        if (!ParseString(s, i, key)) return false;
        SkipWs(s, i);
        if (i >= s.size() || s[i] != ':') return false;
        ++i;
        SkipWs(s, i);

        auto readWStr = [&](std::wstring& dst) {
            std::string val;
            if (ParseString(s, i, val)) dst = Utf8ToWide(val);
            else SkipValue(s, i);
        };

        if (key == "id") readWStr(g.id);
        else if (key == "name_sc") readWStr(g.nameSc);
        else if (key == "name_tc") readWStr(g.nameTc);
        else if (key == "name_en") readWStr(g.nameEn);
        else if (key == "modName") readWStr(g.modName);
        else if (key == "version") readWStr(g.version);
        else if (key == "engine") readWStr(g.engine);
        else if (key == "exeName") readWStr(g.exeName);
        else if (key == "windowClass") readWStr(g.windowClass);
        else if (key == "overlayClass") readWStr(g.overlayClass);
        else if (key == "aliveMutex") readWStr(g.aliveMutex);
        else if (key == "unloadEvent") readWStr(g.unloadEvent);
        else if (key == "configSubdir") readWStr(g.configSubdir);
        else if (key == "launchArgs") readWStr(g.launchArgs);
        else if (key == "repoUrl") readWStr(g.repoUrl);
        else if (key == "tags_sc") readWStr(g.tagsSc);
        else if (key == "tags_tc") readWStr(g.tagsTc);
        else if (key == "tags_en") readWStr(g.tagsEn);
        else if (key == "dllFile") readWStr(g.dllFile);
        else if (key == "sha256") readWStr(g.sha256);
        else if (key == "dllPath") {
            std::wstring rel;
            readWStr(rel);
            if (!baseDir.empty() && !rel.empty()) g.externalDllPath = ResolveRelPath(baseDir, rel);
        }
        else if (key == "payloadOffset") { if (!ParseUint64(s, i, g.payloadOffset)) SkipValue(s, i); }
        else if (key == "payloadSize") { if (!ParseUint64(s, i, g.payloadSize)) SkipValue(s, i); }
        else SkipValue(s, i);

        SkipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
    return false;
}

inline bool ParseManifestJson(const std::string& json, const std::wstring& baseDir,
                              std::vector<GameEntry>& outGames, BundleMeta& outMeta) {
    size_t i = 0;
    SkipWs(json, i);
    if (i >= json.size() || json[i] != '{') return false;
    ++i;
    outGames.clear();
    while (i < json.size()) {
        SkipWs(json, i);
        if (i < json.size() && json[i] == '}') { ++i; break; }
        std::string key;
        if (!ParseString(json, i, key)) return false;
        SkipWs(json, i);
        if (i >= json.size() || json[i] != ':') return false;
        ++i;
        SkipWs(json, i);

        if (key == "hubName") {
            std::string v; if (ParseString(json, i, v)) outMeta.hubName = Utf8ToWide(v); else SkipValue(json, i);
        } else if (key == "hubVersion") {
            std::string v; if (ParseString(json, i, v)) outMeta.hubVersion = Utf8ToWide(v); else SkipValue(json, i);
        } else if (key == "updateRepo") {
            std::string v; if (ParseString(json, i, v)) outMeta.updateRepo = Utf8ToWide(v); else SkipValue(json, i);
        } else if (key == "updateAsset") {
            std::string v; if (ParseString(json, i, v)) outMeta.updateAsset = Utf8ToWide(v); else SkipValue(json, i);
        } else if (key == "builtAt") {
            std::string v; if (ParseString(json, i, v)) outMeta.builtAt = Utf8ToWide(v); else SkipValue(json, i);
        } else if (key == "games" && i < json.size() && json[i] == '[') {
            ++i;
            while (i < json.size()) {
                SkipWs(json, i);
                if (i < json.size() && json[i] == ']') { ++i; break; }
                GameEntry g;
                if (ParseGameObject(json, i, baseDir, g)) outGames.push_back(std::move(g));
                else return false;
                SkipWs(json, i);
                if (i < json.size() && json[i] == ',') ++i;
            }
        } else {
            SkipValue(json, i);
        }
        SkipWs(json, i);
        if (i < json.size() && json[i] == ',') ++i;
    }
    return !outGames.empty();
}

} // namespace json_lite

inline std::wstring GetSelfExePath() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return n > 0 ? std::wstring(buf, n) : std::wstring{};
}

inline std::wstring GetDirOfPath(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : path.substr(0, pos);
}

inline bool LoadBundleManifest(std::vector<GameEntry>& outGames, BundleMeta& outMeta) {
    std::wstring self = GetSelfExePath();
    if (!self.empty()) {
        HANDLE f = CreateFileW(self.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER sz{};
            if (GetFileSizeEx(f, &sz) && sz.QuadPart >= (LONGLONG)sizeof(BundleFooter)) {
                LARGE_INTEGER footPos{};
                footPos.QuadPart = sz.QuadPart - (LONGLONG)sizeof(BundleFooter);
                BundleFooter footer{};
                DWORD got = 0;
                if (SetFilePointerEx(f, footPos, nullptr, FILE_BEGIN) &&
                    ReadFile(f, &footer, sizeof(footer), &got, nullptr) &&
                    got == sizeof(footer) &&
                    memcmp(footer.magic, kBundleMagic, 16) == 0 &&
                    footer.manifestSize > 0 &&
                    footer.manifestSize < 4 * 1024 * 1024 &&
                    footer.manifestOff + footer.manifestSize <= (uint64_t)footPos.QuadPart) {
                    std::string manifest(footer.manifestSize, '\0');
                    LARGE_INTEGER mpos{};
                    mpos.QuadPart = (LONGLONG)footer.manifestOff;
                    DWORD mgot = 0;
                    if (SetFilePointerEx(f, mpos, nullptr, FILE_BEGIN) &&
                        ReadFile(f, &manifest[0], footer.manifestSize, &mgot, nullptr) &&
                        mgot == footer.manifestSize) {
                        CloseHandle(f);
                        if (json_lite::ParseManifestJson(manifest, L"", outGames, outMeta)) {
                            outMeta.bundled = true;
                            outMeta.sourceNote = L"embedded";
                            return true;
                        }
                        f = INVALID_HANDLE_VALUE;
                    }
                }
            }
            if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        }
    }

    // Fallback for unbundled dev stub: look for games.json in exe dir, parent dir, or CWD
    std::wstring exeDir = GetDirOfPath(self);
    std::wstring parentDir = GetDirOfPath(exeDir);
    wchar_t cwdBuf[MAX_PATH]{};
    GetCurrentDirectoryW(MAX_PATH, cwdBuf);
    std::wstring candidates[] = {
        exeDir + L"\\games.json",
        parentDir + L"\\games.json",
        std::wstring(cwdBuf) + L"\\games.json"
    };
    for (const auto& path : candidates) {
        HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) continue;
        LARGE_INTEGER sz{};
        if (GetFileSizeEx(f, &sz) && sz.QuadPart > 0 && sz.QuadPart < 4 * 1024 * 1024) {
            std::string json((size_t)sz.QuadPart, '\0');
            DWORD got = 0;
            bool ok = ReadFile(f, &json[0], (DWORD)sz.QuadPart, &got, nullptr) && got == (DWORD)sz.QuadPart;
            CloseHandle(f);
            if (ok && json_lite::ParseManifestJson(json, GetDirOfPath(path), outGames, outMeta)) {
                outMeta.bundled = false;
                outMeta.sourceNote = path;
                return true;
            }
        } else {
            CloseHandle(f);
        }
    }
    return false;
}

inline void CleanupStaleTempDlls(const std::wstring& tempDir) {
    std::wstring pattern = tempDir + L"\\*.dll";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    FILETIME nowFt{};
    GetSystemTimeAsFileTime(&nowFt);
    ULARGE_INTEGER nowUi{};
    nowUi.LowPart = nowFt.dwLowDateTime;
    nowUi.HighPart = nowFt.dwHighDateTime;
    const ULONGLONG sixHours = 6ULL * 3600ULL * 10000000ULL;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        ULARGE_INTEGER ftUi{};
        ftUi.LowPart = fd.ftLastWriteTime.dwLowDateTime;
        ftUi.HighPart = fd.ftLastWriteTime.dwHighDateTime;
        if (nowUi.QuadPart > ftUi.QuadPart && (nowUi.QuadPart - ftUi.QuadPart) > sixHours) {
            std::wstring p = tempDir + L"\\" + fd.cFileName;
            DeleteFileW(p.c_str()); // Silently skipped if locked by a running game
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

inline bool ExtractGameDll(const GameEntry& g, const std::wstring& tempDir,
                           std::wstring& outDllPath, std::wstring& errMsg) {
    CleanupStaleTempDlls(tempDir);
    wchar_t outBuf[MAX_PATH]{};
    swprintf(outBuf, MAX_PATH, L"%ls\\%ls_%lu.dll", tempDir.c_str(),
             g.modName.empty() ? g.id.c_str() : g.modName.c_str(),
             (unsigned long)GetTickCount());
    outDllPath = outBuf;

    if (g.payloadSize > 0) {
        std::wstring self = GetSelfExePath();
        HANDLE f = CreateFileW(self.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
            errMsg = L"Failed to open self executable for payload extraction";
            return false;
        }
        LARGE_INTEGER pos{};
        pos.QuadPart = (LONGLONG)g.payloadOffset;
        if (!SetFilePointerEx(f, pos, nullptr, FILE_BEGIN)) {
            CloseHandle(f);
            errMsg = L"Failed to seek payload offset";
            return false;
        }
        HANDLE o = CreateFileW(outDllPath.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (o == INVALID_HANDLE_VALUE) {
            DWORD err = GetLastError();
            CloseHandle(f);
            wchar_t eb[128]{};
            swprintf(eb, 128, L"Failed to create temp DLL (err=%lu)", err);
            errMsg = eb;
            return false;
        }
        char chunk[65536];
        uint64_t remaining = g.payloadSize;
        bool ok = true;
        while (remaining > 0) {
            DWORD toRead = (DWORD)(remaining > sizeof(chunk) ? sizeof(chunk) : remaining);
            DWORD got = 0, wrote = 0;
            if (!ReadFile(f, chunk, toRead, &got, nullptr) || got == 0 ||
                !WriteFile(o, chunk, got, &wrote, nullptr) || wrote != got) {
                ok = false;
                break;
            }
            remaining -= got;
        }
        CloseHandle(o);
        CloseHandle(f);
        if (!ok) {
            DeleteFileW(outDllPath.c_str());
            errMsg = L"Stream write failed while extracting embedded DLL";
            return false;
        }
        return true;
    }

    if (!g.externalDllPath.empty()) {
        if (CopyFileW(g.externalDllPath.c_str(), outDllPath.c_str(), FALSE)) return true;
        wchar_t eb[256]{};
        swprintf(eb, 256, L"Failed to copy dev DLL (err=%lu): %ls",
                 GetLastError(), g.externalDllPath.c_str());
        errMsg = eb;
        return false;
    }

    errMsg = L"No embedded payload or external DLL path available";
    return false;
}

} // namespace modhub
