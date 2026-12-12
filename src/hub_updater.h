#pragma once
#include "hub_bundle.h"
#include <winhttp.h>
#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <functional>

namespace modhub {

struct ReleaseInfo {
    std::wstring tagName;       // e.g. "v1.2.0"
    std::wstring releaseName;   // e.g. "ModHub v1.2.0"
    std::wstring body;          // Release notes (markdown)
    std::wstring htmlUrl;       // GitHub release page
    std::wstring assetName;     // Matched asset filename
    std::wstring downloadUrl;   // Official browser_download_url
    uint64_t     assetSize = 0;
    std::wstring sourceLabel;   // "GitHub" or mirror host
};

struct UpdateCheckResult {
    bool        ok = false;
    bool        hasUpdate = false;
    bool        notFound404 = false;
    ReleaseInfo info;
    std::wstring errorMsg;
};

inline std::vector<int> ParseVersionParts(const std::wstring& ver) {
    std::vector<int> parts;
    size_t i = 0;
    while (i < ver.size() && (ver[i] == L' ' || ver[i] == L'v' || ver[i] == L'V')) ++i;
    while (i < ver.size() && parts.size() < 4) {
        if (ver[i] < L'0' || ver[i] > L'9') break;
        int val = 0;
        while (i < ver.size() && ver[i] >= L'0' && ver[i] <= L'9') {
            val = val * 10 + (int)(ver[i] - L'0');
            ++i;
        }
        parts.push_back(val);
        if (i < ver.size() && ver[i] == L'.') ++i;
        else break;
    }
    while (parts.size() < 3) parts.push_back(0);
    return parts;
}

// Returns >0 if remote > local, 0 if equal, <0 if remote < local
inline int CompareSemVer(const std::wstring& remote, const std::wstring& local) {
    auto r = ParseVersionParts(remote);
    auto l = ParseVersionParts(local);
    size_t n = std::max(r.size(), l.size());
    r.resize(n, 0);
    l.resize(n, 0);
    for (size_t i = 0; i < n; ++i) {
        if (r[i] != l[i]) return r[i] > l[i] ? 1 : -1;
    }
    return 0;
}

inline std::wstring StripLeadingV(const std::wstring& s) {
    if (!s.empty() && (s[0] == L'v' || s[0] == L'V')) return s.substr(1);
    return s;
}

namespace updater_detail {

struct ParsedUrl {
    bool          https = true;
    std::wstring  host;
    INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
    std::wstring  path;
};

inline bool CrackUrl(const std::wstring& url, ParsedUrl& out) {
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256]{};
    wchar_t pathBuf[2048]{};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) return false;
    out.https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    out.host.assign(uc.lpszHostName, uc.dwHostNameLength);
    out.port = uc.nPort;
    out.path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (out.path.empty()) out.path = L"/";
    return !out.host.empty();
}

