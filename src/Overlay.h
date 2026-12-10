#pragma once

#include "Common.h"
#include "Effects.h"
#include "Graphics.h"
#include "Settings.h"

namespace tg {

// What an overlay darkens.
enum class Target {
    Taskbar,  // sits exactly on one taskbar, above it
    Desktop,  // one monitor's wallpaper and icons: above the desktop, below every app window
    Screen,   // one whole monitor, above everything: the idle screen saver
};

// Everything an overlay needs to know about the world, gathered once by the
// App for all overlays.
struct FrameContext {
    double now = 0.0;
    const Settings* settings = nullptr;
    bool animations = true;          // Windows "Animation effects" (off: every dim stays still)
    unsigned settingsVersion = 0;    // bumped on every settings change
    bool full = false;               // also re-read state that needs a call into Explorer
    bool excludeFromCapture = true;  // keep the dim out of screenshots and recordings

    bool userEnabled = true;  // on, and not paused from the tray
    bool suspended = false;   // locked, display off, sleeping or remote session

    HWND focusTaskbar = nullptr;       // taskbar holding keyboard focus (Win+T)
    bool flyoutOpen = false;           // Start, Search, Task View, Quick Settings, ...
    HMONITOR flyoutMonitor = nullptr;  // where it is (null: unknown, lift everywhere)

    POINT cursor{};
    bool cursorValid = false;
    bool cursorOnDesktop = false;  // moving over bare wallpaper / desktop icons
    HMONITOR cursorMonitor = nullptr;

    bool idle = false;        // no mouse or keyboard input for the configured time
    bool screenIdle = false;  // idle, and nothing (video, presentation) keeps the display on

    // Monitors covered by a fullscreen app, game or video.
    HMONITOR fullscreen[8]{};
    int fullscreenCount = 0;
    void AddFullscreen(HMONITOR monitor) {
        if (monitor && !IsFullscreen(monitor) && fullscreenCount < 8) {
            fullscreen[fullscreenCount++] = monitor;
        }
    }
    bool IsFullscreen(HMONITOR monitor) const {
        for (int i = 0; i < fullscreenCount; ++i) {
            if (fullscreen[i] == monitor) return true;
        }
        return false;
    }
};

// One click-through, darken-only window: on a taskbar, over a monitor's
// desktop, or over a whole monitor.
class Overlay {
public:
    // `taskbar` for Target::Taskbar, `monitor` for the other two.
    Overlay(Graphics& gfx, Target target, HWND taskbar, HMONITOR monitor)
        : gfx_(gfx), target_(target), taskbar_(taskbar), monitor_(monitor), fx_(gfx) {}
    ~Overlay() { Destroy(); }
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;

    static bool RegisterWindowClass(HINSTANCE inst);

    bool Create(HINSTANCE inst);
    void Destroy();

    Target Kind() const { return target_; }
    HWND Taskbar() const { return taskbar_; }
    bool Visible() const { return visible_; }

    // Position, hard visibility (target gone, auto-hide, fullscreen, ...) and
    // z-order. Event-driven.
    void Sync(const FrameContext& ctx);
    // Soft behaviour: hover, flyouts, flash, pause and idle fades. Called from
    // the cursor poll. Returns true while something is in transition.
    bool Tick(const FrameContext& ctx);

    // An app flashed its taskbar button: lift the dim until `until`.
    void Flash(double until) { flashUntil_ = until; }

    // Drops everything tied to the graphics devices (before a device reset).
    void ReleaseGraphics();

private:
    enum class State {
        Unknown,
        Shown,
        NoTarget,
        Off,
        Suspended,
        TaskbarHidden,
        AutoHide,
        MonitorOff,
        Fullscreen,
        Disabled,
        Waiting,
        GraphicsError,
        Blocked,
    };

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);

    State Evaluate(const FrameContext& ctx, RECT& rc);
    bool EnsureGraphics(int width, int height, const FrameContext& ctx, const Profile& profile);
    bool EnsureCover(int width, int height, const Profile& profile);
    void EnsureAboveTaskbar();
    void EnsureAboveDesktop();
    void EnsureAboveTaskbars();
    bool DesktopCovered() const;
    void Hide(double now);
    void SetState(State state);

    // This target's "always" guard, its idle guard, and whether either is on.
    bool Always(const Profile& profile) const;
    bool IdleGuard(const Profile& profile) const;
    bool Covers(const Profile& profile) const {  // "Hide desktop"
        return target_ == Target::Desktop && profile.hideDesktop;
    }

    Graphics& gfx_;
    Target target_;
    HWND hwnd_ = nullptr;
    HWND taskbar_ = nullptr;
    RECT rect_{};
    HMONITOR monitor_ = nullptr;
    std::wstring monitorName_;
    bool visible_ = false;
    bool autoHide_ = false;
    bool covered_ = false;  // Desktop: a maximised window hides the whole desktop

    // Safety net: if showing a monitor-sized overlay makes Explorer report a
    // fullscreen app (so we hide, so it stops, so we show ...), first leave one
    // pixel row uncovered, then give up until the settings change.
    double shownAt_ = 0.0;
    int flaps_ = 0;
    bool inset_ = false;
    bool blocked_ = false;
    unsigned blockedVersion_ = 0;
    State state_ = State::Unknown;

    // graphics:  top_ > [cover_ (flat colour)] + root_ > effect layers
    unsigned generation_ = 0;
    unsigned builtVersion_ = ~0u;
    Effect builtEffect_ = Effect::Static;
    int builtWidth_ = 0;
    int builtHeight_ = 0;
    bool captureExcluded_ = false;
    ComPtr<IDCompositionTarget> dcompTarget_;
    ComPtr<IDCompositionVisual2> top_;
    ComPtr<IDCompositionVisual2> root_;
    ComPtr<IDCompositionVisual2> cover_;
    ComPtr<IDCompositionSurface> coverSurface_;
    COLORREF coverColor_ = 0;
    EffectTree fx_;

    // soft state: root opacity 1 = dimming, 0 = lifted (full brightness)
    Fade rootFade_;
    Fade coverFade_;
    bool lifted_ = true;
    bool delayOnRelease_ = false;  // the lift involved the user: wait before re-dimming
    double redimAt_ = 0.0;
    double flashUntil_ = 0.0;
};

}  // namespace tg
