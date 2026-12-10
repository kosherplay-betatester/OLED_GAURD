#include "Overlay.h"

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace tg {

namespace {

constexpr wchar_t kOverlayClass[] = L"OLEDGuard.Overlay";
constexpr int kCoverSize = 16;  // the flat colour is one tiny surface, stretched

// Test builds only: put the desktop overlay over the app windows, where what
// it draws can be measured in a screenshot.
#ifdef TG_TEST_DESKTOP_ON_TOP
constexpr bool kDesktopOnTop = true;
#else
constexpr bool kDesktopOnTop = false;
#endif

bool IsTaskbarAutoHide() {
    APPBARDATA abd{sizeof(abd)};
    return (SHAppBarMessage(ABM_GETSTATE, &abd) & ABS_AUTOHIDE) != 0;
}

bool HasClass(HWND hwnd, const wchar_t* a, const wchar_t* b = nullptr) {
    wchar_t cls[64] = L"";
    GetClassNameW(hwnd, cls, ARRAYSIZE(cls));
    return _wcsicmp(cls, a) == 0 || (b && _wcsicmp(cls, b) == 0);
}

// The window showing wallpaper and icons.
bool IsDesktopWindow(HWND hwnd) {
    return IsWindowVisible(hwnd) && HasClass(hwnd, L"Progman", L"WorkerW");
}

const wchar_t* TargetName(Target target) {
    static constexpr const wchar_t* kNames[] = {L"taskbar", L"desktop", L"screen"};
    return kNames[static_cast<int>(target)];
}

const wchar_t* StateName(int state) {
    static constexpr const wchar_t* kNames[] = {
        L"unknown",  L"shown",          L"no target", L"off",        L"suspended",
        L"taskbar hidden", L"auto-hide", L"monitor off", L"fullscreen", L"disabled",
        L"waiting for idle", L"graphics error", L"blocked (Explorer treats it as fullscreen)",
    };
    return kNames[state];
}

}  // namespace

bool Overlay::RegisterWindowClass(HINSTANCE inst) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = &Overlay::WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = kOverlayClass;
    return RegisterClassExW(&wc) != 0;
}

LRESULT CALLBACK Overlay::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        ValidateRect(hwnd, nullptr);
        return 0;
    case WM_CLOSE:
        return 0;  // the controller owns the overlay's lifetime
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool Overlay::Create(HINSTANCE inst) {
    // LAYERED + TRANSPARENT: the window is skipped by hit-testing, so clicks,
    // drags and tooltips go straight to whatever is underneath.
    // NOREDIRECTIONBITMAP: no GDI surface at all, DirectComposition only.
    DWORD exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW |
                    WS_EX_NOREDIRECTIONBITMAP;
    if (target_ != Target::Desktop || kDesktopOnTop) exStyle |= WS_EX_TOPMOST;  // the desktop one lives at the bottom
    hwnd_ = CreateWindowExW(exStyle, kOverlayClass, L"OLED Guard overlay", WS_POPUP, 0, 0, 0, 0,
                            nullptr, nullptr, inst, nullptr);
    if (!hwnd_) {
        Log(L"Overlay: CreateWindowEx failed, error %lu", GetLastError());
        return false;
    }
    SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);

    // A window that covers a whole monitor makes Explorer treat it as a
    // fullscreen ("rude") app and push the taskbar behind it. This property
    // tells Explorer's rude-window check to leave the window out.
#ifndef TG_TEST_NO_NONRUDE  // test builds leave it out to exercise the safety net in Sync
    SetPropW(hwnd_, L"NonRudeHWND", reinterpret_cast<HANDLE>(static_cast<INT_PTR>(1)));
#endif

    // Keep dimming while "peek at desktop" turns other windows into glass.
    const BOOL excludeFromPeek = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_EXCLUDED_FROM_PEEK, &excludeFromPeek,
                          sizeof(excludeFromPeek));
    return true;
}