inline HINTERNET OpenWinHttpSession(const std::wstring& userAgent, int connectMs, int recvMs) {
    HINTERNET hSess = nullptr;

    // Respect Windows system proxy (e.g. Clash/v2rayN/IE manual proxy) which WinHTTP default ignores
    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG ieCfg{};
    if (WinHttpGetIEProxyConfigForCurrentUser(&ieCfg)) {
        if (ieCfg.lpszProxy && ieCfg.lpszProxy[0]) {
            hSess = WinHttpOpen(
                userAgent.c_str(),
                WINHTTP_ACCESS_TYPE_NAMED_PROXY,
                ieCfg.lpszProxy,
                (ieCfg.lpszProxyBypass && ieCfg.lpszProxyBypass[0]) ? ieCfg.lpszProxyBypass : WINHTTP_NO_PROXY_BYPASS,
                0);
        }
        if (ieCfg.lpszAutoConfigUrl) GlobalFree(ieCfg.lpszAutoConfigUrl);
        if (ieCfg.lpszProxy) GlobalFree(ieCfg.lpszProxy);
        if (ieCfg.lpszProxyBypass) GlobalFree(ieCfg.lpszProxyBypass);
    }

    if (!hSess) {
        hSess = WinHttpOpen(
            userAgent.c_str(),
            WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
    }
    if (!hSess) {
        hSess = WinHttpOpen(
            userAgent.c_str(),
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
    }
    if (!hSess) return nullptr;
    WinHttpSetTimeouts(hSess, 5000, connectMs, 10000, recvMs);
    DWORD protos = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | 0x00002000; // TLS 1.2 + TLS 1.3
    if (!WinHttpSetOption(hSess, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof(protos))) {
        protos = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        WinHttpSetOption(hSess, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof(protos));
    }
    return hSess;
}

inline bool HttpGetText(const std::wstring& url, const std::wstring& userAgent,
                        DWORD& outStatus, std::string& outBody, std::wstring& outErr) {
    outStatus = 0;
    outBody.clear();
    ParsedUrl u;
    if (!CrackUrl(url, u)) {
        outErr = L"URL parse failed";
        return false;
    }

    HINTERNET hSess = OpenWinHttpSession(userAgent, 6000, 12000);
    if (!hSess) {
        outErr = L"WinHttpOpen failed";
        return false;
    }

    HINTERNET hConn = WinHttpConnect(hSess, u.host.c_str(), u.port, 0);
    if (!hConn) {
        outErr = L"WinHttpConnect failed (" + std::to_wstring(GetLastError()) + L")";
        WinHttpCloseHandle(hSess);
        return false;
    }

    DWORD flags = u.https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", u.path.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) {
        outErr = L"WinHttpOpenRequest failed (" + std::to_wstring(GetLastError()) + L")";
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        return false;
    }

    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    const wchar_t* hdrs = L"Accept: application/vnd.github+json\r\n";
    BOOL ok = WinHttpSendRequest(hReq, hdrs, (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(hReq, nullptr);
    if (!ok) {
        outErr = L"HTTP request failed (" + std::to_wstring(GetLastError()) + L")";
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        return false;
    }

    DWORD sz = sizeof(outStatus);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &outStatus, &sz, WINHTTP_NO_HEADER_INDEX);

    char buf[8192];
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
        DWORD toRead = std::min<DWORD>(avail, (DWORD)sizeof(buf));
        DWORD got = 0;
        if (!WinHttpReadData(hReq, buf, toRead, &got) || got == 0) break;
        outBody.append(buf, got);
        if (outBody.size() > 2 * 1024 * 1024) break;
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);
    return outStatus >= 200 && outStatus < 300;
}

inline bool HttpDownloadFile(const std::wstring& url, const std::wstring& userAgent,
                             const std::wstring& destPath, uint64_t expectedSize,
                             const std::atomic<bool>* cancelFlag,
                             const std::function<void(uint64_t, uint64_t)>& onProgress,
                             DWORD& outStatus, std::wstring& outErr) {
    outStatus = 0;
    ParsedUrl u;
    if (!CrackUrl(url, u)) {
        outErr = L"URL parse failed";
        return false;
    }

    HINTERNET hSess = OpenWinHttpSession(userAgent, 8000, 30000);
    if (!hSess) {
        outErr = L"WinHttpOpen failed";
        return false;
    }

    HINTERNET hConn = WinHttpConnect(hSess, u.host.c_str(), u.port, 0);
    if (!hConn) {
        outErr = L"WinHttpConnect failed (" + std::to_wstring(GetLastError()) + L")";
        WinHttpCloseHandle(hSess);
        return false;
    }

    DWORD flags = u.https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", u.path.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) {
        outErr = L"WinHttpOpenRequest failed (" + std::to_wstring(GetLastError()) + L")";
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        return false;
    }

    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    BOOL ok = WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(hReq, nullptr);
    if (!ok) {
        outErr = L"HTTP download request failed (" + std::to_wstring(GetLastError()) + L")";
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        return false;
    }

    DWORD sz = sizeof(outStatus);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &outStatus, &sz, WINHTTP_NO_HEADER_INDEX);
    if (outStatus < 200 || outStatus >= 300) {
        outErr = L"HTTP " + std::to_wstring(outStatus);
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        return false;
    }

    uint64_t total = expectedSize;
    wchar_t clBuf[64]{};
    DWORD clSz = sizeof(clBuf);
    if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH,
                            WINHTTP_HEADER_NAME_BY_INDEX, clBuf, &clSz, WINHTTP_NO_HEADER_INDEX)) {
        uint64_t parsed = _wcstoui64(clBuf, nullptr, 10);
        if (parsed > 0) total = parsed;
    }

    HANDLE hf = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        outErr = L"CreateFileW failed (" + std::to_wstring(GetLastError()) + L")";
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        return false;
    }

    std::vector<char> buf(32768);
    uint64_t downloaded = 0;
    bool writeOk = true;
    bool canceled = false;
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
        if (cancelFlag && cancelFlag->load()) {
            canceled = true;
            break;
        }
        DWORD toRead = std::min<DWORD>(avail, (DWORD)buf.size());
        DWORD got = 0;
        if (!WinHttpReadData(hReq, buf.data(), toRead, &got)) {
            writeOk = false;
            outErr = L"WinHttpReadData failed (" + std::to_wstring(GetLastError()) + L")";
            break;
        }
        if (got == 0) break;
        DWORD wrote = 0;
        if (!WriteFile(hf, buf.data(), got, &wrote, nullptr) || wrote != got) {
            writeOk = false;
            outErr = L"WriteFile failed (" + std::to_wstring(GetLastError()) + L")";
            break;
        }
        downloaded += got;
        if (onProgress) onProgress(downloaded, total);
    }

    CloseHandle(hf);
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);

    if (canceled) {
        DeleteFileW(destPath.c_str());
        outErr = L"Canceled";
        return false;
    }
    if (!writeOk || downloaded < 65536) {
        DeleteFileW(destPath.c_str());
        if (outErr.empty()) outErr = L"Downloaded file too small";
        return false;
    }
    return true;
}

