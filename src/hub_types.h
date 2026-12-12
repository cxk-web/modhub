#pragma once
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

namespace modhub {

static constexpr char kBundleMagic[16] = {
    'M','O','D','H','U','B','_','B','U','N','D','L','E','_','v','1'
};

#pragma pack(push, 1)
struct BundleFooter {
    char     magic[16];
    uint64_t manifestOff;
    uint32_t manifestSize;
    uint32_t entryCount;
};
#pragma pack(pop)
static_assert(sizeof(BundleFooter) == 32, "BundleFooter must be 32 bytes");

struct BundleMeta {
    std::wstring hubName = L"ModHub";
    std::wstring hubVersion = L"1.0.0";
    std::wstring updateRepo = L"cxk-web/modhub";
    std::wstring updateAsset = L"ModHub.exe";
    std::wstring builtAt;
    bool         bundled = false;
    std::wstring sourceNote;
};

struct GameEntry {
    std::wstring id;
    std::wstring nameSc;
    std::wstring nameTc;
    std::wstring nameEn;
    std::wstring modName;
    std::wstring version;
    std::wstring engine;
    std::wstring exeName;
    std::wstring windowClass;
    std::wstring overlayClass;
    std::wstring aliveMutex;
    std::wstring unloadEvent;
    std::wstring configSubdir;
    std::wstring launchArgs;
    std::wstring tagsSc;
    std::wstring tagsTc;
    std::wstring tagsEn;
    std::wstring dllFile;
    std::wstring externalDllPath; // Used only in unbundled stub dev mode
    uint64_t     payloadOffset = 0;
    uint64_t     payloadSize = 0;
    std::wstring sha256;

    const std::wstring& DisplayName(int lang) const {
        if (lang == 1 && !nameTc.empty()) return nameTc;
        if (lang == 2 && !nameEn.empty()) return nameEn;
        return !nameSc.empty() ? nameSc : id;
    }

    const std::wstring& DisplayTags(int lang) const {
        if (lang == 1 && !tagsTc.empty()) return tagsTc;
        if (lang == 2 && !tagsEn.empty()) return tagsEn;
        return tagsSc;
    }
};

struct GameRuntimeState {
    DWORD        pid = 0;
    bool         windowReady = false;
    bool         injected = false;
    bool         busy = false;
    DWORD        suppressedAutoPid = 0; // Do not auto-reinject this PID after manual unload
    DWORD        lastSeenPid = 0;
    ULONGLONG    windowReadyTick = 0;
    std::wstring customExePath;
};

struct HubLogEntry {
    std::wstring timeStr;
    std::wstring text;
    int          level = 0; // 0=info, 1=ok, 2=warn, 3=err
};

inline std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], n);
    return out;
}

inline std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], n, nullptr, nullptr);
    return out;
}

inline std::wstring FormatSizeBytes(uint64_t bytes) {
    wchar_t buf[64]{};
    if (bytes >= 1024ULL * 1024ULL) {
        swprintf(buf, 64, L"%.2f MB", (double)bytes / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        swprintf(buf, 64, L"%.1f KB", (double)bytes / 1024.0);
    } else {
        swprintf(buf, 64, L"%llu B", (unsigned long long)bytes);
    }
    return buf;
}

} // namespace modhub
