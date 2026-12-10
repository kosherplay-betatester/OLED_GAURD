#include "App.h"

#include "Theme.h"

#include <powrprof.h>
#include <windowsx.h>
#include <wtsapi32.h>

#include <algorithm>
#include <ctime>
#include <cwchar>

namespace tg {

namespace {

constexpr UINT_PTR kTimerSync = 1;    // one-shot: coalesced sync
constexpr UINT_PTR kTimerSettle = 2;  // one-shot: re-check after Explorer restarted
constexpr UINT_PTR kTimerPoll = 3;    // cursor / idle poll, only while an overlay shows
constexpr UINT_PTR kTimerSave = 4;    // one-shot: write the ini after the last change
constexpr UINT_PTR kTimerPause = 5;   // one-shot: "pause for ..." is over
constexpr UINT_PTR kTimerTrim = 6;    // one-shot: give start-up memory back
constexpr UINT_PTR kTimerUpdate = 7;  // automatic update check (only does anything when on)

constexpr UINT kSyncDelayMs = 30;
constexpr UINT kSettleDelayMs = 1500;
constexpr UINT kSaveDelayMs = 800;
constexpr UINT kTrimDelayMs = 8000;
constexpr UINT kPollFastMs = 30;   // ~30 Hz while the cursor moves or something fades
constexpr UINT kPollSlowMs = 100;  // nothing has happened for a couple of seconds
constexpr UINT kPollIdleMs = 100;  // idle: only waiting for the first input
constexpr UINT kPollBlockedMs = 2000;  // idle, but a video or fullscreen app holds the saver back
constexpr double kCoverCheckSeconds = 1.5;
constexpr double kFastPollSeconds = 2.0;

constexpr UINT kMsgExplorerGone = WM_APP + 1;
constexpr UINT kMsgTray = WM_APP + 2;
constexpr UINT kMsgPointerWake = WM_APP + 3;  // the mouse moved over a pointer shield
constexpr UINT kMsgUpdate = WM_APP + 4;       // the updater's status changed

constexpr UINT kUpdateFirstMs = 90 * 1000;          // after start-up
constexpr UINT kUpdateTimerMs = 6 * 60 * 60 * 1000;  // then look at the clock this often
constexpr long long kUpdateEverySeconds = 24 * 60 * 60;

enum Command {
    kCmdToggle = 1,
    kCmdEffect = 10,  // + Effect
    kCmdPause15 = 20,
    kCmdPause60,
    kCmdResume,
    kCmdSettings,
    kCmdAutoStart,
    kCmdExit,
    kCmdGuard = 40,  // + Guard
    kCmdHideDesktop = 50,
};

// GUID_CONSOLE_DISPLAY_STATE
constexpr GUID kConsoleDisplayState = {
    0x6FE69556, 0x704A, 0x47A0, {0x8F, 0x24, 0xC2, 0x8D, 0x93, 0x6F, 0xDA, 0x47}};

App* g_app = nullptr;
HWND g_ctrl = nullptr;  // read by the thread-pool callback in ExplorerExited

bool OneOf(const wchar_t* text, const wchar_t* const* names, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (_wcsicmp(text, names[i]) == 0) return true;
    }
    return false;
}

// Windows whose opening should bring the taskbar back to full brightness.
constexpr const wchar_t* kFlyoutClasses[] = {
    L"XamlExplorerHostIslandWindow",         // Task View, Alt+Tab, snap (Windows 11)
    L"MultitaskingViewFrame",                // Task View (Windows 10)
    L"TopLevelWindowForOverflowXamlIsland",  // tray overflow (Windows 11)
    L"NotifyIconOverflowWindow",             // tray overflow (Windows 10)
    L"TaskListThumbnailWnd",                 // taskbar thumbnails
    L"ControlCenterWindow",                  // Quick Settings
    L"ClockFlyoutWindow",                    // calendar (Windows 10)
    L"Shell_InputSwitchTopLevelWindow",      // language switcher
    L"DV2ControlHost",
};
// Start, Search, Quick Settings, Notification Center and the calendar all
// live in these shell processes.
constexpr const wchar_t* kFlyoutProcesses[] = {
    L"StartMenuExperienceHost.exe", L"SearchHost.exe", L"SearchApp.exe",
    L"SearchUI.exe",                L"ShellExperienceHost.exe",
};
constexpr const wchar_t* kTaskbarClasses[] = {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"};
constexpr const wchar_t* kDesktopClasses[] = {L"Progman", L"WorkerW"};

// True while an app asks Windows to keep the display on: video playback, a
// presentation, a call. The same signal holds back the Windows screen saver.
#ifdef TG_TEST_HOOKS
// Test builds only: a file next to the exe stands in for an idle user
// (idle.flag) or for a playing video (media.flag).
bool TestFlag(const wchar_t* name) {
    wchar_t path[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return false;
    wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - path), name);
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}
#endif

bool DisplayRequired() {
#ifdef TG_TEST_HOOKS
    if (TestFlag(L"media.flag")) return true;
#endif
    ULONG state = 0;
    return CallNtPowerInformation(SystemExecutionState, nullptr, 0, &state, sizeof(state)) == 0 &&
           (state & ES_DISPLAY_REQUIRED) != 0;
}

}  // namespace

App::App(HINSTANCE inst, bool capturable)
    : inst_(inst), capturable_(capturable), settingsWindow_(inst, *this) {}