inline bool ParseGitHubReleaseJson(const std::string& json, const std::wstring& wantAsset, ReleaseInfo& out) {
    using namespace json_lite;
    size_t i = 0;
    SkipWs(json, i);
    if (i >= json.size() || json[i] != '{') return false;
    ++i;

    struct Asset {
        std::wstring name;
        std::wstring url;
        uint64_t size = 0;
    };
    std::vector<Asset> assets;

    while (i < json.size()) {
        SkipWs(json, i);
        if (i < json.size() && json[i] == '}') { ++i; break; }
        std::string key;
        if (!ParseString(json, i, key)) return false;
        SkipWs(json, i);
        if (i >= json.size() || json[i] != ':') return false;
        ++i;
        SkipWs(json, i);

        auto readW = [&](std::wstring& dst) {
            std::string v;
            if (ParseString(json, i, v)) dst = Utf8ToWide(v);
            else SkipValue(json, i);
        };

        if (key == "tag_name") readW(out.tagName);
        else if (key == "name") readW(out.releaseName);
        else if (key == "body") readW(out.body);
        else if (key == "html_url") readW(out.htmlUrl);
        else if (key == "assets" && i < json.size() && json[i] == '[') {
            ++i;
            while (i < json.size()) {
                SkipWs(json, i);
                if (i < json.size() && json[i] == ']') { ++i; break; }
                if (json[i] != '{') { SkipValue(json, i); continue; }
                ++i;
                Asset a;
                while (i < json.size()) {
                    SkipWs(json, i);
                    if (i < json.size() && json[i] == '}') { ++i; break; }
                    std::string ak;
                    if (!ParseString(json, i, ak)) return false;
                    SkipWs(json, i);
                    if (i >= json.size() || json[i] != ':') return false;
                    ++i;
                    SkipWs(json, i);
                    if (ak == "name") readW(a.name);
                    else if (ak == "browser_download_url") readW(a.url);
                    else if (ak == "size") { if (!ParseUint64(json, i, a.size)) SkipValue(json, i); }
                    else SkipValue(json, i);
                    SkipWs(json, i);
                    if (i < json.size() && json[i] == ',') ++i;
                }
                if (!a.name.empty() && !a.url.empty()) assets.push_back(std::move(a));
                SkipWs(json, i);
                if (i < json.size() && json[i] == ',') ++i;
            }
        } else {
            SkipValue(json, i);
        }

        SkipWs(json, i);
        if (i < json.size() && json[i] == ',') ++i;
    }

    if (out.tagName.empty()) return false;

    // Exact asset name match first, then fallback to first .exe asset
    const Asset* chosen = nullptr;
    for (const auto& a : assets) {
        if (!wantAsset.empty() && _wcsicmp(a.name.c_str(), wantAsset.c_str()) == 0) {
            chosen = &a;
            break;
        }
    }
    if (!chosen) {
        for (const auto& a : assets) {
            if (a.name.size() >= 4 && _wcsicmp(a.name.c_str() + a.name.size() - 4, L".exe") == 0) {
                chosen = &a;
                break;
            }
        }
    }
    if (chosen) {
        out.assetName = chosen->name;
        out.downloadUrl = chosen->url;
        out.assetSize = chosen->size;
    }
    return true;
}

} // namespace updater_detail

