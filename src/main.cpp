// ModHub — Unified Dark-Glass Multi-Game Trainer Hub & Single-File Bundled Injector
// Supports Desktop Dark-Glass GUI (default) and CLI automation (--auto / --game / --eject / --list).
#include "hub_ui.h"
#include <cstdio>

using namespace modhub;

static HANDLE g_cliOut = INVALID_HANDLE_VALUE;

static void EnsureCliConsole() {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (h != nullptr && h != INVALID_HANDLE_VALUE && GetFileType(h) != FILE_TYPE_UNKNOWN) {
        g_cliOut = h;
        return;
    }
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        SetConsoleOutputCP(CP_UTF8);
        HANDLE ch = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (ch != INVALID_HANDLE_VALUE) g_cliOut = ch;
        else g_cliOut = GetStdHandle(STD_OUTPUT_HANDLE);
    }
}

static void CliPrint(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char buf[2048];
    int n = vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(buf) - 3) n = (int)sizeof(buf) - 3;
    buf[n++] = '\n';
    buf[n] = '\0';
    if (g_cliOut != nullptr && g_cliOut != INVALID_HANDLE_VALUE) {
        DWORD wrote = 0;
        WriteFile(g_cliOut, buf, (DWORD)n, &wrote, nullptr);
    }
}

static std::wstring QuoteArgIfNeeded(const std::wstring& s) {
    if (s.find(L' ') == std::wstring::npos && s.find(L'\t') == std::wstring::npos) return s;
    return L"\"" + s + L"\"";
}