App::~App() {
    Shutdown();
    g_app = nullptr;
}

int App::Run() {
    LoadSettings(settings_);
    InitTheme();

    BOOL animations = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
    animationsOn_ = animations != FALSE;

    msgTaskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    msgExit_ = RegisterWindowMessageW(kMsgExit);
    msgOpenSettings_ = RegisterWindowMessageW(kMsgOpenSettings);
    msgShellHook_ = RegisterWindowMessageW(L"SHELLHOOK");

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = &App::WndProc;
    wc.hInstance = inst_;
    wc.lpszClassName = kControllerClass;
    if (!RegisterClassExW(&wc) || !Overlay::RegisterWindowClass(inst_) ||
        !PointerShield::RegisterWindowClass(inst_)) {
        return 1;
    }

    // A hidden top-level window (not message-only): broadcasts such as
    // "TaskbarCreated" and WM_DISPLAYCHANGE only reach top-level windows.
    g_app = this;
    ctrl_ = CreateWindowExW(WS_EX_TOOLWINDOW, kControllerClass, L"OLED Guard", WS_POPUP, 0, 0, 0,
                            0, nullptr, nullptr, inst_, nullptr);
    if (!ctrl_) return 1;
    g_ctrl = ctrl_;
    ChangeWindowMessageFilterEx(ctrl_, msgTaskbarCreated_, MSGFLT_ALLOW, nullptr);

    // Z-order upkeep and fullscreen/flyout detection are driven by events,
    // never by a busy timer.
    hookForeground_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                      &App::WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
    hookReorder_ = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER, nullptr,
                                   &App::WinEventProc, 0, 0,
                                   WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    // A window was moved, resized, minimised or restored (rare events): the
    // desktop may have been uncovered or covered.
    hookMoveSize_ = SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr,
                                    &App::WinEventProc, 0, 0,
                                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    shellHook_ = RegisterShellHookWindow(ctrl_) != FALSE;  // flashing buttons, fullscreen apps
    sessionNotify_ = WTSRegisterSessionNotification(ctrl_, NOTIFY_FOR_THIS_SESSION) != FALSE;
    powerNotify_ =
        RegisterPowerSettingNotification(ctrl_, &kConsoleDisplayState, DEVICE_NOTIFY_WINDOW_HANDLE);
    remote_ = GetSystemMetrics(SM_REMOTESESSION) != 0;
    suspended_ = remote_;

    tray_.Add(inst_, ctrl_, kMsgTray);
    UpdateTray();

    Log(L"App: started (version %s)", CurrentVersionText().c_str());
    Updater::CleanUp();
    Sync(true);
    SetTimer(ctrl_, kTimerTrim, kTrimDelayMs, nullptr);
    SetTimer(ctrl_, kTimerUpdate, kUpdateFirstMs, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Log(L"App: exiting");
    return 0;
}

LRESULT CALLBACK App::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    App* self = g_app;
    if (!self || hwnd != self->ctrl_) return DefWindowProcW(hwnd, msg, wp, lp);
    return self->HandleMessage(hwnd, msg, wp, lp);
}

LRESULT App::HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == msgTaskbarCreated_) {
        // Explorer (re)started: every old taskbar window is gone for good.
        Log(L"App: TaskbarCreated");
        tray_.Restore();
        Sync(true);
        SetTimer(hwnd, kTimerSettle, kSettleDelayMs, nullptr);
        return 0;
    }
    if (msg == msgExit_) {
        DestroyWindow(hwnd);
        return 0;
    }
    if (msg == msgOpenSettings_) {
        settingsWindow_.Show();
        return 0;
    }
    if (msg == msgShellHook_) {
        OnShellHook(wp, lp);
        return 0;
    }

    switch (msg) {
    case WM_TIMER:
        switch (wp) {
        case kTimerSync:
            Sync(false);
            break;
        case kTimerSettle:
            KillTimer(hwnd, kTimerSettle);
            Sync(true);
            break;
        case kTimerPoll:
            Tick();
            break;
        case kTimerSave:
            KillTimer(hwnd, kTimerSave);
            SaveSettings(settings_);
            break;
        case kTimerPause:
            Pause(0);
            break;
        case kTimerUpdate:
            SetTimer(hwnd, kTimerUpdate, kUpdateTimerMs, nullptr);
            AutoUpdateCheck();
            break;
        case kTimerTrim:
            KillTimer(hwnd, kTimerTrim);
            // Everything needed from now on is a few hundred kilobytes.
            SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1),
                                     static_cast<SIZE_T>(-1));
            break;
        }
        return 0;

    case kMsgTray:
        OnTray(LOWORD(lp), GET_X_LPARAM(wp), GET_Y_LPARAM(wp));
        return 0;

    case kMsgPointerWake:
        // The pointer is needed again; idle itself ends with the next poll.
        shieldDismissed_ = true;
        for (Screen& screen : screens_) {
            if (screen.shield) screen.shield->Hide();
        }
        Tick();
        return 0;

    case kMsgUpdate:
        OnUpdateStatus();
        return 0;

#ifdef TG_TEST_HOOKS
    case WM_APP + 90:  // test builds only: check (0) or check and install (1) without the UI
        StartUpdate(wp != 0);
        return 0;