// Verify downloaded file is a real PE + valid MODHUB_BUNDLE_v1 self-contained exe
inline bool ValidateDownloadedModHubExe(const std::wstring& exePath, std::wstring& outErr) {
    HANDLE f = CreateFileW(exePath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        outErr = L"Cannot open downloaded file";
        return false;
    }
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(f, &sz) || sz.QuadPart < 65536) {
        CloseHandle(f);
        outErr = L"Downloaded file too small";
        return false;
    }

    char mz[2]{};
    DWORD got = 0;
    if (!ReadFile(f, mz, 2, &got, nullptr) || got != 2 || mz[0] != 'M' || mz[1] != 'Z') {
        CloseHandle(f);
        outErr = L"Invalid PE header (mirror may have returned HTML)";
        return false;
    }

    LARGE_INTEGER footPos{};
    footPos.QuadPart = sz.QuadPart - (LONGLONG)sizeof(BundleFooter);
    BundleFooter footer{};
    if (!SetFilePointerEx(f, footPos, nullptr, FILE_BEGIN) ||
        !ReadFile(f, &footer, sizeof(footer), &got, nullptr) ||
        got != sizeof(footer) ||
        memcmp(footer.magic, kBundleMagic, 16) != 0 ||
        footer.manifestSize == 0 ||
        footer.manifestSize >= 4 * 1024 * 1024 ||
        footer.manifestOff + footer.manifestSize > (uint64_t)footPos.QuadPart) {
        CloseHandle(f);
        outErr = L"Invalid MODHUB_BUNDLE_v1 footer";
        return false;
    }

    std::string manifest(footer.manifestSize, '\0');
    LARGE_INTEGER mpos{};
    mpos.QuadPart = (LONGLONG)footer.manifestOff;
    DWORD mgot = 0;
    bool readOk = SetFilePointerEx(f, mpos, nullptr, FILE_BEGIN) &&
                  ReadFile(f, &manifest[0], footer.manifestSize, &mgot, nullptr) &&
                  mgot == footer.manifestSize;
    CloseHandle(f);
    if (!readOk) {
        outErr = L"Failed to read embedded manifest";
        return false;
    }

    std::vector<GameEntry> games;
    BundleMeta meta;
    if (!json_lite::ParseManifestJson(manifest, L"", games, meta)) {
        outErr = L"Embedded manifest JSON parse failed";
        return false;
    }
    return true;
}

inline UpdateCheckResult CheckForHubUpdate(const BundleMeta& meta) {
    UpdateCheckResult res;
    std::wstring repo = meta.updateRepo.empty() ? L"cxk-web/modhub" : meta.updateRepo;
    std::wstring asset = meta.updateAsset.empty() ? L"ModHub.exe" : meta.updateAsset;
    std::wstring ua = L"ModHub/" + meta.hubVersion;

    std::wstring apiUrl = L"https://api.github.com/repos/" + repo + L"/releases/latest";
    struct Source {
        std::wstring label;
        std::wstring url;
    };
    std::vector<Source> sources = {
        { L"GitHub",       apiUrl },
        { L"gh-proxy.com", L"https://gh-proxy.com/" + apiUrl },
        { L"ghfast.top",   L"https://ghfast.top/" + apiUrl },
        { L"ghproxy.net",  L"https://ghproxy.net/" + apiUrl },
    };

    std::wstring lastErr;
    for (size_t idx = 0; idx < sources.size(); ++idx) {
        DWORD status = 0;
        std::string body;
        std::wstring err;
        bool ok = updater_detail::HttpGetText(sources[idx].url, ua, status, body, err);
        if (ok && !body.empty()) {
            ReleaseInfo info;
            if (updater_detail::ParseGitHubReleaseJson(body, asset, info)) {
                info.sourceLabel = sources[idx].label;
                res.ok = true;
                res.info = std::move(info);
                res.hasUpdate = CompareSemVer(res.info.tagName, meta.hubVersion) > 0;
                return res;
            }
            lastErr = L"Release JSON parse failed (" + sources[idx].label + L")";
        } else {
            if (status == 404 && (idx == 0 || body.find("Not Found") != std::string::npos)) {
                res.notFound404 = true;
                res.errorMsg = L"No published GitHub Release found for " + repo + L" (HTTP 404)";
                return res;
            }
            lastErr = sources[idx].label + L": " + (status ? (L"HTTP " + std::to_wstring(status)) : err);
        }
    }

    res.errorMsg = lastErr.empty() ? L"All update endpoints unreachable" : lastErr;
    return res;
}

