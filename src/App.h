#pragma once

#include "Common.h"
#include "Graphics.h"
#include "Overlay.h"
#include "PointerShield.h"
#include "Settings.h"
#include "SettingsWindow.h"
#include "Tray.h"
#include "Update.h"

namespace tg {

inline constexpr wchar_t kControllerClass[] = L"OLEDGuard.Controller";
inline constexpr wchar_t kMsgExit[] = L"OLEDGuard.Exit";
inline constexpr wchar_t kMsgOpenSettings[] = L"OLEDGuard.OpenSettings";

// Owns the hidden controller window, watches the taskbars and the monitors,
// and keeps their overlays in sync: one per taskbar, plus (when those guards
// are on) a desktop overlay and a screen-saver overlay per monitor.
//
// Two kinds of work exist, and nothing else ever runs:
//  - Sync: event-driven (window events, display/setting changes). Decides
//    where overlays are and whether they may show at all.
//  - Tick: a light cursor/idle poll, 30 Hz while something is happening and
//    far slower when not. With nothing on screen it only wakes up when the
//    idle time could have been reached.
// Every frame of animation is produced by DWM, never by this process.
class App final : public SettingsHost {
public:
    App(HINSTANCE inst, bool capturable);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    int Run();

    // SettingsHost
    const Settings& GetSettings() const override { return settings_; }
    void ApplySettings(const Settings& draft) override;
    Graphics& GetGraphics() override { return gfx_; }
    bool AnimationsOn() const override { return animationsOn_; }
    UpdateStatus GetUpdateStatus() const override { return updater_.Status(); }
    bool UpdateBusy() const override { return updater_.Busy(); }
    void StartUpdate(bool install) override;

private:
    enum class Foreground { Other, Taskbar, Flyout, Desktop };

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject,
                                      LONG idChild, DWORD thread, DWORD time);
    static void CALLBACK ExplorerExited(PVOID context, BOOLEAN timedOut);

    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void OnShellHook(WPARAM code, LPARAM lp);
    void OnTray(UINT event, int x, int y);
    void ShowTrayMenu(int x, int y);
    void OnCommand(int command);

    // One monitor's own overlays, created only while their guards are on.
    struct Screen {
        HMONITOR monitor = nullptr;
        std::wstring name;
        std::unique_ptr<Overlay> desktop;  // wallpaper and icons
        std::unique_ptr<Overlay> saver;    // the whole monitor, when idle
        std::unique_ptr<PointerShield> shield;  // hides the mouse pointer, when idle
    };

    // taskbars and monitors
    bool ReconcileTaskbars();  // true if the set of taskbars changed
    void ReconcileScreens(bool full);
    template <typename F>
    void ForEachOverlay(F&& f) {
        for (const auto& overlay : overlays_) f(*overlay);
        for (const Screen& screen : screens_) {
            if (screen.desktop) f(*screen.desktop);
            if (screen.saver) f(*screen.saver);
        }
    }
    void UnhookTaskbars();
    Overlay* FindOverlay(HWND taskbar) const;
    void UpdateShields(const FrameContext& ctx);
    bool ShieldUp() const;

    // sync
    void ScheduleSync(bool full);  // coalesces bursts of events
    void Sync(bool full);
    void UpdateForeground();
    Foreground Classify(HWND hwnd);
    FrameContext MakeContext(bool full);

    // tick
    void Tick();
    void UpdateIdle(double now);
    bool IdleGuardArmed() const;
    void SetPollInterval(UINT ms);  // 0 stops the poll

    // user state
    bool UserEnabled() const;
    void SetEnabled(bool enabled);
    void Pause(int minutes);  // 0 resumes
    void UpdateTray();
    void UpdateSuspended();
    void Apply(bool refreshSettingsWindow);  // settings changed: push everywhere
    // A change from the tray menu: goes to every profile in effect, and to the
    // draft in an open settings window so that its Apply does not undo it.
    template <typename F>
    void EditProfiles(F&& change) {
        settings_.ForEachProfile(change);
        if (Settings* draft = settingsWindow_.Draft()) draft->ForEachProfile(change);
        Apply(true);
    }
    void Shutdown();

    // updates
    void AutoUpdateCheck();   // at most once a day, and only when switched on
    void OnUpdateStatus();
    void RestartUpdated();

    HINSTANCE inst_;
    bool capturable_;
    Settings settings_;
    unsigned settingsVersion_ = 1;
    bool animationsOn_ = true;  // Windows "Animation effects"

    Graphics gfx_;
    std::vector<std::unique_ptr<Overlay>> overlays_;  // one per taskbar
    std::vector<Screen> screens_;
    SettingsWindow settingsWindow_;
    Tray tray_;
    Updater updater_;

    HWND ctrl_ = nullptr;
    UINT msgTaskbarCreated_ = 0;
    UINT msgExit_ = 0;
    UINT msgOpenSettings_ = 0;
    UINT msgShellHook_ = 0;

    // hooks and notifications
    HWINEVENTHOOK hookForeground_ = nullptr;
    HWINEVENTHOOK hookReorder_ = nullptr;
    HWINEVENTHOOK hookMoveSize_ = nullptr;
    std::vector<HWINEVENTHOOK> taskbarHooks_;
    HANDLE explorerProcess_ = nullptr;
    HANDLE explorerWait_ = nullptr;
    UINT watchCookie_ = 0;
    HPOWERNOTIFY powerNotify_ = nullptr;
    bool sessionNotify_ = false;
    bool shellHook_ = false;

    // session
    bool locked_ = false;
    bool displayOff_ = false;
    bool sleeping_ = false;
    bool remote_ = false;
    bool suspended_ = false;

    // foreground
    HWND fgWindow_ = nullptr;
    Foreground fgKind_ = Foreground::Other;
    HMONITOR fgMonitor_ = nullptr;
    HMONITOR fullscreenMonitor_ = nullptr;
    bool d3dFullscreen_ = false;
    double lastD3dCheck_ = 0.0;
    DWORD shellPid_ = 0;     // cache for Classify
    bool shellPidIsHost_ = false;

    // timers
    bool syncPending_ = false;
    bool pendingFull_ = false;
    UINT pollInterval_ = 0;
    DWORD lastInputTick_ = 0;
    double lastActivity_ = 0.0;

    // idle
    DWORD idleMs_ = 0;             // since the last mouse or keyboard input
    bool idle_ = false;            // ... for the configured idle time
    bool screenIdle_ = false;      // idle, and nothing keeps the display on (video, ...)
    bool syncedIdle_ = false;      // what the overlays were last synced with
    bool syncedScreenIdle_ = false;
    bool displayRequired_ = false;
    double lastDisplayCheck_ = 0.0;

    // cursor
    POINT lastCursor_{LONG_MIN, LONG_MIN};
    double lastCursorMove_ = 0.0;
    double lastCoverCheck_ = 0.0;
    double pausedUntil_ = 0.0;
    std::wstring pausedUntilText_;  // "14:35"
    double lastKeySelect_ = 0.0;
    bool shieldDismissed_ = false;  // the user moved the mouse; no shield until idle starts again
    bool shutDown_ = false;
};

}  // namespace tg