#endif

    case WM_DISPLAYCHANGE:  // resolution / monitor layout
        ScheduleSync(true);
        break;

    case WM_SETTINGCHANGE: {  // work area, auto-hide, DPI, theme, "Animation effects"
        BOOL animations = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
        animationsOn_ = animations != FALSE;
        RefreshMenuTheme();
        UpdateTray();
        ScheduleSync(true);
        break;
    }

    case kMsgExplorerGone:
        if (static_cast<UINT>(wp) == watchCookie_) {
            Log(L"App: Explorer exited");
            Sync(true);
        }
        return 0;

    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK) locked_ = true;
        if (wp == WTS_SESSION_UNLOCK) locked_ = false;
        remote_ = GetSystemMetrics(SM_REMOTESESSION) != 0;
        UpdateSuspended();
        return 0;

    case WM_POWERBROADCAST:
        if (wp == PBT_POWERSETTINGCHANGE) {
            const auto* setting = reinterpret_cast<const POWERBROADCAST_SETTING*>(lp);
            if (setting && IsEqualGUID(setting->PowerSetting, kConsoleDisplayState) &&
                setting->DataLength >= sizeof(DWORD)) {
                displayOff_ = *reinterpret_cast<const DWORD*>(setting->Data) == 0;
            }
        } else if (wp == PBT_APMSUSPEND) {
            sleeping_ = true;
        } else if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
            sleeping_ = false;
        }
        UpdateSuspended();
        return TRUE;

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_ENDSESSION:
        if (wp) Shutdown();
        return 0;

    case WM_DESTROY:
        Shutdown();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------------------
// Events

void CALLBACK App::WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild,
                                DWORD, DWORD) {
    App* self = g_app;
    if (!self || !self->ctrl_) return;

    switch (event) {
    case EVENT_SYSTEM_FOREGROUND:
    case EVENT_OBJECT_REORDER:
        self->ScheduleSync(false);
        break;

    case EVENT_SYSTEM_MOVESIZEEND:
    case EVENT_SYSTEM_MINIMIZESTART:
    case EVENT_SYSTEM_MINIMIZEEND:
        if (!self->screens_.empty()) self->ScheduleSync(false);
        break;

    case EVENT_OBJECT_CREATE:
    case EVENT_OBJECT_DESTROY:
    case EVENT_OBJECT_SHOW:
    case EVENT_OBJECT_HIDE:
    case EVENT_OBJECT_LOCATIONCHANGE:
        // These hooks cover the whole taskbar thread; only the taskbar windows
        // themselves matter.
        if (!hwnd || idObject != OBJID_WINDOW || idChild != CHILDID_SELF) break;
        if (self->FindOverlay(hwnd)) {
            self->ScheduleSync(true);
        } else if (event == EVENT_OBJECT_SHOW || event == EVENT_OBJECT_CREATE) {
            wchar_t cls[64] = L"";
            GetClassNameW(hwnd, cls, ARRAYSIZE(cls));
            if (OneOf(cls, kTaskbarClasses, ARRAYSIZE(kTaskbarClasses))) {
                self->ScheduleSync(true);  // a taskbar appeared on a new monitor
            }
        }
        break;
    }
}

// Runs on a thread-pool thread when the Explorer process ends.
void CALLBACK App::ExplorerExited(PVOID context, BOOLEAN) {
    if (g_ctrl) PostMessageW(g_ctrl, kMsgExplorerGone, reinterpret_cast<WPARAM>(context), 0);
}

void App::OnShellHook(WPARAM code, LPARAM) {
    switch (code) {
    case HSHELL_FLASH:
        // An app wants attention: do not let the dim hide its flashing button.
        if (settings_.liftOnFlash && UserEnabled() && !suspended_) {
            const double until = Now() + kFlashLiftSeconds;
            for (const auto& overlay : overlays_) overlay->Flash(until);
            Tick();
        }
        break;
    case HSHELL_WINDOWACTIVATED:
    case HSHELL_RUDEAPPACTIVATED:  // a fullscreen app took over
    case HSHELL_MONITORCHANGED:
        ScheduleSync(false);
        break;
    }
}

void App::UpdateSuspended() {
    const bool suspended = locked_ || displayOff_ || sleeping_ || remote_;
    if (suspended != suspended_) {
        suspended_ = suspended;
        Log(L"App: %s (locked=%d displayOff=%d sleeping=%d remote=%d)",
            suspended ? L"suspended" : L"resumed", locked_, displayOff_, sleeping_, remote_);
    }
    if (suspended_) SetPollInterval(0);
    Sync(true);  // also picks up a graphics device lost across sleep
}

// ---------------------------------------------------------------------------
// Taskbars

Overlay* App::FindOverlay(HWND taskbar) const {
    for (const auto& overlay : overlays_) {
        if (overlay->Taskbar() == taskbar) return overlay.get();
    }
    return nullptr;
}

void App::UnhookTaskbars() {
    for (HWINEVENTHOOK hook : taskbarHooks_) UnhookWinEvent(hook);
    taskbarHooks_.clear();

    if (explorerWait_) UnregisterWaitEx(explorerWait_, INVALID_HANDLE_VALUE);
    if (explorerProcess_) CloseHandle(explorerProcess_);
    explorerWait_ = explorerProcess_ = nullptr;
}