inline bool DownloadHubUpdate(const ReleaseInfo& info, const std::wstring& currentVer,
                              const std::wstring& stagedPath,
                              const std::atomic<bool>* cancelFlag,
                              const std::function<void(uint64_t, uint64_t)>& onProgress,
                              std::wstring& outUsedSource, std::wstring& outErr) {
    if (info.downloadUrl.empty()) {
        outErr = L"Release contains no downloadable .exe asset";
        return false;
    }
    std::wstring ua = L"ModHub/" + currentVer;
    struct Source {
        std::wstring label;
        std::wstring url;
    };
    std::vector<Source> sources = {
        { L"GitHub",       info.downloadUrl },
        { L"gh-proxy.com", L"https://gh-proxy.com/" + info.downloadUrl },
        { L"ghfast.top",   L"https://ghfast.top/" + info.downloadUrl },
        { L"ghproxy.net",  L"https://ghproxy.net/" + info.downloadUrl },
    };

    std::wstring lastErr;
    for (const auto& src : sources) {
        if (cancelFlag && cancelFlag->load()) {
            outErr = L"Canceled";
            return false;
        }
        DWORD status = 0;
        std::wstring err;
        if (updater_detail::HttpDownloadFile(src.url, ua, stagedPath, info.assetSize,
                                             cancelFlag, onProgress, status, err)) {
            std::wstring valErr;
            if (ValidateDownloadedModHubExe(stagedPath, valErr)) {
                outUsedSource = src.label;
                return true;
            }
            DeleteFileW(stagedPath.c_str());
            lastErr = src.label + L": " + valErr;
        } else {
            lastErr = src.label + L": " + err;
        }
    }

    outErr = lastErr.empty() ? L"Download failed from all sources" : lastErr;
    return false;
}

// Replaces targetExe with stagedExe and launches the updated exe.
// If running from %TEMP% runner (self != target), replaces directly; otherwise spawns a hidden swap script.
inline bool ApplyUpdateAndRestart(const std::wstring& stagedExe, const std::wstring& targetExe,
                                  const std::wstring& tempDir, std::wstring& outErr) {
    std::wstring self = GetSelfExePath();
    bool sameFile = (_wcsicmp(self.c_str(), targetExe.c_str()) == 0);

    if (!sameFile) {
        // Direct atomic replace (original exe already exited when spawning %TEMP% runner)
        bool replaced = false;
        DWORD lastErr = 0;
        for (int attempt = 0; attempt < 6; ++attempt) {
            if (MoveFileExW(stagedExe.c_str(), targetExe.c_str(),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
                replaced = true;
                break;
            }
            lastErr = GetLastError();
            Sleep(150);
        }
        if (replaced) {
            std::wstring cmd = L"\"" + targetExe + L"\"";
            std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
            cmdBuf.push_back(L'\0');
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (!CreateProcessW(targetExe.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE,
                                0, nullptr, GetDirOfPath(targetExe).c_str(), &si, &pi)) {
                outErr = L"Updated file saved, but relaunch failed (err=" + std::to_wstring(GetLastError()) + L")";
                return false;
            }
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return true;
        }
        if (lastErr == ERROR_ACCESS_DENIED) {
            outErr = L"Access denied writing " + targetExe + L" (try running as Admin)";
            return false;
        }
        // Fall through to delayed swap helper if file is temporarily locked
    }

    // Delayed swap script for --no-reexec or temporarily locked target
    std::wstring batPath = tempDir + L"\\modhub_apply_update.cmd";
    FILE* f = _wfopen(batPath.c_str(), L"wb");
    if (!f) {
        outErr = L"Failed to create update helper script";
        return false;
    }
    std::string stagedUtf8 = WideToUtf8(stagedExe);
    std::string targetUtf8 = WideToUtf8(targetExe);
    fprintf(f, "@echo off\r\n");
    fprintf(f, "chcp 65001 >nul\r\n");
    fprintf(f, "for /L %%%%i in (1,1,20) do (\r\n");
    fprintf(f, "  ping -n 2 127.0.0.1 >nul\r\n");
    fprintf(f, "  move /y \"%s\" \"%s\" >nul 2>&1 && goto :launch\r\n", stagedUtf8.c_str(), targetUtf8.c_str());
    fprintf(f, ")\r\n");
    fprintf(f, ":launch\r\n");
    fprintf(f, "start \"\" \"%s\"\r\n", targetUtf8.c_str());
    fprintf(f, "del \"%%~f0\"\r\n");
    fclose(f);

    std::wstring cmd = L"cmd.exe /c \"" + batPath + L"\"";
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, tempDir.c_str(), &si, &pi)) {
        outErr = L"Failed to spawn update helper (err=" + std::to_wstring(GetLastError()) + L")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

} // namespace modhub
