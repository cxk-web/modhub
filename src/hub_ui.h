#pragma once
#include "hub_config.h"
#include "hub_injector.h"
#include "hub_updater.h"
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <mutex>
#include <thread>

namespace modhub {

using namespace Gdiplus;

static constexpr UINT WM_APP_REFRESH      = WM_APP + 101;
static constexpr UINT WM_APP_ELEVATE      = WM_APP + 102;
static constexpr UINT WM_APP_UPDATE_FOUND = WM_APP + 103;
static constexpr UINT WM_APP_UPDATE_APPLY = WM_APP + 104;
static constexpr UINT_PTR kTimerPoll = 1;

static constexpr int kShadowPad = 10;
static constexpr int kPanelW = 960;
static constexpr int kPanelH = 640;
static constexpr int kWinW = kPanelW + kShadowPad * 2;
static constexpr int kWinH = kPanelH + kShadowPad * 2;

struct HitRect {
    RectF r;
    int   action = 0; // 1=close,2=min,3=lang0,4=lang1,5=lang2, 10=smartInj,11=autoWatch,12=unloadAll,13=clearLog,14=elevate
                      // 100+idx=primary, 200+idx=unload, 300+idx=config, 400+idx=browse
    bool  enabled = true;
};

class HubApp {
public:
    HWND hwnd = nullptr;
    HICON hIconBig = nullptr;
    HICON hIconSm = nullptr;
    ULONG_PTR gdiplusToken = 0;
    HDC memDc = nullptr;
    HBITMAP dibBmp = nullptr;
    void* dibBits = nullptr;

    FontFamily* ff = nullptr;
    Font* fontTitle = nullptr;
    Font* fontCard = nullptr;
    Font* fontBody = nullptr;
    Font* fontSmall = nullptr;
    Font* fontTiny = nullptr;

    BundleMeta meta;
    HubConfig cfg;
    std::vector<GameEntry> games;
    std::vector<GameRuntimeState> states;
    std::deque<HubLogEntry> logs;
    std::mutex mu;

    std::atomic<bool> shuttingDown{false};
    std::atomic<bool> elevationSuggested{false};
    std::vector<HitRect> hits;

    // Auto-updater state
    enum UpdateState { kUpdIdle = 0, kUpdChecking, kUpdLatest, kUpdAvailable, kUpdDownloading, kUpdError };
    std::wstring originExePath;
    HANDLE* singleMutexPtr = nullptr;
    int updateState = kUpdIdle;
    ReleaseInfo latestRelease;
    uint64_t dlBytes = 0;
    uint64_t dlTotal = 0;
    std::wstring stagedUpdatePath;
    bool autoUpdatePrompted = false;

    int hoverAction = 0;
    int pressAction = 0;
    bool dragging = false;
    POINT dragStartCursor{};
    POINT dragStartWin{};
    float scrollY = 0.f;
    float maxScrollY = 0.f;

    const wchar_t* Tr(const wchar_t* sc, const wchar_t* tc, const wchar_t* en) const {
        return T(cfg.uiLang, sc, tc, en);
    }