bool App::ReconcileTaskbars() {
    // The primary taskbar plus one per additional monitor.
    std::vector<HWND> found;
    if (const HWND primary = FindWindowW(L"Shell_TrayWnd", nullptr)) found.push_back(primary);
    for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr;) {
        found.push_back(h);
    }

    bool same = found.size() == overlays_.size();
    for (size_t i = 0; same && i < found.size(); ++i) same = FindOverlay(found[i]) != nullptr;
    if (same) return false;

    // Drop overlays whose taskbar is gone, add one for each new taskbar.
    std::erase_if(overlays_, [&](const std::unique_ptr<Overlay>& overlay) {
        return std::find(found.begin(), found.end(), overlay->Taskbar()) == found.end();
    });
    for (HWND taskbar : found) {
        if (FindOverlay(taskbar)) continue;
        auto overlay = std::make_unique<Overlay>(gfx_, Target::Taskbar, taskbar, nullptr);
        if (overlay->Create(inst_)) overlays_.push_back(std::move(overlay));
    }

    // Watch each taskbar's own thread (not the whole system): one hook for
    // create/destroy/show/hide, one for move/resize.
    UnhookTaskbars();
    std::vector<DWORD> threads;
    DWORD explorerPid = 0;
    for (HWND taskbar : found) {
        DWORD pid = 0;
        const DWORD tid = GetWindowThreadProcessId(taskbar, &pid);
        if (!tid || std::find(threads.begin(), threads.end(), tid) != threads.end()) continue;
        threads.push_back(tid);
        if (!explorerPid) explorerPid = pid;
        const HWINEVENTHOOK life = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_HIDE, nullptr,
                                                   &App::WinEventProc, pid, tid,
                                                   WINEVENT_OUTOFCONTEXT);
        const HWINEVENTHOOK move =
            SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr,
                            &App::WinEventProc, pid, tid, WINEVENT_OUTOFCONTEXT);
        if (life) taskbarHooks_.push_back(life);
        if (move) taskbarHooks_.push_back(move);
    }

    // If Explorer crashes or is killed, hide the overlays right away.
    ++watchCookie_;
    if (explorerPid) {
        explorerProcess_ = OpenProcess(SYNCHRONIZE, FALSE, explorerPid);
        if (explorerProcess_ &&
            !RegisterWaitForSingleObject(
                &explorerWait_, explorerProcess_, &App::ExplorerExited,
                reinterpret_cast<PVOID>(static_cast<UINT_PTR>(watchCookie_)), INFINITE,
                WT_EXECUTEONLYONCE)) {
            explorerWait_ = nullptr;
        }
    }

    Log(L"App: watching %zu taskbar(s)", overlays_.size());
    return true;
}

// Desktop and whole-screen overlays exist per monitor, and only while one of
// their guards is switched on for that monitor.
void App::ReconcileScreens(bool full) {
    if (full || screens_.empty()) {
        const std::vector<MonitorEntry> monitors = EnumMonitors();
        std::erase_if(screens_, [&](const Screen& screen) {
            return std::none_of(monitors.begin(), monitors.end(), [&](const MonitorEntry& m) {
                return m.handle == screen.monitor && m.name == screen.name;
            });
        });
        for (const MonitorEntry& m : monitors) {
            const bool known = std::any_of(screens_.begin(), screens_.end(),
                                           [&](const Screen& s) { return s.monitor == m.handle; });
            if (!known) screens_.push_back(Screen{m.handle, m.name, nullptr, nullptr, nullptr});
        }
    }

    const auto ensure = [&](std::unique_ptr<Overlay>& slot, bool wanted, Target target,
                            HMONITOR monitor) {
        if (!wanted) {
            slot.reset();
        } else if (!slot) {
            auto overlay = std::make_unique<Overlay>(gfx_, target, nullptr, monitor);
            if (overlay->Create(inst_)) slot = std::move(overlay);
        }
    };
    for (Screen& screen : screens_) {
        const Profile& p = settings_.For(screen.name);
        ensure(screen.desktop,
               p.On(Guard::DesktopAlways) || p.On(Guard::DesktopIdle) || p.hideDesktop,
               Target::Desktop, screen.monitor);
        ensure(screen.saver, p.On(Guard::ScreenIdle), Target::Screen, screen.monitor);
    }
}

// While the user is away the mouse pointer is hidden too: it is the one thing
// no dim layer can cover. Not on a monitor with a fullscreen app (that app
// owns its pointer), and not again once the mouse has moved.
void App::UpdateShields(const FrameContext& ctx) {
    if (!idle_) shieldDismissed_ = false;
    const bool want = settings_.hidePointer && ctx.userEnabled && !ctx.suspended && idle_ &&
                      !shieldDismissed_;
    for (Screen& screen : screens_) {
        MONITORINFO mi{sizeof(mi)};
        const bool here = want && settings_.MonitorEnabled(screen.name) &&
                          !ctx.IsFullscreen(screen.monitor) &&
                          GetMonitorInfoW(screen.monitor, &mi);
        if (!here) {
            if (screen.shield) screen.shield->Hide();
            continue;
        }
        if (!screen.shield) screen.shield = std::make_unique<PointerShield>(ctrl_, kMsgPointerWake);
        if (!screen.shield->Visible()) {
            screen.shield->Show(inst_, mi.rcMonitor);
            Log(L"App: pointer hidden on %s", screen.name.c_str());
        }
    }
}