static int RunCliMode(int argc, wchar_t** argv, const std::vector<GameEntry>& games, const BundleMeta& meta,
                      bool modeList, bool modeCheckUpdate, bool modeAuto, const std::wstring& targetGame,
                      const std::wstring& ejectTarget, const std::wstring& launchPath,
                      const std::wstring& overrideDll, bool elevatedFlag) {
    EnsureCliConsole();

    if (modeCheckUpdate) {
        CliPrint("ModHub v%s | Checking updates from %s...",
                 WideToUtf8(meta.hubVersion).c_str(),
                 WideToUtf8(meta.updateRepo).c_str());
        UpdateCheckResult r = CheckForHubUpdate(meta);
        if (!r.ok) {
            CliPrint("[!] Update check failed: %s", WideToUtf8(r.errorMsg).c_str());
            return r.notFound404 ? 0 : 1;
        }
        CliPrint("[+] Latest release: %s (via %s) | asset=%s (%llu B)",
                 WideToUtf8(r.info.tagName).c_str(),
                 WideToUtf8(r.info.sourceLabel).c_str(),
                 WideToUtf8(r.info.assetName).c_str(),
                 (unsigned long long)r.info.assetSize);
        if (r.hasUpdate) {
            CliPrint("[*] UPDATE AVAILABLE: v%s -> %s",
                     WideToUtf8(meta.hubVersion).c_str(),
                     WideToUtf8(r.info.tagName).c_str());
        } else {
            CliPrint("[*] Already up to date (v%s)", WideToUtf8(meta.hubVersion).c_str());
        }
        return 0;
    }

    if (modeList) {
        CliPrint("ModHub v%s (%s) - %zu games",
                 WideToUtf8(meta.hubVersion).c_str(),
                 meta.bundled ? "embedded-bundle" : "dev-stub",
                 games.size());
        for (const auto& g : games) {
            DWORD pid = FindGamePid(g.exeName.c_str());
            bool inj = (pid != 0) && IsModInjected(g);
            CliPrint("  - %-12s | %-18s | %-12s | %-18s | payload=%llu B | status=%s%s",
                     WideToUtf8(g.id).c_str(),
                     WideToUtf8(g.DisplayName(2)).c_str(),
                     WideToUtf8(g.engine).c_str(),
                     WideToUtf8(g.version).c_str(),
                     (unsigned long long)g.payloadSize,
                     inj ? "INJECTED" : (pid ? "RUNNING" : "STOPPED"),
                     pid ? (" (PID=" + std::to_string(pid) + ")").c_str() : "");
        }
        return 0;
    }

    if (!ejectTarget.empty()) {
        int unloaded = 0;
        for (const auto& g : games) {
            if (_wcsicmp(ejectTarget.c_str(), L"all") != 0 &&
                _wcsicmp(ejectTarget.c_str(), g.id.c_str()) != 0) continue;
            if (!IsModInjected(g)) {
                CliPrint("[*] %s is not injected", WideToUtf8(g.id).c_str());
                continue;
            }
            bool usedEv = false;
            bool ok = UnloadMod(g, usedEv);
            CliPrint("[%c] %s unload %s (%s)", ok ? '+' : '!',
                     WideToUtf8(g.id).c_str(), ok ? "ok" : "timeout", usedEv ? "Event" : "END");
            if (ok) ++unloaded;
        }
        CliPrint("[*] Eject done (%d unloaded)", unloaded);
        return 0;
    }

    // Select games to inject
    std::vector<const GameEntry*> targets;
    if (!targetGame.empty()) {
        for (const auto& g : games) {
            if (_wcsicmp(g.id.c_str(), targetGame.c_str()) == 0 ||
                _wcsicmp(g.modName.c_str(), targetGame.c_str()) == 0) {
                targets.push_back(&g);
                break;
            }
        }
        if (targets.empty()) {
            CliPrint("[!] Unknown game id: %s", WideToUtf8(targetGame).c_str());
            return 1;
        }
    } else if (modeAuto) {
        for (const auto& g : games) {
            if (FindGamePid(g.exeName.c_str()) != 0) targets.push_back(&g);
        }
        if (targets.empty()) {
            CliPrint("[!] No supported game is currently running");
            return 1;
        }
    }

    int failures = 0;
    for (const GameEntry* gp : targets) {
        const GameEntry& g = *gp;
        DWORD pid = FindGamePid(g.exeName.c_str());
        if (!pid && !launchPath.empty()) {
            DWORD lerr = 0;
            CliPrint("[*] Launching %s...", WideToUtf8(launchPath).c_str());
            if (LaunchGameExe(g, launchPath, &lerr)) {
                for (int i = 0; i < 120 && !pid; ++i) { Sleep(500); pid = FindGamePid(g.exeName.c_str()); }
                if (pid) {
                    for (int i = 0; i < 60 && !IsGameWindowReady(pid, g); ++i) Sleep(400);
                    Sleep(2500);
                }
            } else {
                CliPrint("[!] Launch failed err=%lu", (unsigned long)lerr);
            }
        }
        if (!pid) {
            CliPrint("[!] %s (%s) is not running", WideToUtf8(g.id).c_str(), WideToUtf8(g.exeName).c_str());
            ++failures;
            continue;
        }
        if (IsModInjected(g)) {
            CliPrint("[*] %s already injected, unloading old instance...", WideToUtf8(g.id).c_str());
            bool usedEv = false;
            UnloadMod(g, usedEv);
        }
        std::wstring dllPath = overrideDll;
        if (dllPath.empty()) {
            std::wstring err;
            if (!ExtractGameDll(g, EnsureTempDir(), dllPath, err)) {
                CliPrint("[!] Extract failed for %s: %s", WideToUtf8(g.id).c_str(), WideToUtf8(err).c_str());
                ++failures;
                continue;
            }
        }
        DWORD injErr = 0;
        uint64_t hmod = 0;
        int rc = InjectDll(pid, dllPath.c_str(), &injErr, &hmod);
        if (rc < 0 && !elevatedFlag && !IsElevated()) {
            std::wstring fwd;
            for (int i = 1; i < argc; ++i) {
                if (_wcsicmp(argv[i], L"--reexec") == 0 || _wcsicmp(argv[i], L"--elevated") == 0) continue;
                if (!fwd.empty()) fwd += L" ";
                fwd += QuoteArgIfNeeded(argv[i]);
            }
            DWORD elevRc = 1;
            if (ElevateSelf(fwd, true, &elevRc)) return (int)elevRc;
        }
        if (rc == 1) {
            CliPrint("[+] Injected %s into PID=%lu (hmod=0x%llx)",
                     WideToUtf8(g.id).c_str(), (unsigned long)pid, (unsigned long long)hmod);
        } else {
            CliPrint("[!] Injection failed for %s (rc=%d, err=%lu)",
                     WideToUtf8(g.id).c_str(), rc, (unsigned long)injErr);
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int) {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);

    bool modeList = false, modeCheckUpdate = false, modeAuto = false, modeHelp = false;
    bool reexec = false, noReexec = false, elevatedFlag = false;
    std::wstring targetGame, ejectTarget, launchPath, overrideDll, originExe, overrideRepo;

    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"--list") == 0) modeList = true;
        else if (_wcsicmp(argv[i], L"--check-update") == 0) modeCheckUpdate = true;
        else if (_wcsicmp(argv[i], L"--repo") == 0 && i + 1 < argc) overrideRepo = argv[++i];
        else if (_wcsicmp(argv[i], L"--auto") == 0) modeAuto = true;
        else if (_wcsicmp(argv[i], L"--help") == 0 || _wcsicmp(argv[i], L"-h") == 0) modeHelp = true;
        else if (_wcsicmp(argv[i], L"--reexec") == 0) reexec = true;
        else if (_wcsicmp(argv[i], L"--no-reexec") == 0) noReexec = true;
        else if (_wcsicmp(argv[i], L"--elevated") == 0) elevatedFlag = true;
        else if (_wcsicmp(argv[i], L"--origin") == 0 && i + 1 < argc) originExe = argv[++i];
        else if (_wcsicmp(argv[i], L"--game") == 0 && i + 1 < argc) targetGame = argv[++i];
        else if (_wcsicmp(argv[i], L"--eject") == 0) {
            if (i + 1 < argc && argv[i + 1][0] != L'-') ejectTarget = argv[++i];
            else ejectTarget = L"all";
        }
        else if (_wcsicmp(argv[i], L"--launch") == 0 && i + 1 < argc) launchPath = argv[++i];
        else if (_wcsicmp(argv[i], L"--dll") == 0 && i + 1 < argc) overrideDll = argv[++i];
    }

    if (modeHelp) {
        EnsureCliConsole();
        CliPrint("ModHub Unified Trainer");
        CliPrint("  ModHub.exe                              Launch Dark-Glass Desktop GUI");
        CliPrint("  ModHub.exe --list                       List embedded games & status");
        CliPrint("  ModHub.exe --check-update               Check GitHub Releases for latest version");
        CliPrint("  ModHub.exe --auto                       Auto-inject running supported games");
        CliPrint("  ModHub.exe --game <id> [--launch <exe>] Inject specific game (deadsector|mortuus)");
        CliPrint("  ModHub.exe --eject [id|all]             Safely unload injected mod(s)");
        if (argv) LocalFree(argv);
        return 0;
    }

    bool isCli = modeList || modeCheckUpdate || modeAuto || !targetGame.empty() || !ejectTarget.empty();

    // Relocate into %TEMP%\ModHub\ automatically (avoids OpenProcess ERROR_ACCESS_DENIED from workspace/Desktop paths)
    // Skip reexec for read-only --list / --check-update or explicit --no-reexec
    if (!reexec && !noReexec && !modeList && !modeCheckUpdate && !IsRunningFromTempDir()) {
        std::wstring fwd;
        for (int i = 1; i < argc; ++i) {
            if (!fwd.empty()) fwd += L" ";
            fwd += QuoteArgIfNeeded(argv[i]);
        }
        DWORD subRc = 0;
        if (ReexecFromTemp(fwd, isCli, &subRc)) {
            if (argv) LocalFree(argv);
            return (int)subRc;
        }
    }

    if (isCli) {
        std::vector<GameEntry> games;
        BundleMeta meta;
        if (!LoadBundleManifest(games, meta)) {
            EnsureCliConsole();
            CliPrint("[!] Failed to load ModHub manifest (no embedded bundle and no games.json)");
            if (argv) LocalFree(argv);
            return 1;
        }
        if (!overrideRepo.empty()) meta.updateRepo = overrideRepo;
        int rc = RunCliMode(argc, argv, games, meta, modeList, modeCheckUpdate, modeAuto, targetGame,
                            ejectTarget, launchPath, overrideDll, elevatedFlag);
        if (argv) LocalFree(argv);
        return rc;
    }
    if (argv) LocalFree(argv);

    // GUI single-instance guard: bring existing ModHub window to foreground
    HANDLE hSingle = CreateMutexW(nullptr, TRUE, L"Local\\ModHub_GUI_SingleInstance");
    if (hSingle && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"ModHubWindow", nullptr);
        if (existing) {
            ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
        }
        CloseHandle(hSingle);
        return 0;
    }

    HubApp app;
    app.originExePath = originExe.empty() ? GetSelfExePath() : originExe;
    app.singleMutexPtr = &hSingle;
    if (!app.Init(hInst)) {
        if (hSingle) CloseHandle(hSingle);
        return 1;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    app.Shutdown();
    if (hSingle) {
        ReleaseMutex(hSingle);
        CloseHandle(hSingle);
    }
    return 0;
}