    void AddLog(int level, const std::wstring& text) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t tbuf[32]{};
        swprintf(tbuf, 32, L"%02u:%02u:%02u", st.wHour, st.wMinute, st.wSecond);
        {
            std::lock_guard<std::mutex> lk(mu);
            logs.push_front(HubLogEntry{ tbuf, text, level });
            while (logs.size() > 40) logs.pop_back();
        }
        if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);
    }

    bool Init(HINSTANCE hInst) {
        typedef HANDLE(WINAPI* pfnSetCtx)(HANDLE);
        auto setCtx = reinterpret_cast<pfnSetCtx>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetThreadDpiAwarenessContext")));
        if (setCtx) setCtx(reinterpret_cast<HANDLE>(-4));

        GdiplusStartupInput gsi{};
        GdiplusStartup(&gdiplusToken, &gsi, nullptr);
        ff = new FontFamily(L"Microsoft YaHei");
        fontTitle = new Font(ff, 21.5f, FontStyleBold, UnitPixel);
        fontCard  = new Font(ff, 17.5f, FontStyleBold, UnitPixel);
        fontBody  = new Font(ff, 14.5f, FontStyleBold, UnitPixel);
        fontSmall = new Font(ff, 13.0f, FontStyleBold, UnitPixel);
        fontTiny  = new Font(ff, 12.0f, FontStyleBold, UnitPixel);

        LoadHubConfig(cfg);
        LoadBundleManifest(games, meta);
        states.resize(games.size());
        for (size_t i = 0; i < games.size(); ++i) {
            auto it = cfg.gamePaths.find(games[i].id);
            if (it != cfg.gamePaths.end()) states[i].customExePath = it->second;
        }

        // Create 32bpp top-down DIB
        HDC screenDc = GetDC(nullptr);
        memDc = CreateCompatibleDC(screenDc);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = kWinW;
        bmi.bmiHeader.biHeight = -kWinH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        dibBmp = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
        SelectObject(memDc, dibBmp);
        ReleaseDC(nullptr, screenDc);

        hIconBig = static_cast<HICON>(LoadImageW(
            hInst, MAKEINTRESOURCEW(101), IMAGE_ICON,
            GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
        hIconSm = static_cast<HICON>(LoadImageW(
            hInst, MAKEINTRESOURCEW(101), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WndProcStatic;
        wc.hInstance = hInst;
        wc.hIcon = hIconBig;
        wc.hIconSm = hIconSm;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"ModHubWindow";
        RegisterClassExW(&wc);

        int wx = cfg.winX, wy = cfg.winY;
        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (wx < vx - 200 || wx > vx + vw - 160 || wy < vy - 40 || wy > vy + vh - 120) {
            int sw = GetSystemMetrics(SM_CXSCREEN);
            int sh = GetSystemMetrics(SM_CYSCREEN);
            wx = (sw - kWinW) / 2;
            wy = (sh - kWinH) / 2;
        }

        hwnd = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_APPWINDOW,
            L"ModHubWindow", L"ModHub",
            WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
            wx, wy, kWinW, kWinH, nullptr, nullptr, hInst, this);
        if (!hwnd) return false;

        if (hIconBig) SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hIconBig));
        if (hIconSm)  SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hIconSm));

        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);

        {
            wchar_t buf[256]{};
            swprintf(buf, 256,
                     Tr(L"ModHub v%ls 就绪 · 已加载 %zu 款游戏 (%ls)",
                        L"ModHub v%ls 就緒 · 已載入 %zu 款遊戲 (%ls)",
                        L"ModHub v%ls ready · %zu games (%ls)"),
                     meta.hubVersion.c_str(), games.size(),
                     meta.bundled ? Tr(L"单文件内置载荷", L"單檔內建載荷", L"Embedded")
                                  : Tr(L"开发调试模式", L"開發偵錯模式", L"Dev Stub"));
            AddLog(1, buf);
        }
        if (IsElevated()) {
            AddLog(0, Tr(L"当前运行于管理员权限会话", L"目前運行於系統管理員權限", L"Running with Administrator privileges"));
        }

        PollGames(false);
        Render();
        SetTimer(hwnd, kTimerPoll, 600, nullptr);
        StartUpdateCheck(true);
        return true;
    }

    void Shutdown() {
        shuttingDown.store(true);
        if (hwnd) {
            KillTimer(hwnd, kTimerPoll);
            RECT wr{};
            if (GetWindowRect(hwnd, &wr)) {
                cfg.winX = wr.left;
                cfg.winY = wr.top;
                SaveHubConfig(cfg);
            }
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
        if (dibBmp) { DeleteObject(dibBmp); dibBmp = nullptr; }
        if (memDc) { DeleteDC(memDc); memDc = nullptr; }
        if (hIconBig) { DestroyIcon(hIconBig); hIconBig = nullptr; }
        if (hIconSm)  { DestroyIcon(hIconSm);  hIconSm = nullptr; }
        delete fontTitle; fontTitle = nullptr;
        delete fontCard;  fontCard = nullptr;
        delete fontBody;  fontBody = nullptr;
        delete fontSmall; fontSmall = nullptr;
        delete fontTiny;  fontTiny = nullptr;
        delete ff;        ff = nullptr;
        if (gdiplusToken) { GdiplusShutdown(gdiplusToken); gdiplusToken = 0; }
    }

    void PollGames(bool allowAutoWatch) {
        ULONGLONG now = GetTickCount64();
        std::vector<size_t> toAutoInject;
        bool changed = false;

        {
            std::lock_guard<std::mutex> lk(mu);
            for (size_t i = 0; i < games.size(); ++i) {
                DWORD pid = FindGamePid(games[i].exeName.c_str());
                bool inj = (pid != 0) && IsModInjected(games[i]);
                bool winOk = (pid != 0) && IsGameWindowReady(pid, games[i]);
                auto& st = states[i];

                if (pid != st.pid || inj != st.injected || winOk != st.windowReady) changed = true;

                // Detect manual in-game END unload while process still alive
                if (st.injected && !inj && pid != 0 && !st.busy) {
                    st.suppressedAutoPid = pid;
                }
                if (pid == 0) {
                    st.suppressedAutoPid = 0;
                    st.windowReadyTick = 0;
                } else if (pid != st.lastSeenPid) {
                    st.lastSeenPid = pid;
                    st.suppressedAutoPid = 0;
                    st.windowReadyTick = winOk ? now : 0;
                } else if (winOk && st.windowReadyTick == 0) {
                    st.windowReadyTick = now;
                }

                st.pid = pid;
                st.injected = inj;
                st.windowReady = winOk;

                if (allowAutoWatch && cfg.autoWatch && !st.busy && pid != 0 && !inj &&
                    winOk && st.suppressedAutoPid != pid &&
                    st.windowReadyTick != 0 && (now - st.windowReadyTick >= 2500)) {
                    st.busy = true;
                    toAutoInject.push_back(i);
                }
            }
        }

        for (size_t idx : toAutoInject) {
            StartInjectWorker(idx, true);
        }
        if (changed && hwnd) Render();
    }

    void StartInjectWorker(size_t idx, bool fromAutoWatch) {
        if (idx >= games.size()) return;
        GameEntry g = games[idx];
        {
            std::lock_guard<std::mutex> lk(mu);
            if (!fromAutoWatch) {
                if (states[idx].busy) return;
                states[idx].busy = true;
            }
            states[idx].suppressedAutoPid = 0;
        }
        if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);

        std::thread([this, idx, g, fromAutoWatch]() {
            DWORD pid = FindGamePid(g.exeName.c_str());
            if (!pid) {
                AddLog(2, g.DisplayName(cfg.uiLang) + L": " +
                          Tr(L"未检测到运行中的游戏进程", L"未偵測到運行中的遊戲進程", L"Game process not running"));
                std::lock_guard<std::mutex> lk(mu);
                states[idx].busy = false;
                if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);
                return;
            }

            if (IsModInjected(g)) {
                AddLog(0, g.DisplayName(cfg.uiLang) + L": " +
                          Tr(L"检测到旧实例，正在精准卸载热重载...", L"偵測到舊實例，正在精準卸載熱重載...", L"Existing mod detected, unloading for hot-reload..."));
                bool usedEv = false;
                UnloadMod(g, usedEv);
            }

            std::wstring dllPath, errMsg;
            if (!ExtractGameDll(g, EnsureTempDir(), dllPath, errMsg)) {
                AddLog(3, g.DisplayName(cfg.uiLang) + L": " + errMsg);
                std::lock_guard<std::mutex> lk(mu);
                states[idx].busy = false;
                if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);
                return;
            }

            DWORD injErr = 0;
            uint64_t hmod = 0;
            int rc = InjectDll(pid, dllPath.c_str(), &injErr, &hmod);
            if (rc == 1) {
                wchar_t msg[256]{};
                swprintf(msg, 256,
                         Tr(L"%ls 注入成功 (PID=%lu) · 进游戏按 INSERT 开关菜单",
                            L"%ls 注入成功 (PID=%lu) · 進遊戲按 INSERT 開關選單",
                            L"%ls injected (PID=%lu) · Press INSERT in-game"),
                         g.DisplayName(cfg.uiLang).c_str(), (unsigned long)pid);
                AddLog(1, msg);
            } else if (rc < 0) {
                elevationSuggested.store(true);
                wchar_t msg[256]{};
                swprintf(msg, 256,
                         Tr(L"%ls 注入权限不足 (err=%lu)，请点击右侧「管理员权限重启」",
                            L"%ls 注入權限不足 (err=%lu)，請點擊右側「管理員權限重啟」",
                            L"%ls access denied (err=%lu), click 'Restart as Admin'"),
                         g.DisplayName(cfg.uiLang).c_str(), (unsigned long)injErr);
                AddLog(3, msg);
                if (fromAutoWatch) {
                    std::lock_guard<std::mutex> lk(mu);
                    states[idx].suppressedAutoPid = pid;
                }
            } else {
                wchar_t msg[256]{};
                swprintf(msg, 256,
                         Tr(L"%ls 注入失败 (err=%lu)", L"%ls 注入失敗 (err=%lu)", L"%ls injection failed (err=%lu)"),
                         g.DisplayName(cfg.uiLang).c_str(), (unsigned long)injErr);
                AddLog(3, msg);
                if (fromAutoWatch) {
                    std::lock_guard<std::mutex> lk(mu);
                    states[idx].suppressedAutoPid = pid;
                }
            }

            {
                std::lock_guard<std::mutex> lk(mu);
                states[idx].busy = false;
                states[idx].pid = FindGamePid(g.exeName.c_str());
                states[idx].injected = (states[idx].pid != 0) && IsModInjected(g);
            }
            if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);
        }).detach();
    }

    void StartUnloadWorker(size_t idx) {
        if (idx >= games.size()) return;
        GameEntry g = games[idx];
        DWORD curPid = 0;
        {
            std::lock_guard<std::mutex> lk(mu);
            if (states[idx].busy) return;
            states[idx].busy = true;
            curPid = states[idx].pid;
            states[idx].suppressedAutoPid = curPid;
        }
        if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);

        std::thread([this, idx, g]() {
            bool usedEv = false;
            bool ok = UnloadMod(g, usedEv);
            if (ok) {
                wchar_t msg[256]{};
                swprintf(msg, 256,
                         Tr(L"%ls 已安全卸载 (%ls)", L"%ls 已安全卸載 (%ls)", L"%ls safely unloaded (%ls)"),
                         g.DisplayName(cfg.uiLang).c_str(),
                         usedEv ? L"Event" : L"END");
                AddLog(1, msg);
            } else {
                AddLog(2, g.DisplayName(cfg.uiLang) + L": " +
                          Tr(L"卸载等待超时，请在游戏内按 END 确认", L"卸載等待逾時，請在遊戲內按 END 確認", L"Unload timed out; press END in-game"));
            }
            {
                std::lock_guard<std::mutex> lk(mu);
                states[idx].busy = false;
                states[idx].pid = FindGamePid(g.exeName.c_str());
                states[idx].injected = (states[idx].pid != 0) && IsModInjected(g);
            }
            if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);
        }).detach();
    }

    void StartLaunchAndWaitWorker(size_t idx, const std::wstring& exePath) {
        if (idx >= games.size()) return;
        GameEntry g = games[idx];
        {
            std::lock_guard<std::mutex> lk(mu);
            if (states[idx].busy) return;
            states[idx].busy = true;
        }
        if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);

        std::thread([this, idx, g, exePath]() {
            DWORD err = 0;
            if (!LaunchGameExe(g, exePath, &err)) {
                wchar_t msg[256]{};
                swprintf(msg, 256,
                         Tr(L"启动 %ls 失败 (err=%lu)", L"啟動 %ls 失敗 (err=%lu)", L"Failed to launch %ls (err=%lu)"),
                         g.DisplayName(cfg.uiLang).c_str(), (unsigned long)err);
                AddLog(3, msg);
                std::lock_guard<std::mutex> lk(mu);
                states[idx].busy = false;
                if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);
                return;
            }
            AddLog(0, g.DisplayName(cfg.uiLang) + L": " +
                      Tr(L"已启动游戏，等待主窗口就绪后自动注入...", L"已啟動遊戲，等待主視窗就緒後自動注入...", L"Launched game, waiting for window to inject..."));

            DWORD pid = 0;
            for (int i = 0; i < 120 && !shuttingDown.load() && !pid; ++i) {
                Sleep(500);
                pid = FindGamePid(g.exeName.c_str());
            }
            if (pid) {
                for (int i = 0; i < 60 && !shuttingDown.load() && !IsGameWindowReady(pid, g); ++i) Sleep(400);
                Sleep(2500);
            }
            if (shuttingDown.load()) return;

            {
                std::lock_guard<std::mutex> lk(mu);
                states[idx].busy = false;
            }
            if (pid) StartInjectWorker(idx, false);
            else {
                AddLog(2, g.DisplayName(cfg.uiLang) + L": " +
                          Tr(L"等待游戏进程超时", L"等待遊戲進程逾時", L"Timed out waiting for game process"));
                if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);
            }
        }).detach();
    }

    void HandleAction(int act) {
        if (act == 1) { PostMessageW(hwnd, WM_CLOSE, 0, 0); return; }
        if (act == 2) { ShowWindow(hwnd, SW_MINIMIZE); return; }
        if (act >= 3 && act <= 5) {
            cfg.uiLang = act - 3;
            SaveHubConfig(cfg);
            Render();
            return;
        }
        if (act == 10) { // Smart inject all running games
            bool anyFound = false;
            for (size_t i = 0; i < games.size(); ++i) {
                DWORD pid = FindGamePid(games[i].exeName.c_str());
                if (pid) {
                    anyFound = true;
                    StartInjectWorker(i, false);
                }
            }
            if (!anyFound) {
                AddLog(2, Tr(L"当前没有受支持的游戏在运行，请先启动游戏或开启「后台自动守候」",
                             L"目前沒有受支援的遊戲在運行，請先啟動遊戲或開啟「背景自動守候」",
                             L"No supported game is running; launch a game or enable Auto-Watch"));
            }
            return;
        }
        if (act == 11) { // Toggle Auto-Watch
            cfg.autoWatch = !cfg.autoWatch;
            SaveHubConfig(cfg);
            AddLog(0, cfg.autoWatch
                      ? Tr(L"已开启后台自动守候：检测到游戏启动后自动注入",
                           L"已開啟背景自動守候：偵測到遊戲啟動後自動注入",
                           L"Auto-Watch enabled: will auto-inject when a game launches")
                      : Tr(L"已关闭后台自动守候", L"已關閉背景自動守候", L"Auto-Watch disabled"));
            Render();
            return;
        }
        if (act == 12) { // Unload all
            bool anyInj = false;
            for (size_t i = 0; i < games.size(); ++i) {
                if (IsModInjected(games[i])) {
                    anyInj = true;
                    StartUnloadWorker(i);
                }
            }
            if (!anyInj) AddLog(0, Tr(L"当前没有已注入的修改器", L"目前沒有已注入的修改器", L"No active mods to unload"));
            return;
        }
        if (act == 13) { // Clear logs
            { std::lock_guard<std::mutex> lk(mu); logs.clear(); }
            Render();
            return;
        }
        if (act == 14) { // Restart elevated
            PostMessageW(hwnd, WM_APP_ELEVATE, 0, 0);
            return;
        }
        if (act == 15) { // Check / apply update
            int st = kUpdIdle;
            { std::lock_guard<std::mutex> lk(mu); st = updateState; }
            if (st == kUpdAvailable) PromptAndStartUpdate();
            else if (st != kUpdChecking && st != kUpdDownloading) StartUpdateCheck(false);
            return;
        }

        if (act >= 100 && act < 200) {
            size_t idx = (size_t)(act - 100);
            if (idx >= games.size()) return;
            DWORD pid = FindGamePid(games[idx].exeName.c_str());
            if (pid) {
                StartInjectWorker(idx, false);
            } else {
                std::wstring p;
                { std::lock_guard<std::mutex> lk(mu); p = states[idx].customExePath; }
                if (p.empty() || GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) {
                    if (BrowseForGameExe(hwnd, games[idx], p)) {
                        {
                            std::lock_guard<std::mutex> lk(mu);
                            states[idx].customExePath = p;
                        }
                        cfg.gamePaths[games[idx].id] = p;
                        SaveHubConfig(cfg);
                        StartLaunchAndWaitWorker(idx, p);
                    }
                } else {
                    StartLaunchAndWaitWorker(idx, p);
                }
            }
            return;
        }
        if (act >= 200 && act < 300) {
            StartUnloadWorker((size_t)(act - 200));
            return;
        }
        if (act >= 300 && act < 400) {
            size_t idx = (size_t)(act - 300);
            if (idx < games.size()) {
                OpenConfigFolder(games[idx]);
                AddLog(0, games[idx].DisplayName(cfg.uiLang) + L": " +
                          Tr(L"已打开独立配置目录", L"已開啟獨立設定目錄", L"Opened config folder"));
            }
            return;
        }
        if (act >= 400 && act < 500) {
            size_t idx = (size_t)(act - 400);
            if (idx < games.size()) {
                std::wstring p;
                { std::lock_guard<std::mutex> lk(mu); p = states[idx].customExePath; }
                if (BrowseForGameExe(hwnd, games[idx], p)) {
                    { std::lock_guard<std::mutex> lk(mu); states[idx].customExePath = p; }
                    cfg.gamePaths[games[idx].id] = p;
                    SaveHubConfig(cfg);
                    AddLog(1, games[idx].DisplayName(cfg.uiLang) + L": " +
                              Tr(L"已保存游戏启动路径", L"已儲存遊戲啟動路徑", L"Saved game executable path"));
                    Render();
                }
            }
            return;
        }
    }

    // ---- Drawing Helpers ----
    static void AddRoundRect(GraphicsPath& path, float x, float y, float w, float h, float r) {
        float d = r * 2.f;
        if (d > w) d = w;
        if (d > h) d = h;
        path.AddArc(x, y, d, d, 180.f, 90.f);
        path.AddArc(x + w - d, y, d, d, 270.f, 90.f);
        path.AddArc(x + w - d, y + h - d, d, d, 0.f, 90.f);
        path.AddArc(x, y + h - d, d, d, 90.f, 90.f);
        path.CloseFigure();
    }

    static void FillRound(Graphics& g, float x, float y, float w, float h, float r, Color c) {
        GraphicsPath p; AddRoundRect(p, x, y, w, h, r);
        SolidBrush b(c);
        g.FillPath(&b, &p);
    }

    static void DrawRound(Graphics& g, float x, float y, float w, float h, float r, Color c, float penW = 1.f) {
        GraphicsPath p; AddRoundRect(p, x, y, w, h, r);
        Pen pen(c, penW);
        g.DrawPath(&pen, &p);
    }

    static void DrawTextBox(Graphics& g, const wchar_t* text, RectF rc, Color c, Font* f,
                            StringAlignment hAlign = StringAlignmentNear,
                            StringAlignment vAlign = StringAlignmentCenter,
                            bool wrap = false) {
        SolidBrush b(c);
        StringFormat sf;
        sf.SetAlignment(hAlign);
        sf.SetLineAlignment(vAlign);
        if (!wrap) {
            sf.SetFormatFlags(StringFormatFlagsNoWrap);
            sf.SetTrimming(StringTrimmingEllipsisCharacter);
        } else {
            sf.SetTrimming(StringTrimmingEllipsisWord);
        }
        g.DrawString(text, -1, f, rc, &sf, &b);
    }

    void DrawButton(Graphics& g, float x, float y, float w, float h, const wchar_t* label,
                    int action, bool enabled, Color baseFill, Color hoverFill, Color borderCol,
                    Color textCol = Color(255, 255, 255, 255), Font* f = nullptr) {
        if (!f) f = fontBody;
        hits.push_back(HitRect{ RectF(x, y, w, h), action, enabled });
        bool hov = enabled && (hoverAction == action);
        bool prs = enabled && (pressAction == action);

        Color fill = !enabled ? Color(255, 36, 38, 44) : (prs ? Color(255, 110, 82, 225) : (hov ? hoverFill : baseFill));
        Color brd  = !enabled ? Color(90, 95, 102, 120) : (hov ? Color(220, 175, 160, 255) : borderCol);
        Color txt  = !enabled ? Color(255, 132, 136, 148) : textCol;

        FillRound(g, x, y, w, h, 8.f, fill);
        DrawRound(g, x, y, w, h, 8.f, brd, hov ? 1.4f : 1.0f);
        DrawTextBox(g, label, RectF(x + 4.f, y, w - 8.f, h), txt, f, StringAlignmentCenter, StringAlignmentCenter);
    }

    void Render() {
        if (!hwnd || !dibBits) return;
        memset(dibBits, 0, (size_t)kWinW * (size_t)kWinH * 4);
        hits.clear();

        Bitmap bmp(kWinW, kWinH, kWinW * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(dibBits));
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

        const float px = (float)kShadowPad;
        const float py = (float)kShadowPad;
        const float pw = (float)kPanelW;
        const float ph = (float)kPanelH;

        // Soft outer shadow + main dark-glass frame
        FillRound(g, px - 7.f, py - 5.f, pw + 14.f, ph + 14.f, 18.f, Color(55, 0, 0, 0));
        FillRound(g, px - 4.f, py - 2.f, pw + 8.f, ph + 8.f, 15.f, Color(95, 0, 0, 0));
        FillRound(g, px, py, pw, ph, 12.f, Color(248, 18, 20, 29));

        // ---- Top Title Bar (h=60) ----
        {
            GraphicsPath topClip;
            AddRoundRect(topClip, px, py, pw, ph, 12.f);
            g.SetClip(&topClip);
            LinearGradientBrush grad(PointF(px, py), PointF(px, py + 60.f),
                                     Color(115, 139, 108, 255), Color(18, 139, 108, 255));
            g.FillRectangle(&grad, px, py, pw, 60.f);
            Pen sep(Color(85, 152, 130, 255), 1.f);
            g.DrawLine(&sep, px, py + 60.f, px + pw, py + 60.f);
            g.ResetClip();
        }

        // Accent dot + Title + Version pill
        FillRound(g, px + 20.f, py + 22.f, 10.f, 16.f, 4.f, Color(255, 139, 108, 255));
        DrawTextBox(g, Tr(L"ModHub 聚合修改器", L"ModHub 聚合修改器", L"ModHub Unified Trainer"),
                    RectF(px + 38.f, py + 8.f, 290.f, 44.f), Color(255, 255, 255, 255), fontTitle);

        // Version badge
        FillRound(g, px + 322.f, py + 17.f, 76.f, 26.f, 13.f, Color(210, 32, 36, 54));
        DrawRound(g, px + 322.f, py + 17.f, 76.f, 26.f, 13.f, Color(140, 118, 235, 255), 1.f);
        std::wstring verTxt = L"v" + meta.hubVersion;
        DrawTextBox(g, verTxt.c_str(), RectF(px + 322.f, py + 17.f, 76.f, 26.f),
                    Color(255, 118, 235, 255), fontSmall, StringAlignmentCenter, StringAlignmentCenter);

        // Mode subtitle
        wchar_t modeSub[128]{};
        swprintf(modeSub, 128,
                 Tr(L"%zu 款游戏 · %ls", L"%zu 款遊戲 · %ls", L"%zu Games · %ls"),
                 games.size(),
                 IsElevated() ? Tr(L"管理员", L"管理員", L"Admin")
                              : (meta.bundled ? Tr(L"单文件版", L"單檔版", L"Bundled")
                                              : Tr(L"调试模式", L"偵錯模式", L"Dev Stub")));
        DrawTextBox(g, modeSub, RectF(px + 406.f, py + 17.f, 134.f, 26.f),
                    Color(255, 182, 188, 214), fontTiny);

        // Update check / auto-update status pill (excluded from drag)
        {
            int uState = kUpdIdle;
            std::wstring uTag;
            uint64_t uDl = 0, uTot = 0;
            {
                std::lock_guard<std::mutex> lk(mu);
                uState = updateState;
                uTag = latestRelease.tagName;
                uDl = dlBytes;
                uTot = dlTotal;
            }
            wchar_t uLbl[64]{};
            bool uEnabled = true;
            Color uBase(200, 26, 30, 46), uHover(235, 44, 48, 72), uBrd(110, 139, 108, 255), uTxt(255, 206, 212, 238);
            if (uState == kUpdChecking) {
                swprintf(uLbl, 64, L"%ls", Tr(L"检查更新...", L"檢查更新...", L"Checking..."));
                uEnabled = false;
            } else if (uState == kUpdLatest) {
                swprintf(uLbl, 64, L"%ls", Tr(L"已是最新 ✓", L"已是最新 ✓", L"Up to Date ✓"));
                uBrd = Color(145, 56, 229, 139);
                uTxt = Color(255, 130, 245, 185);
            } else if (uState == kUpdAvailable) {
                std::wstring vShort = StripLeadingV(uTag);
                swprintf(uLbl, 64, Tr(L"更新 v%ls ↑", L"更新 v%ls ↑", L"Update v%ls ↑"), vShort.c_str());
                uBase  = Color(245, 22, 118, 86);
                uHover = Color(255, 30, 152, 110);
                uBrd   = Color(235, 80, 245, 170);
                uTxt   = Color(255, 255, 255, 255);
            } else if (uState == kUpdDownloading) {
                int pct = (uTot > 0) ? (int)std::min<uint64_t>(100, (uDl * 100ULL) / uTot) : 0;
                if (uTot > 0) swprintf(uLbl, 64, Tr(L"下载中 %d%%", L"下載中 %d%%", L"Updating %d%%"), pct);
                else swprintf(uLbl, 64, L"%ls", Tr(L"下载更新中...", L"下載更新中...", L"Downloading..."));
                uEnabled = false;
                uBase = Color(230, 56, 44, 112);
                uBrd  = Color(190, 139, 108, 255);
                uTxt  = Color(255, 228, 218, 255);
            } else if (uState == kUpdError) {
                swprintf(uLbl, 64, L"%ls", Tr(L"重试更新", L"重試更新", L"Retry Update"));
                uBrd = Color(150, 255, 188, 76);
                uTxt = Color(255, 255, 214, 130);
            } else {
                swprintf(uLbl, 64, L"%ls", Tr(L"检查更新", L"檢查更新", L"Check Update"));
            }
            DrawButton(g, px + 544.f, py + 15.f, 134.f, 30.f, uLbl, 15, uEnabled,
                       uBase, uHover, uBrd, uTxt, fontTiny);
        }

        // [ 简 | 繁 | EN ] Language segmented pill (excluded from drag)
        const float lx = px + 688.f, ly = py + 12.f, lw = 156.f, lh = 36.f;
        FillRound(g, lx, ly, lw, lh, 10.f, Color(230, 16, 18, 28));
        DrawRound(g, lx, ly, lw, lh, 10.f, Color(130, 139, 108, 255), 1.2f);
        const wchar_t* langLabels[3] = { L"简", L"繁", L"EN" };
        for (int i = 0; i < 3; ++i) {
            float bx = lx + i * 52.f;
            bool active = (cfg.uiLang == i);
            bool hov = (hoverAction == 3 + i);
            hits.push_back(HitRect{ RectF(bx, ly, 52.f, lh), 3 + i, true });
            if (active) FillRound(g, bx + 2.f, ly + 2.f, 48.f, lh - 4.f, 8.f, Color(255, 139, 108, 255));
            else if (hov) FillRound(g, bx + 2.f, ly + 2.f, 48.f, lh - 4.f, 8.f, Color(120, 62, 54, 110));
            DrawTextBox(g, langLabels[i], RectF(bx, ly, 52.f, lh),
                        active ? Color(255, 255, 255, 255) : Color(255, 196, 200, 224),
                        fontSmall, StringAlignmentCenter, StringAlignmentCenter);
        }

        // Minimize & Close buttons
        DrawButton(g, px + 862.f, py + 12.f, 38.f, 36.f, L"—", 2, true,
                   Color(180, 26, 29, 42), Color(230, 52, 56, 78), Color(100, 130, 136, 165),
                   Color(255, 225, 228, 244), fontBody);
        DrawButton(g, px + 908.f, py + 12.f, 38.f, 36.f, L"×", 1, true,
                   Color(180, 44, 24, 34), Color(240, 195, 58, 76), Color(130, 200, 82, 100),
                   Color(255, 255, 232, 236), fontCard);

        // Snapshot state for thread-safe rendering
        std::vector<GameRuntimeState> snapStates;
        std::deque<HubLogEntry> snapLogs;
        {
            std::lock_guard<std::mutex> lk(mu);
            snapStates = states;
            snapLogs = logs;
        }

        // ---- Left Column: Game Cards ----
        const float leftX = px + 18.f;
        const float leftW = 576.f;
        wchar_t secHdr[128]{};
        swprintf(secHdr, 128,
                 Tr(L"已收录游戏修改器 (%zu)", L"已收錄遊戲修改器 (%zu)", L"Supported Game Trainers (%zu)"),
                 games.size());
        DrawTextBox(g, secHdr, RectF(leftX, py + 72.f, 320.f, 26.f), Color(255, 198, 178, 255), fontBody);
        DrawTextBox(g, Tr(L"独立配置 · 精准按游戏热重载/卸载", L"獨立設定 · 精準按遊戲熱重載/卸載", L"Isolated configs · Per-game reload/unload"),
                    RectF(leftX + 260.f, py + 72.f, leftW - 260.f, 26.f), Color(255, 146, 152, 178),
                    fontTiny, StringAlignmentFar, StringAlignmentCenter);

        const float listTop = py + 104.f;
        const float listH = ph - 122.f;
        const float cardH = 192.f;
        const float cardGap = 14.f;
        float contentH = games.empty() ? 0.f : (float)games.size() * cardH + (float)(games.size() - 1) * cardGap;
        maxScrollY = std::max(0.f, contentH - listH);
        if (scrollY > maxScrollY) scrollY = maxScrollY;
        if (scrollY < 0.f) scrollY = 0.f;

        g.SetClip(RectF(leftX - 2.f, listTop - 2.f, leftW + 4.f, listH + 4.f));
        for (size_t i = 0; i < games.size(); ++i) {
            const auto& gm = games[i];
            const auto& st = snapStates[i];
            float cy = listTop + (float)i * (cardH + cardGap) - scrollY;
            if (cy + cardH < listTop - 10.f || cy > listTop + listH + 10.f) continue;

            Color cardBorder = st.injected ? Color(165, 56, 229, 139)
                             : (st.pid != 0 ? Color(160, 118, 235, 255) : Color(65, 152, 130, 255));
            FillRound(g, leftX, cy, leftW, cardH, 10.f, Color(255, 24, 27, 38));
            DrawRound(g, leftX, cy, leftW, cardH, 10.f, cardBorder, (st.injected || st.pid != 0) ? 1.5f : 1.0f);

            // Row 1: Game Name + Engine badge + Version + Live Status pill
            DrawTextBox(g, gm.DisplayName(cfg.uiLang).c_str(),
                        RectF(leftX + 16.f, cy + 12.f, 230.f, 28.f),
                        Color(255, 255, 255, 255), fontCard);

            // Engine pill
            float ex = leftX + 216.f;
            float ew = (gm.engine.size() > 6) ? 98.f : 52.f;
            FillRound(g, ex, cy + 15.f, ew, 22.f, 6.f, Color(230, 42, 36, 72));
            DrawRound(g, ex, cy + 15.f, ew, 22.f, 6.f, Color(150, 139, 108, 255), 1.f);
            DrawTextBox(g, gm.engine.c_str(), RectF(ex, cy + 15.f, ew, 22.f),
                        Color(255, 210, 196, 255), fontTiny, StringAlignmentCenter, StringAlignmentCenter);

            // Version text
            DrawTextBox(g, gm.version.c_str(),
                        RectF(ex + ew + 8.f, cy + 15.f, 130.f, 22.f),
                        Color(255, 118, 235, 255), fontTiny);

            // Live status pill (top-right)
            const float spw = 152.f;
            const float spx = leftX + leftW - spw - 14.f;
            Color dotCol, pillFill, pillTxt;
            wchar_t stText[64]{};
            if (st.busy) {
                dotCol = Color(255, 170, 135, 255);
                pillFill = Color(220, 42, 34, 70);
                pillTxt = Color(255, 216, 198, 255);
                swprintf(stText, 64, L"%ls", Tr(L"处理中...", L"處理中...", L"Working..."));
            } else if (st.injected) {
                dotCol = Color(255, 56, 229, 139);
                pillFill = Color(220, 18, 46, 36);
                pillTxt = Color(255, 110, 245, 175);
                swprintf(stText, 64, Tr(L"已注入 · %lu", L"已注入 · %lu", L"Active · %lu"), (unsigned long)st.pid);
            } else if (st.pid != 0) {
                dotCol = Color(255, 118, 235, 255);
                pillFill = Color(220, 18, 42, 54);
                pillTxt = Color(255, 135, 238, 255);
                swprintf(stText, 64, Tr(L"运行中 · %lu", L"運行中 · %lu", L"Running · %lu"), (unsigned long)st.pid);
            } else {
                dotCol = Color(255, 128, 134, 152);
                pillFill = Color(210, 32, 35, 46);
                pillTxt = Color(255, 152, 158, 178);
                swprintf(stText, 64, L"%ls", Tr(L"未运行", L"未運行", L"Not Running"));
            }
            FillRound(g, spx, cy + 13.f, spw, 26.f, 13.f, pillFill);
            DrawRound(g, spx, cy + 13.f, spw, 26.f, 13.f, dotCol, 1.f);
            SolidBrush dotBr(dotCol);
            g.FillEllipse(&dotBr, spx + 10.f, cy + 21.f, 10.f, 10.f);
            DrawTextBox(g, stText, RectF(spx + 24.f, cy + 13.f, spw - 30.f, 26.f), pillTxt, fontTiny);

            // Row 2: Process name + Payload size
            wchar_t subInfo[256]{};
            std::wstring szTxt = gm.payloadSize > 0 ? FormatSizeBytes(gm.payloadSize) : Tr(L"外部DLL", L"外部DLL", L"External DLL");
            swprintf(subInfo, 256, L"%ls  ·  %ls (%ls)", gm.exeName.c_str(), gm.modName.c_str(), szTxt.c_str());
            DrawTextBox(g, subInfo, RectF(leftX + 16.f, cy + 46.f, leftW - 32.f, 22.f),
                        Color(255, 154, 160, 188), fontTiny);

            // Row 3: Feature tags (2 lines max, wrapped)
            FillRound(g, leftX + 16.f, cy + 72.f, leftW - 32.f, 48.f, 7.f, Color(200, 16, 18, 27));
            DrawTextBox(g, gm.DisplayTags(cfg.uiLang).c_str(),
                        RectF(leftX + 26.f, cy + 76.f, leftW - 52.f, 40.f),
                        Color(255, 224, 228, 246), fontSmall,
                        StringAlignmentNear, StringAlignmentCenter, true);

            // Row 4: Action buttons
            const float by = cy + 134.f;
            const float bh = 40.f;
            bool hasPath = !st.customExePath.empty() && GetFileAttributesW(st.customExePath.c_str()) != INVALID_FILE_ATTRIBUTES;

            const wchar_t* priLabel = nullptr;
            Color priBase, priHover, priBorder;
            if (st.injected) {
                priLabel = Tr(L"热重载修改器", L"熱重載修改器", L"Hot Reload");
                priBase = Color(255, 32, 118, 148);
                priHover = Color(255, 42, 145, 180);
                priBorder = Color(200, 118, 235, 255);
            } else if (st.pid != 0) {
                priLabel = Tr(L"一键注入", L"一鍵注入", L"Inject Now");
                priBase = Color(255, 122, 92, 238);
                priHover = Color(255, 144, 114, 255);
                priBorder = Color(220, 186, 166, 255);
            } else if (hasPath) {
                priLabel = Tr(L"启动并注入", L"啟動並注入", L"Launch & Inject");
                priBase = Color(255, 58, 48, 108);
                priHover = Color(255, 78, 66, 142);
                priBorder = Color(150, 139, 108, 255);
            } else {
                priLabel = Tr(L"选路径并启动", L"選路徑並啟動", L"Locate & Launch");
                priBase = Color(255, 44, 40, 74);
                priHover = Color(255, 62, 56, 104);
                priBorder = Color(130, 139, 108, 255);
            }

            DrawButton(g, leftX + 16.f, by, 156.f, bh, priLabel, 100 + (int)i, !st.busy,
                       priBase, priHover, priBorder);

            DrawButton(g, leftX + 182.f, by, 104.f, bh,
                       Tr(L"安全卸载", L"安全卸載", L"Unload"), 200 + (int)i, st.injected && !st.busy,
                       Color(255, 104, 38, 52), Color(255, 140, 48, 66), Color(180, 235, 105, 125));

            DrawButton(g, leftX + 296.f, by, 114.f, bh,
                       Tr(L"配置目录", L"設定目錄", L"Config Dir"), 300 + (int)i, true,
                       Color(255, 34, 38, 54), Color(255, 48, 54, 76), Color(110, 130, 140, 175));

            DrawButton(g, leftX + 420.f, by, 140.f, bh,
                       hasPath ? Tr(L"修改路径 ✓", L"修改路徑 ✓", L"Path Set ✓")
                               : Tr(L"设置游戏路径", L"設定遊戲路徑", L"Set Game Path"),
                       400 + (int)i, true,
                       Color(255, 34, 38, 54), Color(255, 48, 54, 76),
                       hasPath ? Color(140, 56, 229, 139) : Color(110, 130, 140, 175),
                       hasPath ? Color(255, 145, 245, 190) : Color(255, 226, 228, 244));
        }
        g.ResetClip();

        // Scrollbar if >2 games overflow
        if (maxScrollY > 0.f) {
            float sbH = std::max(36.f, listH * (listH / (listH + maxScrollY)));
            float sbY = listTop + (listH - sbH) * (scrollY / maxScrollY);
            FillRound(g, leftX + leftW + 4.f, sbY, 4.f, sbH, 2.f, Color(160, 139, 108, 255));
        }

        // ---- Right Column: Global Controls, Hotkeys, Live Logs ----
        const float rx = px + 610.f;
        const float rw = 332.f;

        // Card 1: Global Control (y = py + 74, h = 212)
        float c1y = py + 74.f;
        float c1h = elevationSuggested.load() && !IsElevated() ? 242.f : 204.f;
        FillRound(g, rx, c1y, rw, c1h, 10.f, Color(255, 24, 27, 38));
        DrawRound(g, rx, c1y, rw, c1h, 10.f, Color(75, 152, 130, 255), 1.f);
        DrawTextBox(g, Tr(L"快捷总控", L"快捷總控", L"Quick Actions"),
                    RectF(rx + 16.f, c1y + 10.f, rw - 32.f, 24.f), Color(255, 198, 178, 255), fontBody);

        DrawButton(g, rx + 16.f, c1y + 42.f, rw - 32.f, 42.f,
                   Tr(L"智能一键注入运行中游戏", L"智慧一鍵注入運行中遊戲", L"Smart Inject Running Game"),
                   10, true,
                   Color(255, 128, 96, 246), Color(255, 150, 120, 255), Color(230, 192, 175, 255));

        // Auto-watch toggle row
        {
            float ty = c1y + 96.f;
            float th = 40.f;
            hits.push_back(HitRect{ RectF(rx + 16.f, ty, rw - 32.f, th), 11, true });
            bool hov = (hoverAction == 11);
            FillRound(g, rx + 16.f, ty, rw - 32.f, th, 8.f, hov ? Color(255, 34, 38, 54) : Color(255, 20, 22, 32));
            DrawRound(g, rx + 16.f, ty, rw - 32.f, th, 8.f,
                      cfg.autoWatch ? Color(170, 139, 108, 255) : Color(70, 120, 126, 150), 1.f);
            DrawTextBox(g, Tr(L"后台自动守候注入", L"背景自動守候注入", L"Auto-Watch & Inject"),
                        RectF(rx + 28.f, ty, rw - 110.f, th), Color(255, 236, 238, 252), fontSmall);

            // Pill switch
            float sx = rx + rw - 72.f, sy = ty + 8.f;
            FillRound(g, sx, sy, 44.f, 24.f, 12.f, cfg.autoWatch ? Color(255, 139, 108, 255) : Color(255, 58, 62, 78));
            SolidBrush knob(Color(255, 255, 255, 255));
            g.FillEllipse(&knob, cfg.autoWatch ? sx + 23.f : sx + 3.f, sy + 3.f, 18.f, 18.f);
        }

        bool anyInjected = false;
        for (const auto& st : snapStates) if (st.injected) anyInjected = true;
        DrawButton(g, rx + 16.f, c1y + 148.f, rw - 32.f, 40.f,
                   Tr(L"全部安全卸载", L"全部安全卸載", L"Unload All Active Mods"),
                   12, anyInjected,
                   Color(255, 102, 38, 52), Color(255, 138, 48, 66), Color(180, 235, 105, 125));

        if (elevationSuggested.load() && !IsElevated()) {
            DrawButton(g, rx + 16.f, c1y + 196.f, rw - 32.f, 34.f,
                       Tr(L"以管理员权限重启 (修复 err=5)", L"以管理員權限重啟 (修復 err=5)", L"Restart as Admin (Fix err=5)"),
                       14, true,
                       Color(255, 120, 78, 24), Color(255, 154, 100, 32), Color(210, 255, 188, 76),
                       Color(255, 255, 240, 210), fontSmall);
        }

        // Card 2: Hotkeys & Notes
        float c2y = c1y + c1h + 12.f;
        float c2h = 98.f;
        FillRound(g, rx, c2y, rw, c2h, 10.f, Color(255, 24, 27, 38));
        DrawRound(g, rx, c2y, rw, c2h, 10.f, Color(65, 152, 130, 255), 1.f);
        DrawTextBox(g, Tr(L"游戏内快捷键", L"遊戲內快捷鍵", L"In-Game Hotkeys"),
                    RectF(rx + 16.f, c2y + 8.f, rw - 32.f, 22.f), Color(255, 198, 178, 255), fontSmall);
        DrawTextBox(g, Tr(L"INSERT   显示 / 隐藏修改器菜单", L"INSERT   顯示 / 隱藏修改器選單", L"INSERT   Toggle In-Game Menu"),
                    RectF(rx + 16.f, c2y + 34.f, rw - 32.f, 20.f), Color(255, 230, 234, 250), fontTiny);
        DrawTextBox(g, Tr(L"END      安全卸载并还原全部游戏修改", L"END      安全卸載並還原全部遊戲修改", L"END      Safe Unload & Restore All"),
                    RectF(rx + 16.f, c2y + 54.f, rw - 32.f, 20.f), Color(255, 230, 234, 250), fontTiny);
        DrawTextBox(g, Tr(L"各游戏配置独立保存在 LocalAppData", L"各遊戲設定獨立保存在 LocalAppData", L"Per-game config.ini kept isolated"),
                    RectF(rx + 16.f, c2y + 74.f, rw - 32.f, 18.f), Color(255, 148, 156, 182), fontTiny);

        // Card 3: Live Logs
        float c3y = c2y + c2h + 12.f;
        float c3h = (py + ph - 16.f) - c3y;
        FillRound(g, rx, c3y, rw, c3h, 10.f, Color(255, 24, 27, 38));
        DrawRound(g, rx, c3y, rw, c3h, 10.f, Color(65, 152, 130, 255), 1.f);
        DrawTextBox(g, Tr(L"实时运行日志", L"即時運行日誌", L"Activity Log"),
                    RectF(rx + 16.f, c3y + 8.f, 200.f, 22.f), Color(255, 198, 178, 255), fontSmall);
        DrawButton(g, rx + rw - 68.f, c3y + 6.f, 54.f, 24.f,
                   Tr(L"清空", L"清空", L"Clear"), 13, !snapLogs.empty(),
                   Color(255, 34, 38, 52), Color(255, 50, 56, 76), Color(95, 130, 140, 170),
                   Color(255, 210, 214, 232), fontTiny);

        float boxY = c3y + 34.f;
        float boxH = c3h - 44.f;
        FillRound(g, rx + 12.f, boxY, rw - 24.f, boxH, 7.f, Color(255, 16, 18, 27));
        g.SetClip(RectF(rx + 14.f, boxY + 4.f, rw - 28.f, boxH - 8.f));
        float lyPos = boxY + 6.f;
        const float logTextW = rw - 36.f;
        StringFormat logSf;
        logSf.SetAlignment(StringAlignmentNear);
        logSf.SetLineAlignment(StringAlignmentNear);
        logSf.SetTrimming(StringTrimmingEllipsisCharacter);
        for (size_t i = 0; i < snapLogs.size() && lyPos + 16.f <= boxY + boxH - 4.f; ++i) {
            const auto& lg = snapLogs[i];
            Color lc = (lg.level == 1) ? Color(255, 108, 240, 172)
                     : (lg.level == 2) ? Color(255, 255, 198, 96)
                     : (lg.level == 3) ? Color(255, 255, 118, 132)
                                       : Color(255, 188, 196, 222);
            std::wstring line = L"[" + lg.timeStr + L"] " + lg.text;
            RectF bound{};
            g.MeasureString(line.c_str(), -1, fontTiny, RectF(0.f, 0.f, logTextW, 40.f), &logSf, &bound);
            float rowH = std::max(18.f, std::min(36.f, std::ceil(bound.Height) + 2.f));
            if (lyPos + rowH > boxY + boxH - 2.f) break;
            SolidBrush lb(lc);
            g.DrawString(line.c_str(), -1, fontTiny, RectF(rx + 18.f, lyPos, logTextW, rowH), &logSf, &lb);
            lyPos += rowH + 4.f;
        }
        g.ResetClip();

        // Outer luminous border
        DrawRound(g, px, py, pw, ph, 12.f, Color(165, 152, 130, 255), 1.5f);

        // Present layered window
        POINT ptSrc{ 0, 0 };
        SIZE szWin{ kWinW, kWinH };
        BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        HDC screenDc = GetDC(nullptr);
        UpdateLayeredWindow(hwnd, screenDc, nullptr, &szWin, memDc, &ptSrc, 0, &bf, ULW_ALPHA);
        ReleaseDC(nullptr, screenDc);
    }

    int HitTestAction(int x, int y) const {
        for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
            if (x >= it->r.X && x <= it->r.X + it->r.Width &&
                y >= it->r.Y && y <= it->r.Y + it->r.Height) {
                return it->enabled ? it->action : 0;
            }
        }
        return 0;
    }

    bool IsTitleDragZone(int x, int y) const {
        if (x < kShadowPad || x > kShadowPad + kPanelW) return false;
        if (y < kShadowPad || y > kShadowPad + 60) return false;
        // Explicitly exclude update pill, language pill & window buttons
        if (x >= kShadowPad + 540) return false;
        return true;
    }

    void StartUpdateCheck(bool isAuto) {
        {
            std::lock_guard<std::mutex> lk(mu);
            if (updateState == kUpdChecking || updateState == kUpdDownloading) return;
            updateState = kUpdChecking;
        }
        if (!isAuto) {
            AddLog(0, Tr(L"正在检查 GitHub 最新版本...", L"正在檢查 GitHub 最新版本...", L"Checking GitHub Releases for updates..."));
        }
        if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);

        BundleMeta metaCopy = meta;
        std::thread([this, metaCopy, isAuto]() {
            UpdateCheckResult res = CheckForHubUpdate(metaCopy);
            if (shuttingDown.load()) return;

            if (!res.ok) {
                {
                    std::lock_guard<std::mutex> lk(mu);
                    updateState = res.notFound404 ? kUpdIdle : kUpdError;
                }
                if (!isAuto || !res.notFound404) {
                    if (res.notFound404) {
                        AddLog(0, Tr(L"仓库尚未发布 Release，跳过自动更新检查",
                                     L"倉庫尚未發佈 Release，略過自動更新檢查",
                                     L"No GitHub Release published yet"));
                    } else {
                        AddLog(2, std::wstring(Tr(L"检查更新失败: ", L"檢查更新失敗: ", L"Update check failed: ")) + res.errorMsg);
                    }
                }
                if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);
                return;
            }

            if (res.hasUpdate) {
                bool shouldPrompt = false;
                {
                    std::lock_guard<std::mutex> lk(mu);
                    latestRelease = res.info;
                    updateState = kUpdAvailable;
                    if (isAuto && !autoUpdatePrompted) {
                        autoUpdatePrompted = true;
                        shouldPrompt = true;
                    } else if (!isAuto) {
                        shouldPrompt = true;
                    }
                }
                wchar_t msg[256]{};
                swprintf(msg, 256,
                         Tr(L"发现新版本 %ls (当前 v%ls · 来源 %ls)",
                            L"發現新版本 %ls (目前 v%ls · 來源 %ls)",
                            L"New version %ls available (current v%ls · via %ls)"),
                         res.info.tagName.c_str(), metaCopy.hubVersion.c_str(), res.info.sourceLabel.c_str());
                AddLog(1, msg);
                if (hwnd) {
                    PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);
                    if (shouldPrompt) PostMessageW(hwnd, WM_APP_UPDATE_FOUND, 0, 0);
                }
            } else {
                {
                    std::lock_guard<std::mutex> lk(mu);
                    latestRelease = res.info;
                    updateState = kUpdLatest;
                }
                if (!isAuto) {
                    wchar_t msg[160]{};
                    swprintf(msg, 160,
                             Tr(L"当前已是最新版本 v%ls (来源 %ls)",
                                L"目前已是最新版本 v%ls (來源 %ls)",
                                L"Already up to date: v%ls (via %ls)"),
                             metaCopy.hubVersion.c_str(), res.info.sourceLabel.c_str());
                    AddLog(1, msg);
                }
                if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);
            }
        }).detach();
    }

    void PromptAndStartUpdate() {
        ReleaseInfo info;
        {
            std::lock_guard<std::mutex> lk(mu);
            if (updateState != kUpdAvailable) return;
            info = latestRelease;
        }

        std::wstring notes = info.body;
        if (notes.size() > 360) notes = notes.substr(0, 360) + L"...";
        std::wstring szTxt = info.assetSize > 0 ? FormatSizeBytes(info.assetSize) : L"~3.5 MB";

        wchar_t header[512]{};
        swprintf(header, 512,
                 Tr(L"检测到 ModHub 新版本！\n\n当前版本：v%ls\n最新版本：%ls (%ls)\n\n",
                    L"偵測到 ModHub 新版本！\n\n目前版本：v%ls\n最新版本：%ls (%ls)\n\n",
                    L"A new version of ModHub is available!\n\nCurrent: v%ls\nLatest:  %ls (%ls)\n\n"),
                 meta.hubVersion.c_str(), info.tagName.c_str(), szTxt.c_str());

        std::wstring bodyMsg = header;
        if (!notes.empty()) {
            bodyMsg += Tr(L"更新内容：\n", L"更新內容：\n", L"Release Notes:\n");
            bodyMsg += notes + L"\n\n";
        }
        bodyMsg += Tr(L"是否立即自动下载更新并重启软件？",
                      L"是否立即自動下載更新並重啟軟體？",
                      L"Download update, replace current exe, and restart now?");

        int ans = MessageBoxW(hwnd, bodyMsg.c_str(),
                              Tr(L"ModHub 自动更新", L"ModHub 自動更新", L"ModHub Auto-Update"),
                              MB_YESNO | MB_ICONINFORMATION | MB_SETFOREGROUND);
        if (ans == IDYES) {
            StartUpdateDownload();
        }
    }

    void StartUpdateDownload() {
        ReleaseInfo info;
        {
            std::lock_guard<std::mutex> lk(mu);
            if (updateState == kUpdDownloading) return;
            info = latestRelease;
            updateState = kUpdDownloading;
            dlBytes = 0;
            dlTotal = info.assetSize;
        }
        AddLog(0, Tr(L"开始下载新版本 (GitHub 直连优先，自动镜像回退)...",
                     L"開始下載新版本 (GitHub 直連優先，自動鏡像回退)...",
                     L"Downloading update (GitHub direct first, mirror fallback)..."));
        if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);

        std::wstring curVer = meta.hubVersion;
        std::thread([this, info, curVer]() {
            std::wstring staged = EnsureTempDir() + L"\\ModHub_update_new.exe";
            DeleteFileW(staged.c_str());

            ULONGLONG lastUiTick = 0;
            auto onProg = [&](uint64_t got, uint64_t tot) {
                {
                    std::lock_guard<std::mutex> lk(mu);
                    dlBytes = got;
                    dlTotal = tot;
                }
                ULONGLONG now = GetTickCount64();
                if (now - lastUiTick >= 100) {
                    lastUiTick = now;
                    if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);
                }
            };

            std::wstring usedSource, err;
            bool ok = DownloadHubUpdate(info, curVer, staged, &shuttingDown, onProg, usedSource, err);
            if (shuttingDown.load()) return;

            if (!ok) {
                {
                    std::lock_guard<std::mutex> lk(mu);
                    updateState = kUpdAvailable;
                }
                AddLog(3, std::wstring(Tr(L"下载更新失败: ", L"下載更新失敗: ", L"Update download failed: ")) + err);
                if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);
                return;
            }

            {
                std::lock_guard<std::mutex> lk(mu);
                stagedUpdatePath = staged;
            }
            wchar_t msg[256]{};
            swprintf(msg, 256,
                     Tr(L"新版本 %ls 下载并校验通过 (来源 %ls)，正在替换并重启...",
                        L"新版本 %ls 下載並校驗通過 (來源 %ls)，正在替換並重啟...",
                        L"Update %ls verified (via %ls), replacing & restarting..."),
                     info.tagName.c_str(), usedSource.c_str());
            AddLog(1, msg);
            if (hwnd) PostMessageW(hwnd, WM_APP_UPDATE_APPLY, 0, 0);
        }).detach();
    }

    LRESULT HandleMsg(HWND h, UINT m, WPARAM wp, LPARAM lp) {
        switch (m) {
            case WM_TIMER:
                if (wp == kTimerPoll) PollGames(true);
                return 0;

            case WM_APP_REFRESH:
                Render();
                return 0;

            case WM_APP_ELEVATE: {
                DWORD dummy = 0;
                std::wstring extra = originExePath.empty() ? L"" : (L"--origin \"" + originExePath + L"\"");
                if (ElevateSelf(extra, false, &dummy)) {
                    PostMessageW(h, WM_CLOSE, 0, 0);
                } else {
                    AddLog(2, Tr(L"管理员权限请求已取消", L"管理員權限請求已取消", L"Admin elevation was canceled"));
                }
                return 0;
            }

            case WM_APP_UPDATE_FOUND:
                PromptAndStartUpdate();
                return 0;

            case WM_APP_UPDATE_APPLY: {
                std::wstring staged;
                {
                    std::lock_guard<std::mutex> lk(mu);
                    staged = stagedUpdatePath;
                }
                // Release single-instance mutex before launching the updated ModHub.exe
                if (singleMutexPtr && *singleMutexPtr) {
                    ReleaseMutex(*singleMutexPtr);
                    CloseHandle(*singleMutexPtr);
                    *singleMutexPtr = nullptr;
                }
                std::wstring target = originExePath.empty() ? GetSelfExePath() : originExePath;
                std::wstring err;
                if (ApplyUpdateAndRestart(staged, target, EnsureTempDir(), err)) {
                    PostMessageW(h, WM_CLOSE, 0, 0);
                } else {
                    {
                        std::lock_guard<std::mutex> lk(mu);
                        updateState = kUpdAvailable;
                    }
                    AddLog(3, std::wstring(Tr(L"应用更新失败: ", L"套用更新失敗: ", L"Failed to apply update: ")) + err);
                    Render();
                }
                return 0;
            }

            case WM_MOUSEMOVE: {
                int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
                if (dragging) {
                    POINT cur{};
                    GetCursorPos(&cur);
                    int nx = dragStartWin.x + (cur.x - dragStartCursor.x);
                    int ny = dragStartWin.y + (cur.y - dragStartCursor.y);
                    SetWindowPos(h, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                    return 0;
                }
                int act = HitTestAction(x, y);
                if (act != hoverAction) {
                    hoverAction = act;
                    Render();
                }
                return 0;
            }

            case WM_LBUTTONDOWN: {
                int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
                int act = HitTestAction(x, y);
                if (act != 0) {
                    pressAction = act;
                    SetCapture(h);
                    Render();
                } else if (IsTitleDragZone(x, y)) {
                    dragging = true;
                    GetCursorPos(&dragStartCursor);
                    RECT wr{}; GetWindowRect(h, &wr);
                    dragStartWin.x = wr.left; dragStartWin.y = wr.top;
                    SetCapture(h);
                }
                return 0;
            }

            case WM_LBUTTONUP: {
                int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
                if (dragging) {
                    dragging = false;
                    ReleaseCapture();
                    RECT wr{};
                    if (GetWindowRect(h, &wr)) {
                        cfg.winX = wr.left; cfg.winY = wr.top;
                        SaveHubConfig(cfg);
                    }
                    return 0;
                }
                if (pressAction != 0) {
                    int pa = pressAction;
                    pressAction = 0;
                    ReleaseCapture();
                    int act = HitTestAction(x, y);
                    Render();
                    if (act == pa) HandleAction(act);
                }
                return 0;
            }

            case WM_MOUSEWHEEL: {
                if (maxScrollY > 0.f) {
                    short delta = GET_WHEEL_DELTA_WPARAM(wp);
                    scrollY -= (float)delta * 0.45f;
                    scrollY = std::max(0.f, std::min(maxScrollY, scrollY));
                    Render();
                }
                return 0;
            }

            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(h, m, wp, lp);
    }

    static LRESULT CALLBACK WndProcStatic(HWND h, UINT m, WPARAM wp, LPARAM lp) {
        if (m == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        auto* self = reinterpret_cast<HubApp*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (self) return self->HandleMsg(h, m, wp, lp);
        return DefWindowProcW(h, m, wp, lp);
    }
};

} // namespace modhub