bool App::ShieldUp() const {
    for (const Screen& screen : screens_) {
        if (screen.shield && screen.shield->Visible()) return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Sync

void App::ScheduleSync(bool full) {
    pendingFull_ |= full;
    if (syncPending_ || !ctrl_) return;
    syncPending_ = SetTimer(ctrl_, kTimerSync, kSyncDelayMs, nullptr) != 0;
}

App::Foreground App::Classify(HWND hwnd) {
    wchar_t cls[96] = L"";
    GetClassNameW(hwnd, cls, ARRAYSIZE(cls));
    if (OneOf(cls, kTaskbarClasses, ARRAYSIZE(kTaskbarClasses))) return Foreground::Taskbar;
    if (OneOf(cls, kDesktopClasses, ARRAYSIZE(kDesktopClasses))) return Foreground::Desktop;
    if (OneOf(cls, kFlyoutClasses, ARRAYSIZE(kFlyoutClasses))) return Foreground::Flyout;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid && pid != shellPid_) {
        shellPid_ = pid;
        shellPidIsHost_ = false;
        if (const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t path[MAX_PATH] = L"";
            DWORD size = ARRAYSIZE(path);
            if (QueryFullProcessImageNameW(process, 0, path, &size)) {
                const wchar_t* name = wcsrchr(path, L'\\');
                name = name ? name + 1 : path;
                shellPidIsHost_ = OneOf(name, kFlyoutProcesses, ARRAYSIZE(kFlyoutProcesses));
            }
            CloseHandle(process);
        }
    }
    if (LogActive()) Log(L"App: foreground class=%s shellHost=%d", cls, pid == shellPid_ && shellPidIsHost_);
    return (pid == shellPid_ && shellPidIsHost_) ? Foreground::Flyout : Foreground::Other;
}

void App::UpdateForeground() {
    const double now = Now();
    const HWND fg = GetForegroundWindow();
    const bool changed = fg != fgWindow_;
    if (changed) {
        fgWindow_ = fg;
        fgKind_ = fg ? Classify(fg) : Foreground::Other;
    }
    fgMonitor_ = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) : nullptr;

    // Is the foreground window a fullscreen app covering its whole monitor?
    fullscreenMonitor_ = nullptr;
    if (!fg || fgKind_ != Foreground::Other || !fgMonitor_ || !IsWindowVisible(fg)) return;

    MONITORINFO mi{sizeof(mi)};
    RECT wr{};
    if (GetMonitorInfoW(fgMonitor_, &mi) && GetWindowRect(fg, &wr) &&
        wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top &&
        wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom) {
        // With an auto-hiding taskbar a maximised window covers the monitor
        // too. That is ordinary work, not fullscreen.
        const LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
        const bool maximised = (style & WS_MAXIMIZE) && (style & WS_CAPTION) == WS_CAPTION;
        if (!maximised) {
            fullscreenMonitor_ = fgMonitor_;
            return;
        }
    }
    // Exclusive-mode Direct3D does not always resize its window.
    if (changed || now - lastD3dCheck_ > 1.0) {
        lastD3dCheck_ = now;
        QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
        d3dFullscreen_ = SUCCEEDED(SHQueryUserNotificationState(&state)) &&
                         state == QUNS_RUNNING_D3D_FULL_SCREEN;
    }
    if (d3dFullscreen_) fullscreenMonitor_ = fgMonitor_;
}

