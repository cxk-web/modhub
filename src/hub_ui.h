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
    int   action = 0; // 1=close,2=min,3=lang0,4=lang1,5=lang2, 10=smartInj,11=autoWatch,12=unloadAll,13=clearLog,14=elevate,15=update
                      // 100+idx=primary, 200+idx=unload, 300+idx=config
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

    void PersistPreferences() {
        if (!SaveHubConfig(cfg))
            AddLog(2, Tr(L"大厅设置或备份未能保存", L"大廳設定或備份未能儲存", L"Could not save preferences or backup"));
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
        // Keep a usable part of the draggable title on a real monitor.
        bool visible = false;
        if (wx >= INT_MIN + kWinW && wx <= INT_MAX - kWinW &&
            wy >= INT_MIN + kWinH && wy <= INT_MAX - kWinH) {
            RECT title{wx + kShadowPad, wy + kShadowPad, wx + kShadowPad + 540, wy + kShadowPad + 60};
            MONITORINFO info{};
            info.cbSize = sizeof(MONITORINFO);
            RECT overlap{};
            HMONITOR monitor = MonitorFromRect(&title, MONITOR_DEFAULTTONULL);
            visible = monitor && GetMonitorInfoW(monitor, &info) &&
                      IntersectRect(&overlap, &title, &info.rcWork) &&
                      overlap.right - overlap.left >= 160 && overlap.bottom - overlap.top >= 32;
        }
        if (!visible) {
            RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            wx = work.left + (std::max)(0L, (work.right - work.left - kWinW) / 2);
            wy = work.top + (std::max)(0L, (work.bottom - work.top - kWinH) / 2);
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
            if (!IsIconic(hwnd) && GetWindowRect(hwnd, &wr)) {
                cfg.winX = wr.left;
                cfg.winY = wr.top;
                PersistPreferences();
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
                DWORD pid = FindGamePid(games[i].exeName.c_str(), games[i].windowClass.c_str());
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
            DWORD pid = FindGamePid(g.exeName.c_str(), g.windowClass.c_str());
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
                states[idx].pid = FindGamePid(g.exeName.c_str(), g.windowClass.c_str());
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
                states[idx].pid = FindGamePid(g.exeName.c_str(), g.windowClass.c_str());
                states[idx].injected = (states[idx].pid != 0) && IsModInjected(g);
            }
            if (hwnd) PostMessageW(hwnd, WM_APP_REFRESH, 0, 0);
        }).detach();
    }

    void HandleAction(int act) {
        if (act == 1) { PostMessageW(hwnd, WM_CLOSE, 0, 0); return; }
        if (act == 2) { ShowWindow(hwnd, SW_MINIMIZE); return; }
        if (act >= 3 && act <= 5) {
            cfg.uiLang = act - 3;
            PersistPreferences();
            Render();
            return;
        }
        if (act == 10) { // Smart inject all running games
            bool anyFound = false;
            for (size_t i = 0; i < games.size(); ++i) {
                DWORD pid = FindGamePid(games[i].exeName.c_str(), games[i].windowClass.c_str());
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
            PersistPreferences();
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
        if (act == 16) { // Open ModHub GitHub repo
            std::wstring url = L"https://github.com/" + (meta.updateRepo.empty() ? L"cxk-web/modhub" : meta.updateRepo);
            OpenExternalUrl(url);
            return;
        }
        if (act == 17) { // Open ModHub GitHub Issues
            std::wstring url = L"https://github.com/" + (meta.updateRepo.empty() ? L"cxk-web/modhub" : meta.updateRepo) + L"/issues";
            OpenExternalUrl(url);
            return;
        }

        if (act >= 100 && act < 200) {
            size_t idx = (size_t)(act - 100);
            if (idx >= games.size()) return;
            DWORD pid = FindGamePid(games[idx].exeName.c_str(), games[idx].windowClass.c_str());
            if (pid) {
                StartInjectWorker(idx, false);
            } else {
                AddLog(2, games[idx].DisplayName(cfg.uiLang) + L": " +
                          Tr(L"游戏未运行，请先启动游戏后再注入（或开启「后台自动守候」）",
                             L"遊戲未運行，請先啟動遊戲後再注入（或開啟「背景自動守候」）",
                             L"Game is not running; launch the game first or enable Auto-Watch"));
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
            if (idx < games.size() && !games[idx].repoUrl.empty()) {
                OpenExternalUrl(games[idx].repoUrl);
                AddLog(0, games[idx].DisplayName(cfg.uiLang) + L": " +
                          Tr(L"已打开 GitHub 项目仓库", L"已開啟 GitHub 專案倉庫", L"Opened GitHub repository"));
            }
            return;
        }
        if (act >= 500 && act < 600) {
            size_t idx = (size_t)(act - 500);
            if (idx < games.size() && !games[idx].repoUrl.empty()) {
                OpenExternalUrl(games[idx].repoUrl + L"/issues");
                AddLog(0, games[idx].DisplayName(cfg.uiLang) + L": " +
                          Tr(L"已打开 GitHub 意见区 (Issues)", L"已開啟 GitHub 意見區 (Issues)", L"Opened GitHub Issues"));
            }
            return;
        }
    }

    static void OpenExternalUrl(const std::wstring& url) {
        if (url.empty()) return;
        std::thread([url]() {
            ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }).detach();
    }

    static void DrawGitHubIcon(Graphics& g, float cx, float cy, float r, Color col) {
        SolidBrush br(col);
        g.FillEllipse(&br, cx - r * 0.62f, cy - r * 0.56f, r * 1.24f, r * 0.96f);
        PointF earL[3] = { {cx - r * 0.54f, cy - r * 0.24f}, {cx - r * 0.48f, cy - r * 0.84f}, {cx - r * 0.14f, cy - r * 0.50f} };
        PointF earR[3] = { {cx + r * 0.54f, cy - r * 0.24f}, {cx + r * 0.48f, cy - r * 0.84f}, {cx + r * 0.14f, cy - r * 0.50f} };
        g.FillPolygon(&br, earL, 3);
        g.FillPolygon(&br, earR, 3);
        g.FillEllipse(&br, cx - r * 0.42f, cy + r * 0.22f, r * 0.84f, r * 0.68f);
        Pen tail(col, std::max(1.6f, r * 0.19f));
        tail.SetStartCap(LineCapRound);
        tail.SetEndCap(LineCapRound);
        g.DrawBezier(&tail, cx - r * 0.34f, cy + r * 0.58f, cx - r * 0.72f, cy + r * 0.68f,
                     cx - r * 0.78f, cy + r * 0.28f, cx - r * 0.96f, cy + r * 0.30f);
    }

    static void DrawBugIcon(Graphics& g, float cx, float cy, float r, Color col) {
        Pen pen(col, 1.45f);
        SolidBrush br(col);
        g.DrawEllipse(&pen, cx - r * 0.44f, cy - r * 0.32f, r * 0.88f, r * 0.98f);
        g.FillEllipse(&br,  cx - r * 0.28f, cy - r * 0.68f, r * 0.56f, r * 0.44f);
        g.DrawLine(&pen, cx - r * 0.16f, cy - r * 0.64f, cx - r * 0.44f, cy - r * 0.92f);
        g.DrawLine(&pen, cx + r * 0.16f, cy - r * 0.64f, cx + r * 0.44f, cy - r * 0.92f);
        g.DrawLine(&pen, cx - r * 0.44f, cy - r * 0.10f, cx - r * 0.82f, cy - r * 0.26f);
        g.DrawLine(&pen, cx + r * 0.44f, cy - r * 0.10f, cx + r * 0.82f, cy - r * 0.26f);
        g.DrawLine(&pen, cx - r * 0.46f, cy + r * 0.18f, cx - r * 0.86f, cy + r * 0.18f);
        g.DrawLine(&pen, cx + r * 0.46f, cy + r * 0.18f, cx + r * 0.86f, cy + r * 0.18f);
        g.DrawLine(&pen, cx - r * 0.40f, cy + r * 0.46f, cx - r * 0.78f, cy + r * 0.68f);
        g.DrawLine(&pen, cx + r * 0.40f, cy + r * 0.46f, cx + r * 0.78f, cy + r * 0.68f);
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
        RectF visible(x, y, w, h);
        RectF clip;
        if (g.GetVisibleClipBounds(&clip) == Ok && visible.Intersect(clip))
            hits.push_back(HitRect{ visible, action, enabled });
        bool hov = enabled && (hoverAction == action);
        bool prs = enabled && (pressAction == action);

        Color fill = !enabled ? Color(255, 30, 34, 42) : (prs ? Color(255, 68, 108, 188) : (hov ? hoverFill : baseFill));
        Color brd  = !enabled ? Color(100, 48, 54, 66) : (hov ? Color(210, 91, 141, 239) : borderCol);
        Color txt  = !enabled ? Color(255, 114, 122, 138) : textCol;

        FillRound(g, x, y, w, h, 8.f, fill);
        DrawRound(g, x, y, w, h, 8.f, brd, hov ? 1.2f : 1.0f);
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

        // Soft outer shadow + charcoal slate frame
        FillRound(g, px - 7.f, py - 5.f, pw + 14.f, ph + 14.f, 18.f, Color(48, 0, 0, 0));
        FillRound(g, px - 4.f, py - 2.f, pw + 8.f, ph + 8.f, 15.f, Color(85, 0, 0, 0));
        FillRound(g, px, py, pw, ph, 12.f, Color(250, 17, 19, 24));

        // ---- Top Title Bar (h=60, calm graphite sheen) ----
        {
            GraphicsPath topClip;
            AddRoundRect(topClip, px, py, pw, ph, 12.f);
            g.SetClip(&topClip);
            LinearGradientBrush grad(PointF(px, py), PointF(px, py + 60.f),
                                     Color(255, 26, 29, 36), Color(255, 20, 23, 29));
            g.FillRectangle(&grad, px, py, pw, 60.f);
            Pen sep(Color(180, 38, 43, 54), 1.f);
            g.DrawLine(&sep, px, py + 60.f, px + pw, py + 60.f);
            g.ResetClip();
        }

        // Accent bar + Title + Version pill
        FillRound(g, px + 20.f, py + 22.f, 8.f, 16.f, 3.5f, Color(255, 91, 141, 239));
        DrawTextBox(g, Tr(L"ModHub 聚合修改器", L"ModHub 聚合修改器", L"ModHub Unified Trainer"),
                    RectF(px + 36.f, py + 8.f, 286.f, 44.f), Color(255, 230, 234, 242), fontTitle);

        // Version badge
        FillRound(g, px + 322.f, py + 17.f, 76.f, 26.f, 13.f, Color(230, 28, 35, 48));
        DrawRound(g, px + 322.f, py + 17.f, 76.f, 26.f, 13.f, Color(150, 91, 141, 239), 1.f);
        std::wstring verTxt = L"v" + meta.hubVersion;
        DrawTextBox(g, verTxt.c_str(), RectF(px + 322.f, py + 17.f, 76.f, 26.f),
                    Color(255, 138, 184, 248), fontSmall, StringAlignmentCenter, StringAlignmentCenter);

        // Mode subtitle
        wchar_t modeSub[128]{};
        swprintf(modeSub, 128,
                 Tr(L"%zu 款游戏 · %ls", L"%zu 款遊戲 · %ls", L"%zu Games · %ls"),
                 games.size(),
                 IsElevated() ? Tr(L"管理员", L"管理員", L"Admin")
                              : (meta.bundled ? Tr(L"单文件版", L"單檔版", L"Bundled")
                                              : Tr(L"调试模式", L"偵錯模式", L"Dev Stub")));
        DrawTextBox(g, modeSub, RectF(px + 406.f, py + 17.f, 134.f, 26.f),
                    Color(255, 154, 163, 181), fontTiny);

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
            Color uBase(230, 28, 32, 40), uHover(255, 40, 46, 58), uBrd(150, 52, 60, 76), uTxt(255, 198, 206, 222);
            if (uState == kUpdChecking) {
                swprintf(uLbl, 64, L"%ls", Tr(L"检查更新...", L"檢查更新...", L"Checking..."));
                uEnabled = false;
            } else if (uState == kUpdLatest) {
                swprintf(uLbl, 64, L"%ls", Tr(L"已是最新 ✓", L"已是最新 ✓", L"Up to Date ✓"));
                uBase = Color(230, 20, 38, 32);
                uBrd  = Color(150, 76, 195, 138);
                uTxt  = Color(255, 114, 214, 166);
            } else if (uState == kUpdAvailable) {
                std::wstring vShort = StripLeadingV(uTag);
                swprintf(uLbl, 64, Tr(L"更新 v%ls ↑", L"更新 v%ls ↑", L"Update v%ls ↑"), vShort.c_str());
                uBase  = Color(245, 24, 92, 68);
                uHover = Color(255, 32, 116, 86);
                uBrd   = Color(210, 76, 195, 138);
                uTxt   = Color(255, 236, 248, 242);
            } else if (uState == kUpdDownloading) {
                int pct = (uTot > 0) ? (int)std::min<uint64_t>(100, (uDl * 100ULL) / uTot) : 0;
                if (uTot > 0) swprintf(uLbl, 64, Tr(L"下载中 %d%%", L"下載中 %d%%", L"Updating %d%%"), pct);
                else swprintf(uLbl, 64, L"%ls", Tr(L"下载更新中...", L"下載更新中...", L"Downloading..."));
                uEnabled = false;
                uBase = Color(230, 34, 46, 68);
                uBrd  = Color(180, 91, 141, 239);
                uTxt  = Color(255, 186, 210, 248);
            } else if (uState == kUpdError) {
                swprintf(uLbl, 64, L"%ls", Tr(L"重试更新", L"重試更新", L"Retry Update"));
                uBrd = Color(150, 214, 164, 86);
                uTxt = Color(255, 232, 194, 128);
            } else {
                swprintf(uLbl, 64, L"%ls", Tr(L"检查更新", L"檢查更新", L"Check Update"));
            }
            DrawButton(g, px + 544.f, py + 15.f, 134.f, 30.f, uLbl, 15, uEnabled,
                       uBase, uHover, uBrd, uTxt, fontTiny);
        }

        // [ 简 | 繁 | EN ] Language segmented pill (excluded from drag)
        const float lx = px + 688.f, ly = py + 13.f, lw = 156.f, lh = 34.f;
        FillRound(g, lx, ly, lw, lh, 9.f, Color(255, 20, 23, 30));
        DrawRound(g, lx, ly, lw, lh, 9.f, Color(150, 48, 55, 69), 1.f);
        const wchar_t* langLabels[3] = { L"简", L"繁", L"EN" };
        for (int i = 0; i < 3; ++i) {
            float bx = lx + i * 52.f;
            bool active = (cfg.uiLang == i);
            bool hov = (hoverAction == 3 + i);
            hits.push_back(HitRect{ RectF(bx, ly, 52.f, lh), 3 + i, true });
            if (active) FillRound(g, bx + 2.f, ly + 2.f, 48.f, lh - 4.f, 7.f, Color(255, 42, 54, 76));
            else if (hov) FillRound(g, bx + 2.f, ly + 2.f, 48.f, lh - 4.f, 7.f, Color(255, 32, 37, 48));
            DrawTextBox(g, langLabels[i], RectF(bx, ly, 52.f, lh),
                        active ? Color(255, 138, 184, 248) : Color(255, 154, 163, 181),
                        fontSmall, StringAlignmentCenter, StringAlignmentCenter);
        }

        // Minimize & Close buttons
        DrawButton(g, px + 862.f, py + 13.f, 38.f, 34.f, L"—", 2, true,
                   Color(220, 28, 32, 40), Color(255, 42, 48, 60), Color(140, 50, 57, 72),
                   Color(255, 206, 214, 228), fontBody);
        DrawButton(g, px + 908.f, py + 13.f, 38.f, 34.f, L"×", 1, true,
                   Color(220, 38, 25, 30), Color(240, 158, 58, 68), Color(150, 148, 72, 82),
                   Color(255, 236, 212, 216), fontCard);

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
        DrawTextBox(g, secHdr, RectF(leftX, py + 72.f, 220.f, 26.f), Color(255, 168, 179, 199), fontBody);
        // Free open-source badge pill
        FillRound(g, leftX + 224.f, py + 73.f, 152.f, 24.f, 12.f, Color(230, 20, 38, 32));
        DrawRound(g, leftX + 224.f, py + 73.f, 152.f, 24.f, 12.f, Color(150, 76, 195, 138), 1.f);
        DrawTextBox(g, Tr(L"免费开源 · 严禁倒卖", L"免費開源 · 嚴禁倒賣", L"FREE · NO RESALE"),
                    RectF(leftX + 224.f, py + 73.f, 152.f, 24.f), Color(255, 114, 214, 166), fontTiny,
                    StringAlignmentCenter, StringAlignmentCenter);
        DrawTextBox(g, Tr(L"独立配置 · 按游戏热重载/卸载", L"獨立設定 · 按遊戲熱重載/卸載", L"Isolated · Per-game reload"),
                    RectF(leftX + 380.f, py + 72.f, leftW - 380.f, 26.f), Color(255, 134, 143, 162),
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

            Color cardBorder = st.injected ? Color(160, 76, 195, 138)
                             : (st.pid != 0 ? Color(165, 91, 141, 239) : Color(160, 37, 42, 53));
            FillRound(g, leftX, cy, leftW, cardH, 10.f, Color(255, 23, 26, 33));
            DrawRound(g, leftX, cy, leftW, cardH, 10.f, cardBorder, (st.injected || st.pid != 0) ? 1.3f : 1.0f);

            // Row 1: Game Name + Engine badge + Version + Live Status pill
            DrawTextBox(g, gm.DisplayName(cfg.uiLang).c_str(),
                        RectF(leftX + 16.f, cy + 12.f, 230.f, 28.f),
                        Color(255, 230, 234, 242), fontCard);

            // Engine pill
            float ex = leftX + 216.f;
            float ew = (gm.engine.size() > 6) ? 98.f : 52.f;
            FillRound(g, ex, cy + 15.f, ew, 22.f, 6.f, Color(230, 30, 36, 48));
            DrawRound(g, ex, cy + 15.f, ew, 22.f, 6.f, Color(140, 58, 68, 86), 1.f);
            DrawTextBox(g, gm.engine.c_str(), RectF(ex, cy + 15.f, ew, 22.f),
                        Color(255, 168, 179, 199), fontTiny, StringAlignmentCenter, StringAlignmentCenter);

            // Version text
            DrawTextBox(g, gm.version.c_str(),
                        RectF(ex + ew + 8.f, cy + 15.f, 130.f, 22.f),
                        Color(255, 138, 184, 248), fontTiny);

            // Live status pill (top-right)
            const float spw = 152.f;
            const float spx = leftX + leftW - spw - 14.f;
            Color dotCol, pillFill, pillTxt;
            wchar_t stText[64]{};
            if (st.busy) {
                dotCol = Color(255, 138, 184, 248);
                pillFill = Color(220, 28, 36, 52);
                pillTxt = Color(255, 186, 210, 248);
                swprintf(stText, 64, L"%ls", Tr(L"处理中...", L"處理中...", L"Working..."));
            } else if (st.injected) {
                dotCol = Color(255, 76, 195, 138);
                pillFill = Color(220, 20, 38, 32);
                pillTxt = Color(255, 114, 214, 166);
                swprintf(stText, 64, Tr(L"已注入 · %lu", L"已注入 · %lu", L"Active · %lu"), (unsigned long)st.pid);
            } else if (st.pid != 0) {
                dotCol = Color(255, 91, 141, 239);
                pillFill = Color(220, 22, 34, 52);
                pillTxt = Color(255, 138, 184, 248);
                swprintf(stText, 64, Tr(L"运行中 · %lu", L"運行中 · %lu", L"Running · %lu"), (unsigned long)st.pid);
            } else {
                dotCol = Color(255, 116, 124, 142);
                pillFill = Color(210, 28, 32, 40);
                pillTxt = Color(255, 144, 152, 168);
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
                        Color(255, 138, 147, 166), fontTiny);

            // Row 3: Feature tags (2 lines max, wrapped)
            FillRound(g, leftX + 16.f, cy + 72.f, leftW - 32.f, 48.f, 7.f, Color(220, 18, 21, 28));
            DrawTextBox(g, gm.DisplayTags(cfg.uiLang).c_str(),
                        RectF(leftX + 26.f, cy + 76.f, leftW - 52.f, 40.f),
                        Color(255, 192, 200, 216), fontSmall,
                        StringAlignmentNear, StringAlignmentCenter, true);

            // Row 4: Action buttons
            const float by = cy + 134.f;
            const float bh = 40.f;

            const wchar_t* priLabel = nullptr;
            Color priBase, priHover, priBorder;
            if (st.injected) {
                priLabel = Tr(L"热重载修改器", L"熱重載修改器", L"Hot Reload");
                priBase = Color(255, 28, 78, 102);
                priHover = Color(255, 36, 98, 128);
                priBorder = Color(180, 96, 182, 216);
            } else if (st.pid != 0) {
                priLabel = Tr(L"一键注入", L"一鍵注入", L"Inject Now");
                priBase = Color(255, 58, 96, 174);
                priHover = Color(255, 74, 118, 206);
                priBorder = Color(200, 124, 168, 245);
            } else {
                priLabel = Tr(L"等待游戏启动", L"等待遊戲啟動", L"Waiting for Game");
                priBase = Color(255, 30, 34, 42);
                priHover = Color(255, 30, 34, 42);
                priBorder = Color(110, 48, 54, 66);
            }

            DrawButton(g, leftX + 16.f, by, 182.f, bh, priLabel, 100 + (int)i, st.pid != 0 && !st.busy,
                       priBase, priHover, priBorder);

            DrawButton(g, leftX + 206.f, by, 102.f, bh,
                       Tr(L"安全卸载", L"安全卸載", L"Unload"), 200 + (int)i, st.injected && !st.busy,
                       Color(255, 62, 32, 38), Color(255, 86, 42, 50), Color(170, 198, 96, 108));

            DrawButton(g, leftX + 316.f, by, 98.f, bh,
                       Tr(L"配置目录", L"設定目錄", L"Config"), 300 + (int)i, true,
                       Color(255, 30, 34, 43), Color(255, 42, 48, 60), Color(140, 52, 60, 74));

            // Per-game GitHub repo icon button
            bool hasRepo = !gm.repoUrl.empty();
            {
                float gx = leftX + 422.f, gw = 40.f;
                DrawButton(g, gx, by, gw, bh, L"", 400 + (int)i, hasRepo,
                           Color(255, 28, 32, 40), Color(255, 40, 46, 58), Color(140, 52, 60, 74));
                bool hov = hasRepo && (hoverAction == 400 + (int)i);
                DrawGitHubIcon(g, gx + gw * 0.5f, by + bh * 0.5f, 9.5f,
                               !hasRepo ? Color(255, 100, 106, 120) : (hov ? Color(255, 138, 184, 248) : Color(255, 206, 214, 228)));
            }

            // Per-game Bug Report / Issues button
            {
                float bx = leftX + 470.f, bw = 90.f;
                DrawButton(g, bx, by, bw, bh, L"", 500 + (int)i, hasRepo,
                           Color(255, 28, 32, 40), Color(255, 50, 34, 40), Color(140, 68, 52, 58));
                bool hov = hasRepo && (hoverAction == 500 + (int)i);
                DrawBugIcon(g, bx + 16.f, by + bh * 0.5f, 6.8f,
                            !hasRepo ? Color(255, 100, 106, 120) : (hov ? Color(255, 232, 132, 140) : Color(255, 198, 178, 186)));
                DrawTextBox(g, Tr(L"反馈 Bug", L"回報 Bug", L"Bug"), RectF(bx + 24.f, by, bw - 28.f, bh),
                            !hasRepo ? Color(255, 106, 112, 126) : (hov ? Color(255, 242, 210, 214) : Color(255, 206, 214, 228)),
                            fontTiny, StringAlignmentCenter, StringAlignmentCenter);
            }
        }
        g.ResetClip();

        // Scrollbar if >2 games overflow
        if (maxScrollY > 0.f) {
            float sbH = std::max(36.f, listH * (listH / (listH + maxScrollY)));
            float sbY = listTop + (listH - sbH) * (scrollY / maxScrollY);
            FillRound(g, leftX + leftW + 4.f, sbY, 4.f, sbH, 2.f, Color(150, 82, 96, 122));
        }

        // ---- Right Column: Global Controls, Hotkeys, Live Logs ----
        const float rx = px + 610.f;
        const float rw = 332.f;

        // Card 1: Global Control
        float c1y = py + 74.f;
        float c1h = elevationSuggested.load() && !IsElevated() ? 242.f : 204.f;
        FillRound(g, rx, c1y, rw, c1h, 10.f, Color(255, 23, 26, 33));
        DrawRound(g, rx, c1y, rw, c1h, 10.f, Color(160, 37, 42, 53), 1.f);
        DrawTextBox(g, Tr(L"快捷总控", L"快捷總控", L"Quick Actions"),
                    RectF(rx + 16.f, c1y + 10.f, rw - 32.f, 24.f), Color(255, 168, 179, 199), fontBody);

        DrawButton(g, rx + 16.f, c1y + 42.f, rw - 32.f, 42.f,
                   Tr(L"智能一键注入运行中游戏", L"智慧一鍵注入運行中遊戲", L"Smart Inject Running Game"),
                   10, true,
                   Color(255, 58, 96, 174), Color(255, 74, 118, 206), Color(200, 124, 168, 245));

        // Auto-watch toggle row
        {
            float ty = c1y + 96.f;
            float th = 40.f;
            hits.push_back(HitRect{ RectF(rx + 16.f, ty, rw - 32.f, th), 11, true });
            bool hov = (hoverAction == 11);
            FillRound(g, rx + 16.f, ty, rw - 32.f, th, 8.f, hov ? Color(255, 36, 41, 52) : Color(255, 28, 32, 40));
            DrawRound(g, rx + 16.f, ty, rw - 32.f, th, 8.f,
                      cfg.autoWatch ? Color(170, 91, 141, 239) : Color(130, 48, 55, 69), 1.f);
            DrawTextBox(g, Tr(L"后台自动守候注入", L"背景自動守候注入", L"Auto-Watch & Inject"),
                        RectF(rx + 28.f, ty, rw - 110.f, th), Color(255, 218, 224, 236), fontSmall);

            // Pill switch
            float sx = rx + rw - 72.f, sy = ty + 8.f;
            FillRound(g, sx, sy, 44.f, 24.f, 12.f, cfg.autoWatch ? Color(255, 91, 141, 239) : Color(255, 51, 58, 72));
            SolidBrush knob(Color(255, 240, 244, 250));
            g.FillEllipse(&knob, cfg.autoWatch ? sx + 23.f : sx + 3.f, sy + 3.f, 18.f, 18.f);
        }

        bool anyInjected = false;
        for (const auto& st : snapStates) if (st.injected) anyInjected = true;
        DrawButton(g, rx + 16.f, c1y + 148.f, rw - 32.f, 40.f,
                   Tr(L"全部安全卸载", L"全部安全卸載", L"Unload All Active Mods"),
                   12, anyInjected,
                   Color(255, 62, 32, 38), Color(255, 86, 42, 50), Color(170, 198, 96, 108));

        if (elevationSuggested.load() && !IsElevated()) {
            DrawButton(g, rx + 16.f, c1y + 196.f, rw - 32.f, 34.f,
                       Tr(L"以管理员权限重启 (修复 err=5)", L"以管理員權限重啟 (修復 err=5)", L"Restart as Admin (Fix err=5)"),
                       14, true,
                       Color(255, 76, 56, 26), Color(255, 102, 74, 34), Color(180, 214, 164, 86),
                       Color(255, 240, 224, 190), fontSmall);
        }

        // Card 2: Hotkeys, GitHub & Bug Report
        float c2y = c1y + c1h + 12.f;
        float c2h = 132.f;
        FillRound(g, rx, c2y, rw, c2h, 10.f, Color(255, 23, 26, 33));
        DrawRound(g, rx, c2y, rw, c2h, 10.f, Color(160, 37, 42, 53), 1.f);
        DrawTextBox(g, Tr(L"游戏内快捷键", L"遊戲內快捷鍵", L"In-Game Hotkeys"),
                    RectF(rx + 16.f, c2y + 8.f, rw - 32.f, 22.f), Color(255, 168, 179, 199), fontSmall);
        DrawTextBox(g, Tr(L"INSERT   显示 / 隐藏修改器菜单", L"INSERT   顯示 / 隱藏修改器選單", L"INSERT   Toggle In-Game Menu"),
                    RectF(rx + 16.f, c2y + 32.f, rw - 32.f, 20.f), Color(255, 206, 214, 228), fontTiny);
        DrawTextBox(g, Tr(L"END      安全卸载并还原全部游戏修改", L"END      安全卸載並還原全部遊戲修改", L"END      Safe Unload & Restore All"),
                    RectF(rx + 16.f, c2y + 52.f, rw - 32.f, 20.f), Color(255, 206, 214, 228), fontTiny);
        DrawTextBox(g, Tr(L"各游戏配置独立保存在 LocalAppData", L"各遊戲設定獨立保存在 LocalAppData", L"Per-game config.ini kept isolated"),
                    RectF(rx + 16.f, c2y + 72.f, rw - 32.f, 18.f), Color(255, 134, 143, 162), fontTiny);
        // ModHub GitHub Repo & Bug Report buttons
        {
            float by2 = c2y + 94.f, bh2 = 30.f, bw2 = (rw - 40.f) * 0.5f;
            DrawButton(g, rx + 16.f, by2, bw2, bh2, L"", 16, true,
                       Color(255, 28, 32, 40), Color(255, 40, 46, 58), Color(140, 52, 60, 74));
            bool h16 = (hoverAction == 16);
            DrawGitHubIcon(g, rx + 32.f, by2 + bh2 * 0.5f, 7.5f, h16 ? Color(255, 138, 184, 248) : Color(255, 206, 214, 228));
            DrawTextBox(g, Tr(L"ModHub 仓库", L"ModHub 倉庫", L"ModHub Repo"), RectF(rx + 42.f, by2, bw2 - 30.f, bh2),
                        h16 ? Color(255, 138, 184, 248) : Color(255, 206, 214, 228), fontTiny, StringAlignmentCenter, StringAlignmentCenter);

            float bx2 = rx + 16.f + bw2 + 8.f;
            DrawButton(g, bx2, by2, bw2, bh2, L"", 17, true,
                       Color(255, 28, 32, 40), Color(255, 50, 34, 40), Color(140, 68, 52, 58));
            bool h17 = (hoverAction == 17);
            DrawBugIcon(g, bx2 + 16.f, by2 + bh2 * 0.5f, 6.2f, h17 ? Color(255, 232, 132, 140) : Color(255, 198, 178, 186));
            DrawTextBox(g, Tr(L"提交 Bug / 反馈", L"提交 Bug / 回饋", L"Report Bug"), RectF(bx2 + 24.f, by2, bw2 - 28.f, bh2),
                        h17 ? Color(255, 242, 210, 214) : Color(255, 206, 214, 228), fontTiny, StringAlignmentCenter, StringAlignmentCenter);
        }

        // Card 3: Live Logs
        float c3y = c2y + c2h + 12.f;
        float c3h = (py + ph - 16.f) - c3y;
        FillRound(g, rx, c3y, rw, c3h, 10.f, Color(255, 23, 26, 33));
        DrawRound(g, rx, c3y, rw, c3h, 10.f, Color(160, 37, 42, 53), 1.f);
        DrawTextBox(g, Tr(L"实时运行日志", L"即時運行日誌", L"Activity Log"),
                    RectF(rx + 16.f, c3y + 8.f, 200.f, 22.f), Color(255, 168, 179, 199), fontSmall);
        DrawButton(g, rx + rw - 68.f, c3y + 6.f, 54.f, 24.f,
                   Tr(L"清空", L"清空", L"Clear"), 13, !snapLogs.empty(),
                   Color(255, 30, 34, 43), Color(255, 42, 48, 60), Color(130, 50, 57, 72),
                   Color(255, 182, 190, 206), fontTiny);

        float boxY = c3y + 34.f;
        float boxH = c3h - 44.f;
        FillRound(g, rx + 12.f, boxY, rw - 24.f, boxH, 7.f, Color(255, 16, 18, 24));
        g.SetClip(RectF(rx + 14.f, boxY + 4.f, rw - 28.f, boxH - 8.f));
        float lyPos = boxY + 6.f;
        const float logTextW = rw - 36.f;
        StringFormat logSf;
        logSf.SetAlignment(StringAlignmentNear);
        logSf.SetLineAlignment(StringAlignmentNear);
        logSf.SetTrimming(StringTrimmingEllipsisCharacter);
        for (size_t i = 0; i < snapLogs.size() && lyPos + 16.f <= boxY + boxH - 4.f; ++i) {
            const auto& lg = snapLogs[i];
            Color lc = (lg.level == 1) ? Color(255, 114, 214, 166)
                     : (lg.level == 2) ? Color(255, 232, 194, 128)
                     : (lg.level == 3) ? Color(255, 232, 132, 140)
                                       : Color(255, 164, 174, 194);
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

        // Outer subtle hairline border
        DrawRound(g, px, py, pw, ph, 12.f, Color(195, 42, 47, 58), 1.f);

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
            if (x >= it->r.X && x < it->r.X + it->r.Width &&
                y >= it->r.Y && y < it->r.Y + it->r.Height) {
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

            case WM_CAPTURECHANGED:
                if (dragging || pressAction) {
                    dragging = false;
                    pressAction = hoverAction = 0;
                    Render();
                }
                return 0;
            case WM_MOUSELEAVE:
                if (hoverAction) {
                    hoverAction = 0;
                    Render();
                }
                return 0;
            case WM_MOUSEMOVE: {
                TRACKMOUSEEVENT tracking{ sizeof(TRACKMOUSEEVENT), TME_LEAVE, h, 0 };
                TrackMouseEvent(&tracking);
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
                        PersistPreferences();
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
                    // Rebuild clipped rectangles before testing the stationary cursor.
                    Render();
                    POINT cursor{ (short)LOWORD(lp), (short)HIWORD(lp) };
                    if (!ScreenToClient(h, &cursor)) return 0;
                    int nextHover = HitTestAction(cursor.x, cursor.y);
                    if (nextHover == hoverAction) return 0;
                    hoverAction = nextHover;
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