void Overlay::Destroy() {
    ReleaseGraphics();
    if (hwnd_) {
        RemovePropW(hwnd_, L"NonRudeHWND");
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    visible_ = false;
}

void Overlay::ReleaseGraphics() {
    fx_.Release();
    cover_.Reset();
    coverSurface_.Reset();
    root_.Reset();
    top_.Reset();
    dcompTarget_.Reset();
    builtWidth_ = builtHeight_ = 0;
}

bool Overlay::Always(const Profile& p) const {
    switch (target_) {
    case Target::Taskbar: return p.On(Guard::TaskbarAlways);
    case Target::Desktop: return p.On(Guard::DesktopAlways);
    case Target::Screen: break;
    }
    return false;
}

bool Overlay::IdleGuard(const Profile& p) const {
    switch (target_) {
    case Target::Taskbar: return p.On(Guard::TaskbarIdle);
    case Target::Desktop: return p.On(Guard::DesktopIdle);
    case Target::Screen: return p.On(Guard::ScreenIdle);
    }
    return false;
}

void Overlay::Sync(const FrameContext& ctx) {
    if (!hwnd_) return;
    if (target_ == Target::Taskbar && ctx.full && IsWindow(taskbar_)) autoHide_ = IsTaskbarAutoHide();

    RECT rc{};
    const State state = Evaluate(ctx, rc);
    if (visible_ && target_ != Target::Taskbar) {
        if (state == State::Fullscreen && ctx.now - shownAt_ < 0.5) {
            ++flaps_;  // "fullscreen" right after we appeared: probably us
            if (flaps_ >= 8 && !blocked_) {
                blocked_ = true;
                blockedVersion_ = ctx.settingsVersion;
            } else if (flaps_ >= 3 && !inset_) {
                inset_ = true;
                Log(L"Overlay %s: Explorer treats it as fullscreen, leaving one pixel row free",
                    TargetName(target_));
            }
        } else if (ctx.now - shownAt_ > 3.0) {
            flaps_ = 0;
        }
    }
    if (state != State::Shown) {
        Hide(ctx.now);
        if (state == State::Off) ReleaseGraphics();  // not selected: give the surfaces back
        SetState(state);
        return;
    }

    const int width = rc.right - rc.left;
    const int height = rc.bottom - rc.top;
    if (!EqualRect(&rc, &rect_)) {
        SetWindowPos(hwnd_, nullptr, rc.left, rc.top, width, height,
                     SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER);
        rect_ = rc;
        Log(L"Overlay %s: placed at (%ld,%ld) %dx%d", TargetName(target_), rc.left, rc.top, width,
            height);
    }

    if (!EnsureGraphics(width, height, ctx, ctx.settings->For(monitorName_))) {
        ReleaseGraphics();
        Hide(ctx.now);
        SetState(State::GraphicsError);
        return;
    }

    if (!visible_) {
        // Always come in softly: start lifted and let Tick fade everything in.
        lifted_ = true;
        delayOnRelease_ = false;
        redimAt_ = 0.0;
        rootFade_.Set(0.0f);
        rootFade_.Apply(gfx_, root_.Get(), ctx.now);
        coverFade_.Set(0.0f);
        if (cover_) coverFade_.Apply(gfx_, cover_.Get(), ctx.now);
        gfx_.Commit();
        if (target_ == Target::Screen) {
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        visible_ = true;
        shownAt_ = ctx.now;
    }

    switch (target_) {
    case Target::Taskbar:
        EnsureAboveTaskbar();
        break;
    case Target::Desktop: {
        if (kDesktopOnTop) break;
        EnsureAboveDesktop();
        const bool covered = DesktopCovered();
        if (covered != covered_) {
            covered_ = covered;
            Log(L"Overlay desktop %s: %s", monitorName_.c_str(),
                covered ? L"behind a maximised window, animation frozen" : L"in view");
        }
        break;
    }
    case Target::Screen:
        EnsureAboveTaskbars();
        break;
    }
    SetState(State::Shown);
}

Overlay::State Overlay::Evaluate(const FrameContext& ctx, RECT& rc) {
    const Settings& s = *ctx.settings;
    if (ctx.suspended) return State::Suspended;

    if (target_ == Target::Taskbar) {
        if (!taskbar_ || !IsWindow(taskbar_)) return State::NoTarget;
        if (!IsWindowVisible(taskbar_) || !GetWindowRect(taskbar_, &rc) || IsRectEmpty(&rc)) {
            return State::TaskbarHidden;
        }
        const HMONITOR monitor = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
        if (monitor != monitor_ || ctx.full || monitorName_.empty()) {
            monitor_ = monitor;
            monitorName_ = MonitorName(monitor);
        }
    } else {
        MONITORINFO mi{sizeof(mi)};
        if (!monitor_ || !GetMonitorInfoW(monitor_, &mi)) return State::NoTarget;
        rc = mi.rcMonitor;
        if (inset_) rc.bottom -= 1;
        if (ctx.full || monitorName_.empty()) monitorName_ = MonitorName(monitor_);
        if (blocked_ && blockedVersion_ != ctx.settingsVersion) {  // settings changed: try again
            blocked_ = false;
            flaps_ = 0;
        }
        if (blocked_) return State::Blocked;
    }

    const Profile& p = s.For(monitorName_);
    if (!Always(p) && !IdleGuard(p) && !Covers(p)) return State::Off;
    if (!s.MonitorEnabled(monitorName_)) return State::MonitorOff;

    if (target_ == Target::Taskbar) {
        if (autoHide_) return State::AutoHide;
        // While a fullscreen app, game or video is active on the taskbar's
        // monitor, Explorer takes the taskbar out of the topmost band so it ends
        // up behind that window. That flag is Explorer's own verdict on "is the
        // taskbar showing". The foreground check covers the moments before
        // Explorer has reacted and apps it does not classify.
        const bool onTop = (GetWindowLongPtrW(taskbar_, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        if (!onTop) return State::Fullscreen;
    }
    if (ctx.IsFullscreen(monitor_)) return State::Fullscreen;

    // Switched off, paused, or an idle guard with the user at the keyboard:
    // stay away once the fade-out has finished.
    if (!visible_) {
        if (!ctx.userEnabled) return State::Disabled;
        const bool idleNow =
            IdleGuard(p) && (target_ == Target::Screen ? ctx.screenIdle : ctx.idle);
        if (!Always(p) && !Covers(p) && !idleNow) return State::Waiting;
    }
    return State::Shown;
}

bool Overlay::EnsureGraphics(int width, int height, const FrameContext& ctx, const Profile& p) {
    if (!gfx_.Ensure()) return false;
    if (generation_ != gfx_.Generation()) {
        ReleaseGraphics();
        generation_ = gfx_.Generation();
    }

    if (!dcompTarget_) {
        IDCompositionDesktopDevice* device = gfx_.Dcomp();
        HRESULT hr = device->CreateTargetForHwnd(hwnd_, TRUE, &dcompTarget_);
        if (SUCCEEDED(hr)) hr = device->CreateVisual(&top_);
        if (SUCCEEDED(hr)) hr = device->CreateVisual(&root_);
        if (SUCCEEDED(hr)) hr = top_->AddVisual(root_.Get(), FALSE, nullptr);
        if (SUCCEEDED(hr)) hr = dcompTarget_->SetRoot(top_.Get());
        if (FAILED(hr)) {
            Log(L"Overlay: creating the composition target failed, hr=0x%08X",
                static_cast<unsigned>(hr));
            return false;
        }
        rootFade_.Apply(gfx_, root_.Get(), ctx.now);
    }

    // An idle-only guard shows one plain dim; so does the screen saver, and so
    // does everything while Windows animations are off.
    const Effect effect =
        (ctx.animations && Always(p)) ? p.effect : Effect::Static;
    const bool stale = !fx_.Built() || builtWidth_ != width || builtHeight_ != height ||
                       builtVersion_ != ctx.settingsVersion || builtEffect_ != effect;
    if (stale) {
        Profile look = p;
        if (target_ == Target::Screen) look.baseDim = p.idleDim;  // its one layer is the idle dim
        root_->RemoveAllVisuals();
        if (!fx_.Build(width, height, look, effect, ctx.now)) return false;
        if (FAILED(root_->AddVisual(fx_.Visual(), FALSE, nullptr))) return false;
        if (!EnsureCover(width, height, p)) return false;
        builtWidth_ = width;
        builtHeight_ = height;
        builtVersion_ = ctx.settingsVersion;
        builtEffect_ = effect;
        gfx_.MarkDirty();

        // So screenshots and recordings show the normal screen.
        if (captureExcluded_ != ctx.excludeFromCapture) {
            captureExcluded_ = ctx.excludeFromCapture;
            if (!SetWindowDisplayAffinity(hwnd_,
                                          captureExcluded_ ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE)) {
                // Needs Windows 10 2004+. Older builds capture the dimmed screen.
                Log(L"Overlay: capture exclusion unavailable, error %lu", GetLastError());
            }
        }
    }
    return true;
}

// "Hide desktop": one flat colour under the dim layers. Its opacity is faded
// by Tick.
bool Overlay::EnsureCover(int width, int height, const Profile& p) {
    if (!Covers(p)) return true;  // an existing cover is faded out by Tick
    IDCompositionDesktopDevice* device = gfx_.Dcomp();

    if (!cover_) {
        HRESULT hr = device->CreateVisual(&cover_);
        if (SUCCEEDED(hr)) hr = top_->AddVisual(cover_.Get(), FALSE, root_.Get());  // below the dim
        if (SUCCEEDED(hr)) {
            hr = cover_->SetBitmapInterpolationMode(
                DCOMPOSITION_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        }
        if (SUCCEEDED(hr)) hr = cover_->SetBorderMode(DCOMPOSITION_BORDER_MODE_HARD);
        if (FAILED(hr)) {
            cover_.Reset();
            return false;
        }
        coverSurface_.Reset();
        coverFade_.Set(0.0f);
        SetVisualOpacity(cover_.Get(), 0.0f);
    }
    if (!coverSurface_ || coverColor_ != p.coverColor) {
        const uint32_t pixel = 0xFF000000u | (static_cast<uint32_t>(GetRValue(p.coverColor)) << 16) |
                               (static_cast<uint32_t>(GetGValue(p.coverColor)) << 8) |
                               GetBValue(p.coverColor);
        const std::vector<uint32_t> px(static_cast<size_t>(kCoverSize) * kCoverSize, pixel);
        coverSurface_ = gfx_.MakeSurface(kCoverSize, kCoverSize, px.data());
        if (!coverSurface_ || FAILED(cover_->SetContent(coverSurface_.Get()))) return false;
        coverColor_ = p.coverColor;
    }
    cover_->SetTransform(D2D1::Matrix3x2F::Scale(static_cast<float>(width) / kCoverSize,
                                                  static_cast<float>(height) / kCoverSize));
    gfx_.MarkDirty();
    return true;
}

bool Overlay::Tick(const FrameContext& ctx) {
    if (!visible_ || !root_) return false;
    const Settings& s = *ctx.settings;
    const Profile& p = s.For(monitorName_);
    const double now = ctx.now;
    const bool always = Always(p);
    const bool idleNow = IdleGuard(p) && (target_ == Target::Screen ? ctx.screenIdle : ctx.idle);

    // The user needs to see what is underneath. Nobody is there while idle.
    bool userLift = false;
    if (!ctx.idle) {
        if (target_ == Target::Taskbar) {
            bool hover = false;
            if (ctx.cursorValid) {
                const int zone = MulDiv(kProximityDip, static_cast<int>(GetDpiForWindow(hwnd_)), 96);
                RECT area = rect_;
                InflateRect(&area, zone, zone);
                hover = PtInRect(&area, ctx.cursor) != FALSE;
            }
            const bool shellUi =
                ctx.focusTaskbar == taskbar_ ||
                (ctx.flyoutOpen && (!ctx.flyoutMonitor || ctx.flyoutMonitor == monitor_));
            const bool flash = s.liftOnFlash && now < flashUntil_;
            userLift = hover || shellUi || flash;
        } else if (target_ == Target::Desktop) {
            // Not while the desktop is hidden on purpose.
            userLift = ctx.cursorOnDesktop && ctx.cursorMonitor == monitor_ && !Covers(p);
        }
    }
    // The whole-screen saver darkens the monitor evenly, so everything below
    // it steps aside (and stops animating) while it is up.
    const bool underSaver =
        target_ != Target::Screen && p.On(Guard::ScreenIdle) && ctx.screenIdle;
    // An idle-only guard while the user is at the keyboard.
    const bool waiting = !always && !idleNow;
    const bool lift = !ctx.userEnabled || userLift || underSaver || waiting;

    if (lift) {
        redimAt_ = 0.0;
        if (userLift) delayOnRelease_ = true;
        if (!lifted_) {
            lifted_ = true;
            if (!ctx.userEnabled) {
                rootFade_.Go(0.0f, s.fadeInMs / 1000.0, Ease::InOut, now);  // switching off is gentle
            } else if (userLift || waiting) {
                rootFade_.Go(0.0f, s.fadeOutMs / 1000.0, Ease::Out, now);  // out of the user's way
            } else {
                rootFade_.Go(0.0f, kIdleFadeSeconds, Ease::InOut, now);  // while the saver comes in
            }
            rootFade_.Apply(gfx_, root_.Get(), now);
        }
    } else if (lifted_) {
        if (redimAt_ == 0.0) redimAt_ = now + (delayOnRelease_ ? s.redimDelayMs / 1000.0 : 0.0);
        if (now >= redimAt_) {
            lifted_ = false;
            delayOnRelease_ = false;
            redimAt_ = 0.0;
            // An idle guard creeps in slowly; the everyday dim returns quickly.
            rootFade_.Go(1.0f, always ? s.fadeInMs / 1000.0 : kIdleFadeSeconds, Ease::InOut, now);
            rootFade_.Apply(gfx_, root_.Get(), now);
        }
    }

    // "Hide desktop" colour.
    if (cover_) {
        const float wanted =
            (Covers(p) && ctx.userEnabled) ? static_cast<float>(p.coverOpacity) / 100.0f : 0.0f;
        if (coverFade_.Target() != wanted) {
            coverFade_.Go(wanted, s.fadeInMs / 1000.0, Ease::InOut, now);
            coverFade_.Apply(gfx_, cover_.Get(), now);
        }
    }
    const bool coverFading = cover_ && !coverFade_.Done(now);
    const bool coverGone = !cover_ || (!coverFading && coverFade_.Target() == 0.0f);

    const bool fading = !rootFade_.Done(now);
    const bool dimGone = lifted_ && !fading;
    if (dimGone && coverGone && (!ctx.userEnabled || waiting)) {
        // Nothing left to show: take the window off the screen altogether.
        Hide(now);
        SetState(ctx.userEnabled ? State::Waiting : State::Disabled);
        return false;
    }

    // Animate only what someone can see. (A frozen dim still dims.)
    fx_.SetActive(!dimGone && !covered_, now);

    // The idle dim: slow in, quick (but smooth) out on the first input. An
    // idle-only guard is nothing but that deep layer.
    if (target_ != Target::Screen) {
        if (always) {
            fx_.SetDeep(idleNow, idleNow ? kIdleFadeSeconds : s.fadeInMs / 1000.0, now);
        } else {
            fx_.SetDeep(true, 0.0, now);
        }
    }
    const bool transition = fx_.Tick(now);

    return userLift || fading || coverFading || transition || redimAt_ != 0.0;
}

// The taskbar re-raises itself inside the topmost band now and then. Only
// touch the z-order when it actually ended up above us.
void Overlay::EnsureAboveTaskbar() {
    HWND above = taskbar_;
    for (int i = 0; i < 512; ++i) {
        above = GetWindow(above, GW_HWNDPREV);
        if (!above) break;
        if (above == hwnd_) return;
    }
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

// The screen saver must also cover the taskbars: raise it if one got above.
void Overlay::EnsureAboveTaskbars() {
    HWND above = hwnd_;
    for (int i = 0; i < 256; ++i) {
        above = GetWindow(above, GW_HWNDPREV);
        if (!above) return;
        if (IsWindowVisible(above) && HasClass(above, L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd")) {
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            return;
        }
    }
}

// The desktop overlay belongs directly above the window(s) showing wallpaper
// and icons, so every app window stays above it and is never dimmed.
void Overlay::EnsureAboveDesktop() {
    const UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    HWND shell = GetShellWindow();
    if (!shell) shell = FindWindowW(L"Progman", nullptr);
    if (!shell) {
        SetWindowPos(hwnd_, HWND_BOTTOM, 0, 0, 0, 0, flags);
        return;
    }

    // Climb from the shell's desktop window through the desktop windows right
    // above it (wallpaper hosts) up to the first app window.
    const HWND fg = GetForegroundWindow();
    HWND top = shell;
    bool selfAbove = false;       // we are already between `top` and the apps
    bool fgInGroup = fg == shell;
    HWND w = shell;
    for (int i = 0; i < 4096 && (w = GetWindow(w, GW_HWNDPREV)) != nullptr; ++i) {
        if (w == hwnd_) {
            selfAbove = true;
            continue;
        }
        if (!IsWindowVisible(w) || HasClass(w, kOverlayClass)) continue;
        if (!IsDesktopWindow(w)) break;
        top = w;
        selfAbove = false;
        fgInGroup |= w == fg;
    }

    // "Show desktop" can raise a desktop window over the app windows: follow it.
    if (fg && !fgInGroup && IsDesktopWindow(fg)) {
        for (HWND above = fg; (above = GetWindow(above, GW_HWNDPREV)) != nullptr;) {
            if (above == hwnd_) return;
        }
        const HWND after = GetWindow(fg, GW_HWNDPREV);
        SetWindowPos(hwnd_, after ? after : HWND_TOP, 0, 0, 0, 0, flags);
        return;
    }

    if (selfAbove) return;
    const HWND after = GetWindow(top, GW_HWNDPREV);  // insert between this one and `top`
    SetWindowPos(hwnd_, after ? after : HWND_TOP, 0, 0, 0, 0, flags);
}

namespace {

struct CoverProbe {
    HWND self;
    RECT work;
    bool covered;
};

BOOL CALLBACK CoverProc(HWND hwnd, LPARAM param) {
    auto* probe = reinterpret_cast<CoverProbe*>(param);
    if (hwnd == probe->self) return FALSE;  // everything further down is behind the overlay
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
    // Click-through and see-through helpers (other overlays) hide nothing.
    if (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & (WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_NOACTIVATE)) {
        return TRUE;
    }
    RECT r{};
    if (!GetWindowRect(hwnd, &r) || r.left > probe->work.left || r.top > probe->work.top ||
        r.right < probe->work.right || r.bottom < probe->work.bottom) {
        return TRUE;
    }
    DWORD cloaked = 0;  // other virtual desktops, suspended store apps
    DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    if (cloaked || IsDesktopWindow(hwnd)) return TRUE;
    probe->covered = true;
    return FALSE;
}

}  // namespace

// True when a window above the overlay fills the monitor's whole work area:
// nobody can see the desktop, so there is no point animating its dim.
bool Overlay::DesktopCovered() const {
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(monitor_, &mi)) return false;
    CoverProbe probe{hwnd_, mi.rcWork, false};
    EnumWindows(&CoverProc, reinterpret_cast<LPARAM>(&probe));  // top to bottom
    return probe.covered;
}

void Overlay::Hide(double now) {
    if (!visible_) return;
    ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
    fx_.SetActive(false, now);
}

void Overlay::SetState(State state) {
    if (state == state_) return;
    state_ = state;
    Log(L"Overlay %s %s: %s", TargetName(target_), monitorName_.c_str(),
        StateName(static_cast<int>(state)));
}

}  // namespace tg