FrameContext App::MakeContext(bool full) {
    FrameContext ctx;
    ctx.now = Now();
    ctx.settings = &settings_;
    ctx.animations = animationsOn_;
    ctx.settingsVersion = settingsVersion_;
    ctx.full = full;
    ctx.excludeFromCapture = settings_.excludeFromCapture && !capturable_;
    ctx.userEnabled = UserEnabled();
    ctx.suspended = suspended_;
    ctx.focusTaskbar = fgKind_ == Foreground::Taskbar ? fgWindow_ : nullptr;
    ctx.flyoutOpen = fgKind_ == Foreground::Flyout;
    ctx.flyoutMonitor = fgMonitor_;
    ctx.idle = idle_;
    ctx.screenIdle = screenIdle_;

    // Fullscreen: the foreground window covers its monitor, or Explorer has
    // taken that monitor's taskbar out of the topmost band.
    ctx.AddFullscreen(fullscreenMonitor_);
    for (const auto& overlay : overlays_) {
        const HWND taskbar = overlay->Taskbar();
        if (IsWindowVisible(taskbar) &&
            !(GetWindowLongPtrW(taskbar, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
            ctx.AddFullscreen(MonitorFromWindow(taskbar, MONITOR_DEFAULTTONEAREST));
        }
    }
    return ctx;
}

void App::Sync(bool full) {
    if (!ctrl_ || shutDown_) return;
    full |= pendingFull_;
    pendingFull_ = false;
    if (syncPending_) {
        KillTimer(ctrl_, kTimerSync);
        syncPending_ = false;
    }

    bool taskbarGone = overlays_.empty();
    for (const auto& overlay : overlays_) taskbarGone |= !IsWindow(overlay->Taskbar());
    if ((full || taskbarGone) && ReconcileTaskbars()) full = true;
    ReconcileScreens(full);

    if (gfx_.IsLost()) {
        Log(L"App: graphics device lost, rebuilding");
        ForEachOverlay([](Overlay& overlay) { overlay.ReleaseGraphics(); });
        settingsWindow_.ReleaseGraphics();
        gfx_.Reset();
        settingsWindow_.Refresh();
    }

    UpdateForeground();
    UpdateIdle(Now());
    syncedIdle_ = idle_;
    syncedScreenIdle_ = screenIdle_;
    const FrameContext ctx = MakeContext(full);
    ForEachOverlay([&](Overlay& overlay) { overlay.Sync(ctx); });
    gfx_.Commit();
    UpdateShields(ctx);
    Tick();
}

// ---------------------------------------------------------------------------
// Tick

// Idle = no mouse or keyboard input for the configured time. The whole-screen
// saver additionally waits while something keeps the display on.
void App::UpdateIdle(double now) {
    const bool wasIdle = idle_;
    idle_ = false;
    idleMs_ = 0;
    LASTINPUTINFO input{sizeof(input)};
    if (GetLastInputInfo(&input)) {
        if (input.dwTime != lastInputTick_) {
            lastInputTick_ = input.dwTime;
            lastActivity_ = now;
        }
        idleMs_ = GetTickCount() - input.dwTime;
        idle_ = settings_.idleSeconds > 0 &&
                idleMs_ >= static_cast<DWORD>(settings_.idleSeconds) * 1000u;
    }
#ifdef TG_TEST_HOOKS
    if (settings_.idleSeconds > 0 && TestFlag(L"idle.flag")) {
        idle_ = true;
        idleMs_ = static_cast<DWORD>(settings_.idleSeconds) * 1000u;
    }
#endif
    if (!idle_) {
        screenIdle_ = false;
        return;
    }
    if (!wasIdle || now - lastDisplayCheck_ >= 1.0) {
        lastDisplayCheck_ = now;
        const bool required = DisplayRequired();
        if (required != displayRequired_ || !wasIdle) {
            Log(L"App: idle, display %s", required ? L"kept on by an app (video?)" : L"free");
        }
        displayRequired_ = required;
    }
    screenIdle_ = !displayRequired_;
}

// Is any idle guard switched on (so that idle time must be watched even with
// nothing on screen)?
bool App::IdleGuardArmed() const {
    if (settings_.idleSeconds <= 0) return false;
    if (settings_.hidePointer) return true;
    if (settings_.common.AnyIdle()) return true;
    if (settings_.perMonitor) {
        for (const auto& entry : settings_.monitors) {
            if (entry.second.AnyIdle()) return true;
        }
    }
    return false;
}

void App::Tick() {
    if (!ctrl_ || shutDown_) return;
    if (suspended_) {
        SetPollInterval(0);
        return;
    }

    const double now = Now();
    UpdateIdle(now);
    if (idle_ != syncedIdle_ || screenIdle_ != syncedScreenIdle_) {
        Sync(false);  // idle guards appear and disappear; ends in a Tick of its own
        return;
    }

    FrameContext ctx = MakeContext(false);
    ctx.cursorValid = GetCursorPos(&ctx.cursor) != FALSE;
    if (ctx.cursorValid &&
        (ctx.cursor.x != lastCursor_.x || ctx.cursor.y != lastCursor_.y)) {
        lastCursor_ = ctx.cursor;
        lastCursorMove_ = now;
    }

    // The desktop dim steps aside while the cursor moves over bare desktop.
    bool desktopShowing = false;
    for (const Screen& screen : screens_) {
        desktopShowing |= screen.desktop && screen.desktop->Visible();
    }
    if (desktopShowing && ctx.cursorValid && now - lastCursorMove_ < kDesktopHoverSeconds) {
        const HWND under = WindowFromPoint(ctx.cursor);  // skips our click-through overlays
        const HWND root = under ? GetAncestor(under, GA_ROOT) : nullptr;
        wchar_t cls[64] = L"";
        if (root) GetClassNameW(root, cls, ARRAYSIZE(cls));
        ctx.cursorOnDesktop = OneOf(cls, kDesktopClasses, ARRAYSIZE(kDesktopClasses));
        ctx.cursorMonitor = MonitorFromPoint(ctx.cursor, MONITOR_DEFAULTTONEAREST);
    }

    bool busy = false;
    bool anyVisible = false;
    ForEachOverlay([&](Overlay& overlay) {
        busy |= overlay.Tick(ctx);
        anyVisible |= overlay.Visible();
    });
    gfx_.Commit();

    // A window can cover or uncover the desktop without any event we listen
    // to (maximise / restore buttons): look again now and then, but only while
    // the user is doing something.
    if (desktopShowing && now - lastActivity_ < kFastPollSeconds &&
        now - lastCoverCheck_ > kCoverCheckSeconds) {
        lastCoverCheck_ = now;
        ScheduleSync(false);
    }

    UINT interval = 0;
    if (anyVisible) {
        if (busy || now - lastActivity_ < kFastPollSeconds) interval = kPollFastMs;
        else interval = idle_ ? kPollIdleMs : kPollSlowMs;
    } else if (ShieldUp()) {
        interval = kPollIdleMs;  // only the pointer is hidden: a key press must bring it back
    } else if (ctx.userEnabled && IdleGuardArmed()) {
        // Nothing on screen (idle-only guards, or a fullscreen app): sleep
        // until the idle time could have been reached, then look again.
        const DWORD threshold = static_cast<DWORD>(settings_.idleSeconds) * 1000u;
        interval = idleMs_ < threshold ? std::clamp<DWORD>(threshold - idleMs_ + 20u, 100u, 600000u)
                                       : kPollBlockedMs;
    }
    // Otherwise stop polling altogether; a window event will wake us.
    SetPollInterval(interval);
}

void App::SetPollInterval(UINT ms) {
    if (ms == pollInterval_ || !ctrl_) return;
    if (ms) SetTimer(ctrl_, kTimerPoll, ms, nullptr);
    else KillTimer(ctrl_, kTimerPoll);
    pollInterval_ = ms;
}

// ---------------------------------------------------------------------------
// User state, tray, settings

bool App::UserEnabled() const {
    return settings_.enabled && Now() >= pausedUntil_;
}

// The settings window's Apply. What is on/off right now and the update
// bookkeeping are state, not settings: they stay as they are.
void App::ApplySettings(const Settings& draft) {
    const bool autoUpdateWas = settings_.autoUpdate;
    const bool enabled = settings_.enabled;
    const long long lastCheck = settings_.lastUpdateCheck;
    settings_ = draft;
    settings_.enabled = enabled;
    settings_.lastUpdateCheck = lastCheck;
    Apply(false);
    Log(L"App: settings applied");
    if (settings_.autoUpdate && !autoUpdateWas && ctrl_) {
        SetTimer(ctrl_, kTimerUpdate, 3000, nullptr);  // switched on: look soon
    }
}

// ---------------------------------------------------------------------------
// Updates

void App::StartUpdate(bool install) {
    if (!ctrl_ || shutDown_) return;
    updater_.Start(ctrl_, kMsgUpdate, install);
    settingsWindow_.UpdateStatusChanged();
}

void App::AutoUpdateCheck() {
    if (!settings_.autoUpdate || updater_.Busy() || suspended_) return;
    const long long now = static_cast<long long>(time(nullptr));
    if (now - settings_.lastUpdateCheck < kUpdateEverySeconds && now >= settings_.lastUpdateCheck) {
        return;
    }
    settings_.lastUpdateCheck = now;
    SetTimer(ctrl_, kTimerSave, kSaveDelayMs, nullptr);
    Log(L"App: automatic update check");
    // Installing restarts the app; with the settings window open only look,
    // the window then offers "Update now".
    StartUpdate(!settingsWindow_.IsOpen());
}

void App::OnUpdateStatus() {
    settingsWindow_.UpdateStatusChanged();
    if (!updater_.Busy() && updater_.Status().state == UpdateState::Installed) RestartUpdated();
}

// The new exe is in place under the old name: start it and leave. It waits
// for this instance to be gone.
void App::RestartUpdated() {
    std::wstring command = L"\"" + Updater::ExePath() + L"\" --updated";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                       &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Log(L"App: restarting into the new version");
        DestroyWindow(ctrl_);
    } else {
        Log(L"App: the new version could not be started (error %lu)", GetLastError());
    }
}

void App::Apply(bool refreshSettingsWindow) {
    settings_.Sanitize();
    ++settingsVersion_;
    if (ctrl_) SetTimer(ctrl_, kTimerSave, kSaveDelayMs, nullptr);
    UpdateTray();
    if (refreshSettingsWindow) settingsWindow_.Refresh();
    Sync(false);
}

void App::SetEnabled(bool enabled) {
    settings_.enabled = enabled;
    pausedUntil_ = 0.0;
    if (ctrl_) KillTimer(ctrl_, kTimerPause);
    Apply(true);
}

void App::Pause(int minutes) {
    if (ctrl_) KillTimer(ctrl_, kTimerPause);
    if (minutes > 0) {
        pausedUntil_ = Now() + minutes * 60.0;
        SetTimer(ctrl_, kTimerPause, static_cast<UINT>(minutes) * 60000u, nullptr);

        SYSTEMTIME st;
        FILETIME ft;
        GetLocalTime(&st);
        SystemTimeToFileTime(&st, &ft);
        ULARGE_INTEGER t;
        t.LowPart = ft.dwLowDateTime;
        t.HighPart = ft.dwHighDateTime;
        t.QuadPart += static_cast<ULONGLONG>(minutes) * 60ull * 10000000ull;
        ft.dwLowDateTime = t.LowPart;
        ft.dwHighDateTime = t.HighPart;
        FileTimeToSystemTime(&ft, &st);
        wchar_t text[16];
        swprintf_s(text, L"%02u:%02u", st.wHour, st.wMinute);
        pausedUntilText_ = text;
    } else {
        pausedUntil_ = 0.0;
    }
    UpdateTray();
    Sync(false);
}

void App::UpdateTray() {
    std::wstring tip = L"OLED Guard \x2013 ";
    if (!settings_.enabled) tip += L"off";
    else if (!UserEnabled()) tip += L"paused until " + pausedUntilText_;
    else if (settings_.perMonitor) tip += L"on";
    else tip += EffectName(animationsOn_ ? settings_.common.effect : Effect::Static);
    tray_.Update(UserEnabled(), tip.c_str());
}

void App::OnTray(UINT event, int x, int y) {
    switch (event) {
    case NIN_KEYSELECT: {  // Enter arrives twice
        const double now = Now();
        if (now - lastKeySelect_ < 0.4) break;
        lastKeySelect_ = now;
        OnCommand(kCmdToggle);
        break;
    }
    case NIN_SELECT:
        OnCommand(kCmdToggle);
        break;
    case WM_CONTEXTMENU:
        ShowTrayMenu(x, y);
        break;
    }
}

void App::ShowTrayMenu(int x, int y) {
    const HMENU menu = CreatePopupMenu();
    const HMENU effects = CreatePopupMenu();
    const HMENU guards = CreatePopupMenu();
    if (!menu || !effects || !guards) return;

    // The tray shows the settings shared by all monitors, and changes made
    // here go to every monitor.
    const Profile& profile = settings_.common;
    for (int i = 0; i < kGuardCount; ++i) {
        AppendMenuW(guards, MF_STRING | (profile.guard[i] ? MF_CHECKED : 0), kCmdGuard + i,
                    GuardName(static_cast<Guard>(i)));
    }
    AppendMenuW(guards, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(guards, MF_STRING | (profile.hideDesktop ? MF_CHECKED : 0), kCmdHideDesktop,
                L"Hide desktop");

    for (int i = 0; i < kEffectCount; ++i) {
        AppendMenuW(effects, MF_STRING, kCmdEffect + i, EffectName(static_cast<Effect>(i)));
    }
    CheckMenuRadioItem(effects, kCmdEffect, kCmdEffect + kEffectCount - 1,
                       kCmdEffect + static_cast<int>(profile.effect), MF_BYCOMMAND);

    const bool paused = settings_.enabled && !UserEnabled();
    AppendMenuW(menu, MF_STRING | (UserEnabled() ? MF_CHECKED : 0), kCmdToggle, L"Protection on");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(guards), L"Protect");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(effects), L"Effect");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (paused) {
        const std::wstring resume = L"Resume now (paused until " + pausedUntilText_ + L")";
        AppendMenuW(menu, MF_STRING, kCmdResume, resume.c_str());
    } else {
        const UINT state = settings_.enabled ? 0 : MF_GRAYED;
        AppendMenuW(menu, MF_STRING | state, kCmdPause15, L"Pause for 15 minutes");
        AppendMenuW(menu, MF_STRING | state, kCmdPause60, L"Pause for 1 hour");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdSettings, L"Settings\x2026");
    AppendMenuW(menu, MF_STRING | (GetAutoStart() ? MF_CHECKED : 0), kCmdAutoStart,
                L"Start with Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdExit, L"Exit");
    SetMenuDefaultItem(menu, kCmdToggle, FALSE);

    SetForegroundWindow(ctrl_);  // so the menu closes when the user clicks elsewhere
    const UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    const int command = TrackPopupMenuEx(
        menu, align | TPM_BOTTOMALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, x, y,
        ctrl_, nullptr);
    PostMessageW(ctrl_, WM_NULL, 0, 0);
    DestroyMenu(menu);  // takes the submenus with it
    if (command) OnCommand(command);
}

void App::OnCommand(int command) {
    if (command >= kCmdEffect && command < kCmdEffect + kEffectCount) {
        const Effect effect = static_cast<Effect>(command - kCmdEffect);
        EditProfiles([&](Profile& p) { p.effect = effect; });
        return;
    }
    if (command >= kCmdGuard && command < kCmdGuard + kGuardCount) {
        const int guard = command - kCmdGuard;
        const bool on = !settings_.common.guard[guard];
        EditProfiles([&](Profile& p) { p.guard[guard] = on; });
        return;
    }
    switch (command) {
    case kCmdToggle:
        // Left-click: on <-> off. From a pause it simply resumes.
        SetEnabled(!UserEnabled());
        break;
    case kCmdPause15:
        Pause(15);
        break;
    case kCmdPause60:
        Pause(60);
        break;
    case kCmdResume:
        Pause(0);
        break;
    case kCmdHideDesktop: {
        const bool on = !settings_.common.hideDesktop;
        EditProfiles([&](Profile& p) { p.hideDesktop = on; });
        break;
    }
    case kCmdSettings:
        settingsWindow_.Show();
        break;
    case kCmdAutoStart:
        SetAutoStart(!GetAutoStart());
        settingsWindow_.Refresh();
        break;
    case kCmdExit:
        DestroyWindow(ctrl_);
        break;
    }
}

void App::Shutdown() {
    if (shutDown_) return;
    shutDown_ = true;

    if (ctrl_) {
        for (UINT_PTR id = kTimerSync; id <= kTimerUpdate; ++id) KillTimer(ctrl_, id);
        SaveSettings(settings_);
    }
    settingsWindow_.Close();
    tray_.Remove();

    if (hookForeground_) UnhookWinEvent(hookForeground_);
    if (hookReorder_) UnhookWinEvent(hookReorder_);
    if (hookMoveSize_) UnhookWinEvent(hookMoveSize_);
    hookForeground_ = hookReorder_ = hookMoveSize_ = nullptr;
    UnhookTaskbars();
    if (ctrl_) {
        if (shellHook_) DeregisterShellHookWindow(ctrl_);
        if (sessionNotify_) WTSUnRegisterSessionNotification(ctrl_);
    }
    if (powerNotify_) UnregisterPowerSettingNotification(powerNotify_);
    powerNotify_ = nullptr;

    // Nothing of ours stays on screen: everything is back to normal.
    overlays_.clear();
    screens_.clear();
    gfx_.Reset();
    g_ctrl = nullptr;
    ctrl_ = nullptr;
}

}  // namespace tg
