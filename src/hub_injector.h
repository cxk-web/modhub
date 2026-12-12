#pragma once
#include "hub_bundle.h"
#include <tlhelp32.h>
#include <shellapi.h>
#include <commdlg.h>

namespace modhub {

inline std::wstring EnsureTempDir() {
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);
    std::wstring dir = std::wstring(tmp) + L"ModHub";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

inline bool IsRunningFromTempDir() {
    std::wstring self = GetSelfExePath();
    std::wstring dir = EnsureTempDir();
    size_t n = dir.size();
    return n > 0 && self.size() > n &&
           _wcsnicmp(self.c_str(), dir.c_str(), n) == 0 &&
           (self[n] == L'\\' || self[n] == L'/');
}

inline uint64_t SelfFileSignature() {
    std::wstring self = GetSelfExePath();
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(self.c_str(), GetFileExInfoStandard, &fad)) {
        return (uint64_t)GetTickCount();
    }
    uint64_t h = 1469598103934665603ULL;
    auto mix = [&](uint64_t v) { h ^= v; h *= 1099511628211ULL; };
    mix(((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow);
    mix(((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) | fad.ftLastWriteTime.dwLowDateTime);
    return h;
}

inline void CleanupOldRunners(const std::wstring& dir, const std::wstring& keepName) {
    std::wstring pat = dir + L"\\ModHub_runner_*.exe";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (_wcsicmp(fd.cFileName, keepName.c_str()) == 0) continue;
        std::wstring p = dir + L"\\" + fd.cFileName;
        DeleteFileW(p.c_str()); // Silently skipped if currently running
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

inline bool ReexecFromTemp(const std::wstring& forwardArgs, bool waitChild, DWORD* outExit) {
    std::wstring self = GetSelfExePath();
    if (self.empty()) return false;
    std::wstring dir = EnsureTempDir();
    uint64_t sig = SelfFileSignature();
    wchar_t nameBuf[64]{};
    swprintf(nameBuf, 64, L"ModHub_runner_%016llx.exe", (unsigned long long)sig);
    std::wstring runner = dir + L"\\" + nameBuf;
    CleanupOldRunners(dir, nameBuf);

    // Copy if missing or size differs
    bool needCopy = true;
    WIN32_FILE_ATTRIBUTE_DATA sFad{}, dFad{};
    if (GetFileAttributesExW(self.c_str(), GetFileExInfoStandard, &sFad) &&
        GetFileAttributesExW(runner.c_str(), GetFileExInfoStandard, &dFad) &&
        sFad.nFileSizeLow == dFad.nFileSizeLow && sFad.nFileSizeHigh == dFad.nFileSizeHigh) {
        needCopy = false;
    }
    if (needCopy) {
        if (!CopyFileW(self.c_str(), runner.c_str(), FALSE)) {
            wchar_t altBuf[64]{};
            swprintf(altBuf, 64, L"ModHub_runner_%lu.exe", (unsigned long)GetCurrentProcessId());
            runner = dir + L"\\" + altBuf;
            if (!CopyFileW(self.c_str(), runner.c_str(), FALSE)) return false;
        }
    }

    std::wstring cmd = L"\"" + runner + L"\" --reexec --origin \"" + self + L"\"";
    if (!forwardArgs.empty()) {
        cmd += L" ";
        cmd += forwardArgs;
    }
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(runner.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE,
                        0, nullptr, dir.c_str(), &si, &pi)) {
        return false;
    }
    if (waitChild) {
        WaitForSingleObject(pi.hProcess, 120000);
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        if (outExit) *outExit = code;
    } else if (outExit) {
        *outExit = 0;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

inline bool IsElevated() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION el{};
    DWORD cb = 0;
    BOOL ok = GetTokenInformation(tok, TokenElevation, &el, sizeof(el), &cb);
    CloseHandle(tok);
    return ok && el.TokenIsElevated != 0;
}

inline bool ElevateSelf(const std::wstring& extraArgs, bool waitChild, DWORD* outExit) {
    std::wstring self = GetSelfExePath();
    if (self.empty()) return false;
    std::wstring params = L"--reexec --elevated";
    if (!extraArgs.empty()) {
        params += L" ";
        params += extraArgs;
    }
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = self.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) return false;
    if (sei.hProcess) {
        if (waitChild) {
            WaitForSingleObject(sei.hProcess, 120000);
            DWORD code = 1;
            GetExitCodeProcess(sei.hProcess, &code);
            if (outExit) *outExit = code;
        }
        CloseHandle(sei.hProcess);
    }
    return true;
}

inline DWORD FindGamePid(const wchar_t* exeName) {
    if (!exeName || !exeName[0]) return 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    DWORD pid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exeName) == 0) {
                pid = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

struct EnumWinCtx {
    DWORD pid;
    const wchar_t* wantClass;
    bool found;
};

inline BOOL CALLBACK EnumGameWinProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<EnumWinCtx*>(lp);
    DWORD wpid = 0;
    GetWindowThreadProcessId(hwnd, &wpid);
    if (wpid != ctx->pid) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    if (ctx->wantClass && ctx->wantClass[0]) {
        wchar_t cls[128]{};
        GetClassNameW(hwnd, cls, 128);
        if (_wcsicmp(cls, ctx->wantClass) != 0) return TRUE;
    }
    RECT rc{};
    GetWindowRect(hwnd, &rc);
    if ((rc.right - rc.left) >= 200 && (rc.bottom - rc.top) >= 150) {
        ctx->found = true;
        return FALSE;
    }
    return TRUE;
}

inline bool IsGameWindowReady(DWORD pid, const GameEntry& g) {
    if (!pid) return false;
    EnumWinCtx ctx{ pid, g.windowClass.c_str(), false };
    EnumWindows(EnumGameWinProc, reinterpret_cast<LPARAM>(&ctx));
    if (ctx.found) return true;
    // Fallback: any visible large window belonging to that PID
    EnumWinCtx anyCtx{ pid, nullptr, false };
    EnumWindows(EnumGameWinProc, reinterpret_cast<LPARAM>(&anyCtx));
    return anyCtx.found;
}

inline bool IsModInjected(const GameEntry& g) {
    if (!g.aliveMutex.empty()) {
        HANDLE hm = OpenMutexW(SYNCHRONIZE, FALSE, g.aliveMutex.c_str());
        if (hm) {
            CloseHandle(hm);
            return true;
        }
    }
    if (!g.overlayClass.empty()) {
        if (FindWindowW(g.overlayClass.c_str(), nullptr) != nullptr) return true;
    }
    return false;
}

inline void PressEndKey() {
    INPUT in[2]{};
    in[0].type = INPUT_KEYBOARD;
    in[0].ki.wVk = VK_END;
    in[0].ki.wScan = (WORD)MapVirtualKeyW(VK_END, MAPVK_VK_TO_VSC);
    in[1].type = INPUT_KEYBOARD;
    in[1].ki.wVk = VK_END;
    in[1].ki.wScan = in[0].ki.wScan;
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(1, &in[0], sizeof(INPUT));
    Sleep(70);
    SendInput(1, &in[1], sizeof(INPUT));
}

inline bool UnloadMod(const GameEntry& g, bool& usedEvent) {
    usedEvent = false;
    if (!IsModInjected(g)) return true;

    if (!g.unloadEvent.empty()) {
        HANDLE he = OpenEventW(EVENT_MODIFY_STATE, FALSE, g.unloadEvent.c_str());
        if (he) {
            usedEvent = true;
            SetEvent(he);
            CloseHandle(he);
            for (int i = 0; i < 35 && IsModInjected(g); ++i) Sleep(100);
            if (!IsModInjected(g)) {
                Sleep(180);
                return true;
            }
        }
    }

    // Fallback for legacy DLLs without named unload event
    PressEndKey();
    for (int i = 0; i < 28 && IsModInjected(g); ++i) Sleep(100);
    Sleep(180);
    return !IsModInjected(g);
}

// Returns: 1 = ok, -1 = access denied (needs elevation), 0 = other failure
inline int InjectDll(DWORD pid, const wchar_t* dllPath, DWORD* outErr, uint64_t* outHmod) {
    if (outErr) *outErr = 0;
    if (outHmod) *outHmod = 0;
    HANDLE hp = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!hp) {
        DWORD access = PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                       PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ;
        hp = OpenProcess(access, FALSE, pid);
    }
    if (!hp) {
        DWORD err = GetLastError();
        if (outErr) *outErr = err;
        return err == ERROR_ACCESS_DENIED ? -1 : 0;
    }

    size_t cb = (wcslen(dllPath) + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(hp, nullptr, cb, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) {
        DWORD err = GetLastError();
        if (outErr) *outErr = err;
        CloseHandle(hp);
        return err == ERROR_ACCESS_DENIED ? -1 : 0;
    }
    if (!WriteProcessMemory(hp, remote, dllPath, cb, nullptr)) {
        DWORD err = GetLastError();
        if (outErr) *outErr = err;
        VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
        CloseHandle(hp);
        return err == ERROR_ACCESS_DENIED ? -1 : 0;
    }

    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    auto loadLib = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        reinterpret_cast<void*>(GetProcAddress(k32, "LoadLibraryW")));
    HANDLE th = CreateRemoteThread(hp, nullptr, 0, loadLib, remote, 0, nullptr);
    if (!th) {
        DWORD err = GetLastError();
        if (outErr) *outErr = err;
        VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
        CloseHandle(hp);
        return err == ERROR_ACCESS_DENIED ? -1 : 0;
    }

    WaitForSingleObject(th, 15000);
    DWORD code = 0;
    GetExitCodeThread(th, &code);
    VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
    CloseHandle(th);
    CloseHandle(hp);
    if (outHmod) *outHmod = (uint64_t)code;
    return code != 0 ? 1 : 0;
}

inline bool OpenConfigFolder(const GameEntry& g) {
    if (g.configSubdir.empty()) return false;
    wchar_t base[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    if (!n || n >= MAX_PATH - 40) GetTempPathW(MAX_PATH, base);
    std::wstring dir = std::wstring(base) + L"\\" + g.configSubdir;
    CreateDirectoryW(dir.c_str(), nullptr);
    HINSTANCE res = ShellExecuteW(nullptr, L"explore", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(res) > 32;
}

inline bool BrowseForGameExe(HWND owner, const GameEntry& g, std::wstring& outPath) {
    wchar_t fileBuf[MAX_PATH]{};
    if (!outPath.empty() && outPath.size() < MAX_PATH) {
        wcsncpy(fileBuf, outPath.c_str(), MAX_PATH - 1);
    } else if (!g.exeName.empty() && g.exeName.size() < MAX_PATH) {
        wcsncpy(fileBuf, g.exeName.c_str(), MAX_PATH - 1);
    }
    wchar_t filter[256]{};
    int pos = swprintf(filter, 128, L"Game Executable (*.exe)");
    filter[pos + 1] = L'*'; filter[pos + 2] = L'.'; filter[pos + 3] = L'e';
    filter[pos + 4] = L'x'; filter[pos + 5] = L'e'; filter[pos + 6] = L'\0';
    filter[pos + 7] = L'\0';

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        outPath = fileBuf;
        return true;
    }
    return false;
}

inline bool LaunchGameExe(const GameEntry& g, const std::wstring& exePath, DWORD* outErr) {
    if (outErr) *outErr = 0;
    if (exePath.empty()) return false;
    std::wstring dir = GetDirOfPath(exePath);
    std::wstring cmd = L"\"" + exePath + L"\"";
    if (!g.launchArgs.empty()) {
        cmd += L" ";
        cmd += g.launchArgs;
    }
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exePath.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE,
                        0, nullptr, dir.c_str(), &si, &pi)) {
        if (outErr) *outErr = GetLastError();
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

} // namespace modhub
