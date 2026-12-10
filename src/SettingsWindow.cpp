#include "SettingsWindow.h"

#include "../res/resource.h"
#include "Theme.h"

#include <commctrl.h>
#include <commdlg.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace tg {

namespace {

constexpr wchar_t kSettingsClass[] = L"OLEDGuard.Settings";
constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;

// Layout, in DIPs.
constexpr float kWidth = 880.0f;
constexpr float kMargin = 28.0f;
constexpr float kColumnGap = 32.0f;
constexpr float kPreviewHeight = 56.0f;
constexpr float kPreviewRadius = 8.0f;

enum Id {
    kIdEffect = 1,
    kIdBaseDim,
    kIdBandWidth,
    kIdDarkness,
    kIdCycle,
    kIdDirection,
    kIdFadeOut,
    kIdFadeIn,
    kIdRedim,
    kIdIdleAfter,
    kIdIdleLevel,
    kIdFlash,
    kIdCapture,
    kIdAutoStart,
    kIdPage,
    kIdSelect,  // which monitor is being edited
    kIdPerMonitor,
    kIdHideDesktop,
    kIdCoverColor,
    kIdCoverOpacity,
    kIdHidePointer,
    kIdAutoUpdate,
    kIdApply,  // buttons
    kIdRestore,
    kIdCheckUpdate,
    kIdUpdateNow,
    kIdGuard = 40,     // + Guard
    kIdMonitor = 100,  // + index into monitors_
};

enum Page { kPageProtect = 0, kPageLook, kPageUpdates, kPageCount };

D2D1_COLOR_F Rgb(uint32_t rgb, float alpha = 1.0f) {
    return D2D1::ColorF(rgb, alpha);
}

D2D1_COLOR_F Faded(D2D1_COLOR_F color, float alpha) {
    color.a *= alpha;
    return color;
}

COLORREF ToColorRef(const D2D1_COLOR_F& c) {
    return RGB(static_cast<int>(c.r * 255.0f + 0.5f), static_cast<int>(c.g * 255.0f + 0.5f),
               static_cast<int>(c.b * 255.0f + 0.5f));
}

bool Contains(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

std::wstring Printf(_Printf_format_string_ const wchar_t* fmt, ...) {
    wchar_t text[200];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(text, _TRUNCATE, fmt, ap);
    va_end(ap);
    return text;
}

}  // namespace

SettingsWindow::SettingsWindow(HINSTANCE inst, SettingsHost& host)
    : inst_(inst), host_(host), preview_(host.GetGraphics()) {}

SettingsWindow::~SettingsWindow() {
    Close();
}

void SettingsWindow::Show() {
    if (hwnd_) {
        if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(hwnd_);
        return;
    }

    WNDCLASSEXW wc{sizeof(wc)};
    if (!GetClassInfoExW(inst_, kSettingsClass, &wc)) {
        wc = {sizeof(wc)};
        wc.lpfnWndProc = &SettingsWindow::WndProc;
        wc.hInstance = inst_;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(inst_, MAKEINTRESOURCEW(IDI_APP));
        wc.lpszClassName = kSettingsClass;
        if (!RegisterClassExW(&wc)) return;
    }

    hwnd_ = CreateWindowExW(0, kSettingsClass, L"OLED Guard", kStyle, CW_USEDEFAULT,
                            CW_USEDEFAULT, 400, 300, nullptr, nullptr, inst_, this);
    if (!hwnd_) return;

    dpi_ = GetDpiForWindow(hwnd_);
    draft_ = host_.GetSettings();
    autoStart_ = draftAutoStart_ = GetAutoStart();
    modal_ = false;
    hover_ = focus_ = drag_ = -1;
    focusVisible_ = false;
    ApplyTheme();
    Layout();
    ResizeToLayout();
    UpdateState();
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
}

void SettingsWindow::Close() {
    if (hwnd_) DestroyWindow(hwnd_);
}

void SettingsWindow::Refresh() {
    if (!hwnd_) return;
    ApplyTheme();
    const float oldHeight = clientHeight_;
    const size_t oldCount = widgets_.size();
    Layout();
    if (oldHeight != clientHeight_) ResizeToLayout();
    if (oldCount != widgets_.size()) hover_ = focus_ = drag_ = -1;
    const bool autoStart = GetAutoStart();
    if (draftAutoStart_ == autoStart_) draftAutoStart_ = autoStart;  // not touched by the user
    autoStart_ = autoStart;
    UpdateState();
}

void SettingsWindow::UpdateStatusChanged() {
    if (hwnd_) UpdateState(false);
}

void SettingsWindow::ReleaseGraphics() {
    preview_.Release();
    previewRoot_.Reset();
    target_.Reset();
}

void SettingsWindow::ApplyTheme() {
    dark_ = AppsUseDarkTheme();
    taskbarDark_ = TaskbarUsesDarkTheme();
    if (dark_) {
        colors_ = {Rgb(0x202020),       Rgb(0xFFFFFF),       Rgb(0xFFFFFF, 0.62f),
                   Rgb(0x2D2D2D),       Rgb(0xFFFFFF, 0.10f), Rgb(0x60CDFF),
                   Rgb(0x000000),       Rgb(0xFFFFFF, 0.34f), Rgb(0x454545)};
    } else {
        colors_ = {Rgb(0xF3F3F3),       Rgb(0x1A1A1A),       Rgb(0x000000, 0.62f),
                   Rgb(0xFBFBFB),       Rgb(0x000000, 0.12f), Rgb(0x005FB8),
                   Rgb(0xFFFFFF),       Rgb(0x000000, 0.40f), Rgb(0xFFFFFF)};
    }
    if (hwnd_) ApplyTitleBarTheme(hwnd_, dark_, ToColorRef(colors_.bg));
}

void SettingsWindow::Layout() {
    monitors_ = EnumMonitors();
    if (selected_ >= monitors_.size()) selected_ = 0;

    // The window keeps one size: tall enough for the tallest page.
    float bottom = 0.0f;
    for (int page = 0; page < kPageCount; ++page) {
        if (page != page_) bottom = std::max(bottom, LayoutPage(page));
    }
    bottom = std::max(bottom, LayoutPage(page_));

    // Under every page: restore on the left, apply on the right.
    const float right = kWidth - kMargin;
    const float y = bottom + 6.0f;
    {
        Widget w{Kind::Button, kIdRestore};
        w.rect = D2D1::RectF(kMargin, y, kMargin + 176.0f, y + 34.0f);
        w.label = L"Restore defaults\x2026";
        widgets_.push_back(std::move(w));
    }
    {
        Widget w{Kind::Button, kIdApply};
        w.rect = D2D1::RectF(right - 132.0f, y, right, y + 34.0f);
        w.label = L"Apply";
        w.primary = true;
        widgets_.push_back(std::move(w));
    }
    pendingRect_ = D2D1::RectF(kMargin + 196.0f, y, right - 148.0f, y + 34.0f);
    clientHeight_ = y + 34.0f + kMargin - 6.0f;
}

Profile& SettingsWindow::P() const {
    if (draft_.perMonitor && selected_ < monitors_.size()) {
        return draft_.Edit(monitors_[selected_].name);
    }
    return draft_.common;
}

float SettingsWindow::LayoutPage(int page) {
    widgets_.clear();
    headers_.clear();
    hints_.clear();
    lines_.clear();
    statusRect_ = {};
    const Settings& s = draft_;

    const float right = kWidth - kMargin;
    const float columnWidth = (kWidth - 2.0f * kMargin - kColumnGap) / 2.0f;
    float y = kMargin;
    previewRect_ = D2D1::RectF(kMargin, y, right, y + kPreviewHeight);
    y += kPreviewHeight + 16.0f;
    readoutRect_ = D2D1::RectF(kMargin, y, right, y + 24.0f);
    y += 26.0f;
    noteRect_ = D2D1::RectF(kMargin, y, right, y + 18.0f);
    y += 18.0f + 18.0f;

    // Pages on the left. With separate settings per monitor: the monitor being
    // edited on the right.
    {
        Widget w{Kind::Segments, kIdPage};
        w.rect = D2D1::RectF(kMargin, y, kMargin + columnWidth, y + 34.0f);
        w.options = {L"Protect", L"Look and timing", L"Updates"};
        widgets_.push_back(std::move(w));
    }
    if (s.perMonitor && monitors_.size() > 1) {
        Widget w{Kind::Segments, kIdSelect};
        w.rect = D2D1::RectF(kMargin + columnWidth + kColumnGap, y, right, y + 34.0f);
        for (size_t i = 0; i < monitors_.size(); ++i) w.options.push_back(Printf(L"Display %zu", i + 1));
        widgets_.push_back(std::move(w));
    }
    y += 34.0f + 22.0f;

    float x0 = kMargin;
    float cy = y;
    const auto header = [&](const wchar_t* text) {
        headers_.push_back({text, D2D1::RectF(x0, cy, x0 + columnWidth, cy + 22.0f)});
        cy += 32.0f;
    };
    const auto segments = [&](int id, const wchar_t* label,
                              std::vector<std::wstring> options) {
        Widget w{Kind::Segments, id};
        const float height = *label ? 56.0f : 34.0f;
        w.rect = D2D1::RectF(x0, cy, x0 + columnWidth, cy + height);
        w.label = label;
        w.options = std::move(options);
        widgets_.push_back(std::move(w));
        cy += height + 14.0f;
    };
    const auto slider = [&](int id, const wchar_t* label, int min, int max, int step) {
        Widget w{Kind::Slider, id};
        w.rect = D2D1::RectF(x0, cy, x0 + columnWidth, cy + 46.0f);
        w.label = label;
        w.min = min;
        w.max = max;
        w.step = step;
        widgets_.push_back(std::move(w));
        cy += 52.0f;
    };
    const auto check = [&](int id, std::wstring label) {
        Widget w{Kind::Check, id};
        w.rect = D2D1::RectF(x0, cy, x0 + columnWidth, cy + 26.0f);
        w.label = std::move(label);
        widgets_.push_back(std::move(w));
        cy += 32.0f;
    };

    float bottom = cy;
    if (page == kPageProtect) {
        // What is dimmed and when: one column per area.
        header(L"Dim");
        const float cell = (right - kMargin) / 3.0f;
        static constexpr int kGrid[2][3] = {
            {static_cast<int>(Guard::TaskbarAlways), static_cast<int>(Guard::DesktopAlways),
             static_cast<int>(Guard::ScreenIdle)},
            {static_cast<int>(Guard::TaskbarIdle), static_cast<int>(Guard::DesktopIdle), -1}};
        for (int row = 0; row < 2; ++row) {
            for (int col = 0; col < 3; ++col) {
                if (kGrid[row][col] < 0) continue;
                Widget w{Kind::Check, kIdGuard + kGrid[row][col]};
                w.rect = D2D1::RectF(kMargin + cell * col, cy + 32.0f * row,
                                     kMargin + cell * (col + 1) - 16.0f, cy + 32.0f * row + 26.0f);
                w.label = GuardName(static_cast<Guard>(kGrid[row][col]));
                widgets_.push_back(std::move(w));
            }
        }
        hints_.push_back({L"Covers apps too. Pauses for video.",
                          D2D1::RectF(kMargin + cell * 2.0f + 30.0f, cy + 30.0f, right, cy + 50.0f)});
        cy += 64.0f + 4.0f;
        hints_.push_back({L"Desktop = wallpaper and icons, behind your windows.  Idle = no mouse or "
                          L"keyboard input (see Look and timing).",
                          D2D1::RectF(kMargin, cy, right, cy + 18.0f)});
        cy += 18.0f + 18.0f;

        // Hide desktop: on/off, colour, opacity.
        header(L"Hide desktop");
        {
            Widget w{Kind::Check, kIdHideDesktop};
            w.rect = D2D1::RectF(kMargin, cy + 10.0f, kMargin + cell - 16.0f, cy + 36.0f);
            w.label = L"Cover it with a colour";
            widgets_.push_back(std::move(w));
        }
        {
            Widget w{Kind::Color, kIdCoverColor};
            w.rect = D2D1::RectF(kMargin + cell, cy + 6.0f, kMargin + cell * 2.0f - 40.0f, cy + 40.0f);
            w.label = L"Colour";
            widgets_.push_back(std::move(w));
        }
        {
            Widget w{Kind::Slider, kIdCoverOpacity};
            w.rect = D2D1::RectF(kMargin + cell * 2.0f, cy, right, cy + 46.0f);
            w.label = L"Opacity";
            w.min = 5;
            w.max = 100;
            w.step = 1;
            widgets_.push_back(std::move(w));
        }
        cy += 46.0f + 20.0f;

        const float top = cy;
        header(L"Monitors");
        for (size_t i = 0; i < monitors_.size(); ++i) {
            const MonitorEntry& m = monitors_[i];
            check(kIdMonitor + static_cast<int>(i),
                  Printf(L"Display %zu  \x2022  %ld \x00D7 %ld%s", i + 1, m.rect.right - m.rect.left,
                         m.rect.bottom - m.rect.top, m.primary ? L"  \x2022  primary" : L""));
        }
        check(kIdPerMonitor, L"Separate settings for each monitor");
        bottom = cy;

        x0 = kMargin + columnWidth + kColumnGap;
        cy = top;
        header(L"General");
        check(kIdFlash, L"Lift the dim when an app flashes for attention");
        check(kIdCapture, L"Hide the dim from screenshots and recordings");
        check(kIdHidePointer, L"Hide the mouse pointer when idle");
        check(kIdAutoStart, L"Start with Windows");
        bottom = std::max(bottom, cy);
    } else if (page == kPageUpdates) {
        header(L"Updates");
        lines_.push_back({L"Installed version: " + CurrentVersionText(),
                          D2D1::RectF(kMargin, cy, right, cy + 22.0f)});
        cy += 22.0f + 14.0f;
        {
            Widget w{Kind::Button, kIdCheckUpdate};
            w.rect = D2D1::RectF(kMargin, cy, kMargin + 184.0f, cy + 34.0f);
            w.label = L"Check for updates";
            widgets_.push_back(std::move(w));
        }
        {
            Widget w{Kind::Button, kIdUpdateNow};
            w.rect = D2D1::RectF(kMargin + 200.0f, cy, kMargin + 352.0f, cy + 34.0f);
            w.label = L"Update now";
            w.primary = true;
            widgets_.push_back(std::move(w));
        }
        statusRect_ = D2D1::RectF(kMargin + 372.0f, cy, right, cy + 34.0f);
        cy += 34.0f + 26.0f;

        check(kIdAutoUpdate, L"Install updates automatically");
        hints_.push_back({L"Off unless you turn it on. When on, OLED Guard asks GitHub once a day "
                          L"whether a newer release exists,",
                          D2D1::RectF(kMargin + 30.0f, cy - 4.0f, right, cy + 14.0f)});
        hints_.push_back({L"installs it and restarts itself. Nothing is sent but the request.",
                          D2D1::RectF(kMargin + 30.0f, cy + 14.0f, right, cy + 32.0f)});
        cy += 32.0f + 18.0f;
        hints_.push_back({L"Releases: github.com/kosherplay-betatester/OLED_GAURD",
                          D2D1::RectF(kMargin, cy, right, cy + 18.0f)});
        cy += 18.0f + 14.0f;
        bottom = cy;
    } else {
        // Left column: what the dim looks like.
        header(L"Effect");
        segments(kIdEffect, L"", {L"Soft Tide", L"Breathing", L"Drift", L"Static dim"});
        slider(kIdBaseDim, L"Base dim", 0, 90, 1);
        slider(kIdBandWidth, L"Band width", 10, 100, 1);
        slider(kIdDarkness, L"Band darkness", 0, 100, 1);
        slider(kIdCycle, L"One pass every", 4, 120, 1);
        segments(kIdDirection, L"Direction", {L"Right to left", L"Left to right", L"Ping-pong"});
        bottom = cy;

        // Right column: when it steps aside, and when idle starts.
        x0 = kMargin + columnWidth + kColumnGap;
        cy = y;
        header(L"Timing");
        slider(kIdFadeOut, L"Fade out when the mouse approaches", 0, 1000, 10);
        slider(kIdFadeIn, L"Fade back in", 0, 3000, 50);
        slider(kIdRedim, L"Wait before dimming again", 0, 10000, 100);
        slider(kIdIdleAfter, L"Count as idle after", 0, 1800, 30);
        slider(kIdIdleLevel, L"Dim level when idle", 0, 100, 1);
        bottom = std::max(bottom, cy);
    }
    return bottom;
}

void SettingsWindow::ResizeToLayout() {
    RECT r{0, 0, MulDiv(static_cast<int>(kWidth), static_cast<int>(dpi_), 96),
           MulDiv(static_cast<int>(clientHeight_), static_cast<int>(dpi_), 96)};
    AdjustWindowRectExForDpi(&r, kStyle, FALSE, 0, dpi_);
    const int width = r.right - r.left;
    const int height = r.bottom - r.top;

    if (IsWindowVisible(hwnd_)) {
        SetWindowPos(hwnd_, nullptr, 0, 0, width, height,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
    // First show: centred on the monitor the user is working on.
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &mi);
    const RECT& work = mi.rcWork;
    SetWindowPos(hwnd_, nullptr, work.left + ((work.right - work.left) - width) / 2,
                 work.top + ((work.bottom - work.top) - height) / 2, width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

// ---------------------------------------------------------------------------
// Values

int SettingsWindow::Get(int id) const {
    const Settings& s = draft_;
    const Profile& p = P();
    if (id >= kIdGuard && id < kIdGuard + kGuardCount) return p.guard[id - kIdGuard];
    switch (id) {
    case kIdPage: return page_;
    case kIdSelect: return static_cast<int>(selected_);
    case kIdEffect: return static_cast<int>(p.effect);
    case kIdBaseDim: return p.baseDim;
    case kIdBandWidth: return p.bandWidth;
    case kIdDarkness: return p.Darkness();
    case kIdCycle: return p.Cycle();
    case kIdDirection: return static_cast<int>(p.direction);
    case kIdFadeOut: return s.fadeOutMs;
    case kIdFadeIn: return s.fadeInMs;
    case kIdRedim: return s.redimDelayMs;
    case kIdIdleAfter: return s.idleSeconds;
    case kIdIdleLevel: return p.idleDim;
    case kIdHideDesktop: return p.hideDesktop;
    case kIdCoverColor: return static_cast<int>(p.coverColor);
    case kIdCoverOpacity: return p.coverOpacity;
    case kIdFlash: return s.liftOnFlash;
    case kIdCapture: return s.excludeFromCapture;
    case kIdHidePointer: return s.hidePointer;
    case kIdAutoUpdate: return s.autoUpdate;
    case kIdAutoStart: return draftAutoStart_;
    case kIdPerMonitor: return s.perMonitor;
    case kIdApply:
    case kIdRestore:
    case kIdCheckUpdate:
    case kIdUpdateNow: return 0;
    }
    const size_t monitor = static_cast<size_t>(id - kIdMonitor);
    return monitor < monitors_.size() ? s.MonitorEnabled(monitors_[monitor].name) : 0;
}

void SettingsWindow::Set(int id, int value) {
    Settings& s = draft_;
    Profile& p = P();
    if (id >= kIdGuard && id < kIdGuard + kGuardCount) {
        p.guard[id - kIdGuard] = value != 0;
        return;
    }
    switch (id) {
    case kIdPage:
        page_ = value;
        relayout_ = viewChange_ = true;
        return;
    case kIdSelect:
        selected_ = static_cast<size_t>(value);
        relayout_ = viewChange_ = true;
        return;
    case kIdEffect: p.effect = static_cast<Effect>(value); return;
    case kIdBaseDim: p.baseDim = value; return;
    case kIdBandWidth: p.bandWidth = value; return;
    case kIdDarkness: p.Darkness() = value; return;
    case kIdCycle: p.Cycle() = value; return;
    case kIdDirection: p.direction = static_cast<Direction>(value); return;
    case kIdFadeOut: s.fadeOutMs = value; return;
    case kIdFadeIn: s.fadeInMs = value; return;
    case kIdRedim: s.redimDelayMs = value; return;
    case kIdIdleAfter: s.idleSeconds = value; return;
    case kIdIdleLevel: p.idleDim = value; return;
    case kIdHideDesktop: p.hideDesktop = value != 0; return;
    case kIdCoverColor: p.coverColor = static_cast<COLORREF>(value); return;
    case kIdCoverOpacity: p.coverOpacity = value; return;
    case kIdFlash: s.liftOnFlash = value != 0; return;
    case kIdCapture: s.excludeFromCapture = value != 0; return;
    case kIdHidePointer: s.hidePointer = value != 0; return;
    case kIdAutoUpdate: s.autoUpdate = value != 0; return;
    case kIdAutoStart: draftAutoStart_ = value != 0; return;
    case kIdPerMonitor:
        s.perMonitor = value != 0;
        relayout_ = true;  // the monitor selector comes and goes
        return;
    }
    const size_t monitor = static_cast<size_t>(id - kIdMonitor);
    if (monitor < monitors_.size()) s.SetMonitorEnabled(monitors_[monitor].name, value != 0);
}

std::wstring SettingsWindow::Format(int id, int value) const {
    switch (id) {
    case kIdCycle: return Printf(L"%d s", value);
    case kIdFadeOut:
    case kIdFadeIn: return Printf(L"%d ms", value);
    case kIdRedim: return Printf(L"%.1f s", value / 1000.0);
    case kIdIdleAfter:
        if (value == 0) return L"Never";
        if (value < 60) return Printf(L"%d s", value);
        return Printf(L"%g min", value / 60.0);
    }
    return Printf(L"%d%%", value);
}

// A widget changed the draft (or the view). Only the preview follows; the
// real overlays wait for Apply.
void SettingsWindow::Changed() {
    viewChange_ = false;
    if (relayout_) {
        relayout_ = false;
        Refresh();  // rebuilds the widget list
    } else {
        UpdateState();
    }
}

void SettingsWindow::PickColor() {
    static COLORREF custom[16] = {};
    CHOOSECOLORW cc{sizeof(cc)};
    cc.hwndOwner = hwnd_;
    cc.rgbResult = P().coverColor;
    cc.lpCustColors = custom;
    cc.Flags = CC_RGBINIT | CC_FULLOPEN | CC_ANYCOLOR;
    if (ChooseColorW(&cc) && hwnd_) {  // modal; the window may have been closed meanwhile
        P().coverColor = cc.rgbResult & 0x00FFFFFF;
        Changed();
    }
}

bool SettingsWindow::Dirty() const {
    return draftAutoStart_ != autoStart_ || !SameSettings(draft_, host_.GetSettings());
}

void SettingsWindow::ApplyDraft() {
    draft_.Sanitize();
    host_.ApplySettings(draft_);
    if (draftAutoStart_ != autoStart_) {
        SetAutoStart(draftAutoStart_);
        autoStart_ = draftAutoStart_ = GetAutoStart();
    }
    UpdateState();
}

// A question with named buttons. 1 = `yes`, 2 = `no` (when offered), 0 = cancel.
int SettingsWindow::Ask(const wchar_t* heading, const wchar_t* text, const wchar_t* yes,
                        const wchar_t* no, bool defaultYes) {
    if (modal_ || !hwnd_) return 0;
    TASKDIALOG_BUTTON buttons[2] = {{100, yes}, {101, no}};
    TASKDIALOGCONFIG config{sizeof(config)};
    config.hwndParent = hwnd_;
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    config.pszWindowTitle = L"OLED Guard";
    config.pszMainInstruction = heading;
    config.pszContent = text;
    config.pButtons = buttons;
    config.cButtons = no ? 2 : 1;
    config.nDefaultButton = defaultYes ? 100 : IDCANCEL;

    int pressed = IDCANCEL;
    modal_ = true;
    const HRESULT hr = TaskDialogIndirect(&config, &pressed, nullptr, nullptr);
    modal_ = false;
    if (FAILED(hr) || !hwnd_) return 0;  // the window may have been closed meanwhile
    return pressed == 100 ? 1 : pressed == 101 ? 2 : 0;
}

SettingsWindow::Answer SettingsWindow::AskApply() {
    switch (Ask(L"Apply your changes?", L"You changed settings but have not applied them yet.",
                L"Apply", L"Don't apply", true)) {
    case 1: return Answer::Apply;
    case 2: return Answer::Discard;
    }
    return Answer::Cancel;
}

void SettingsWindow::RestoreDefaults() {
    if (Ask(L"Restore the default settings?",
            L"Every setting on all three pages goes back to its default, for all monitors, and "
            L"takes effect at once.\n\n\"Start with Windows\" is not changed.",
            L"Restore defaults", nullptr, false) != 1) {
        return;
    }
    draft_ = DefaultSettings();
    draftAutoStart_ = autoStart_;
    selected_ = 0;
    ApplyDraft();
    Refresh();  // the monitor selector may be gone
}

void SettingsWindow::Press(int id) {
    switch (id) {
    case kIdApply:
        ApplyDraft();
        break;
    case kIdRestore:
        RestoreDefaults();
        break;
    case kIdCheckUpdate:
        host_.StartUpdate(false);
        break;
    case kIdUpdateNow:
        // Installing restarts OLED Guard and this window with it.
        if (Dirty()) {
            const Answer answer = AskApply();
            if (answer == Answer::Cancel || !hwnd_) return;
            if (answer == Answer::Apply) ApplyDraft();
        }
        host_.StartUpdate(true);
        break;
    }
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void SettingsWindow::UpdateState(bool preview) {
    if (!hwnd_) return;
    const Settings& s = draft_;
    const Profile& p = P();
    const Effect shown = host_.AnimationsOn() ? p.effect : Effect::Static;

    static constexpr const wchar_t* kDarknessLabel[kEffectCount] = {
        L"Band darkness", L"Deepest dim", L"Darkest cloud", L"Band darkness"};
    static constexpr const wchar_t* kCycleLabel[kEffectCount] = {
        L"One pass every", L"One breath every", L"One drift loop every", L"One pass every"};
    const int effect = static_cast<int>(p.effect);
    for (Widget& w : widgets_) {
        switch (w.id) {
        case kIdBandWidth:
        case kIdDirection:
            w.enabled = p.effect == Effect::SoftTide;
            break;
        case kIdDarkness:
            w.label = kDarknessLabel[effect];
            w.enabled = p.effect != Effect::Static;
            break;
        case kIdCycle:
            w.label = kCycleLabel[effect];
            w.enabled = p.effect != Effect::Static;
            break;
        case kIdIdleLevel:
            w.enabled = s.idleSeconds > 0 && p.AnyIdle();
            break;
        case kIdCoverColor:
        case kIdCoverOpacity:
            w.enabled = p.hideDesktop;
            break;
        case kIdApply:
            w.enabled = Dirty();
            break;
        case kIdCheckUpdate:
            w.enabled = !host_.UpdateBusy();
            break;
        case kIdUpdateNow:
            w.enabled = !host_.UpdateBusy() &&
                        host_.GetUpdateStatus().state == UpdateState::Available;
            break;
        }
    }

    const UpdateStatus update = host_.GetUpdateStatus();
    switch (update.state) {
    case UpdateState::Unknown: status_.clear(); break;
    case UpdateState::Checking: status_ = L"Checking\x2026"; break;
    case UpdateState::UpToDate: status_ = L"You have the latest version."; break;
    case UpdateState::Available:
        status_ = L"Version " + update.version + L" is available.";
        break;
    case UpdateState::Downloading:
        status_ = Printf(L"Downloading version %s\x2026 %d%%", update.version.c_str(), update.percent);
        break;
    case UpdateState::Installed:
        status_ = L"Version " + update.version + L" is installed. Restarting\x2026";
        break;
    case UpdateState::Failed: status_ = update.message; break;
    }

    const LightEstimate estimate = EstimateLight(p, shown);
    readout_ = Printf(L"Estimated light reduction on taskbar: ~%d%%",
                      static_cast<int>(std::lround(estimate.lightReduction * 100.0f)));
    if (s.perMonitor && monitors_.size() > 1) readout_ += Printf(L"  (Display %zu)", selected_ + 1);
    note_ = shown != p.effect
                ? L"Windows animation effects are turned off, so the static dim is used.  "
                : L"";
    note_ += Printf(L"Average dimming ~%d%% over a cycle. Light output falls faster than the dim "
                    L"level (gamma 2.2); hover and idle time are not counted.",
                    static_cast<int>(std::lround(estimate.averageDim * 100.0f)));

    if (preview) BuildPreview();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// The real effect, composed by DWM on top of the mock taskbar we paint.
void SettingsWindow::BuildPreview() {
    Graphics& gfx = host_.GetGraphics();
    if (!hwnd_ || !gfx.Ensure()) return;
    if (generation_ != gfx.Generation()) {
        ReleaseGraphics();
        generation_ = gfx.Generation();
    }
    IDCompositionDesktopDevice* device = gfx.Dcomp();

    const float scale = static_cast<float>(dpi_) / 96.0f;
    const int x = static_cast<int>(std::lround(previewRect_.left * scale));
    const int y = static_cast<int>(std::lround(previewRect_.top * scale));
    const int width = static_cast<int>(std::lround((previewRect_.right - previewRect_.left) * scale));
    const int height = static_cast<int>(std::lround(kPreviewHeight * scale));

    if (!target_) {
        HRESULT hr = device->CreateTargetForHwnd(hwnd_, TRUE, &target_);
        if (SUCCEEDED(hr)) hr = device->CreateVisual(&previewRoot_);
        if (SUCCEEDED(hr)) hr = target_->SetRoot(previewRoot_.Get());
        if (FAILED(hr)) {
            Log(L"Settings: preview target failed, hr=0x%08X", static_cast<unsigned>(hr));
            ReleaseGraphics();
            return;
        }
    }

    ComPtr<IDCompositionRectangleClip> clip;
    if (SUCCEEDED(device->CreateRectangleClip(&clip))) {
        const float radius = kPreviewRadius * scale;
        clip->SetLeft(0.0f);
        clip->SetTop(0.0f);
        clip->SetRight(static_cast<float>(width));
        clip->SetBottom(static_cast<float>(height));
        clip->SetTopLeftRadiusX(radius);
        clip->SetTopLeftRadiusY(radius);
        clip->SetTopRightRadiusX(radius);
        clip->SetTopRightRadiusY(radius);
        clip->SetBottomLeftRadiusX(radius);
        clip->SetBottomLeftRadiusY(radius);
        clip->SetBottomRightRadiusX(radius);
        clip->SetBottomRightRadiusY(radius);
        previewRoot_->SetClip(clip.Get());
    }
    previewRoot_->SetOffsetX(static_cast<float>(x));
    previewRoot_->SetOffsetY(static_cast<float>(y));
    previewRoot_->RemoveAllVisuals();

    const double now = Now();
    preview_.SetActive(true, now);
    const Profile& profile = P();
    if (preview_.Build(width, height, profile,
                       host_.AnimationsOn() ? profile.effect : Effect::Static, now)) {
        previewRoot_->AddVisual(preview_.Visual(), FALSE, nullptr);
    }
    gfx.MarkDirty();
    gfx.Commit();
}

// ---------------------------------------------------------------------------
// Painting

bool SettingsWindow::EnsureRenderTarget() {
    if (!d2d_ && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                          d2d_.ReleaseAndGetAddressOf()))) {
        return false;
    }
    if (!dwrite_) {
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown**>(
                                           dwrite_.ReleaseAndGetAddressOf())))) {
            return false;
        }
        const auto format = [&](float size, DWRITE_FONT_WEIGHT weight,
                                ComPtr<IDWriteTextFormat>& out) {
            if (SUCCEEDED(dwrite_->CreateTextFormat(L"Segoe UI", nullptr, weight,
                                                    DWRITE_FONT_STYLE_NORMAL,
                                                    DWRITE_FONT_STRETCH_NORMAL, size, L"", &out))) {
                out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            }
        };
        format(14.0f, DWRITE_FONT_WEIGHT_NORMAL, body_);
        format(14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, strong_);
        format(12.0f, DWRITE_FONT_WEIGHT_NORMAL, small_);
        format(17.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, title_);
        if (!body_ || !strong_ || !small_ || !title_) return false;
    }
    if (!rt_) {
        // Software on purpose: a settings page does not need the GPU driver
        // loaded into this process.
        const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        if (FAILED(d2d_->CreateDCRenderTarget(&props, &rt_))) return false;
        if (FAILED(rt_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &brush_))) return false;
        d2d_->CreateStrokeStyle(
            D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                        D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND),
            nullptr, 0, &roundStroke_);
    }
    return true;
}

void SettingsWindow::Text(const std::wstring& text, const D2D1_RECT_F& rect,
                          IDWriteTextFormat* format, const D2D1_COLOR_F& color,
                          DWRITE_TEXT_ALIGNMENT align) {
    format->SetTextAlignment(align);
    brush_->SetColor(color);
    rt_->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()), format, rect, brush_.Get(),
                   D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void SettingsWindow::Fill(const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& color) {
    brush_->SetColor(color);
    rt_->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush_.Get());
}

void SettingsWindow::Stroke(const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& color,
                            float width) {
    brush_->SetColor(color);
    const D2D1_RECT_F inner = D2D1::RectF(rect.left + 0.5f, rect.top + 0.5f, rect.right - 0.5f,
                                          rect.bottom - 0.5f);
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(inner, radius, radius), brush_.Get(), width);
}

void SettingsWindow::Paint() {
    PAINTSTRUCT ps;
    const HDC dc = BeginPaint(hwnd_, &ps);
    RECT client;
    GetClientRect(hwnd_, &client);

    if (EnsureRenderTarget() && SUCCEEDED(rt_->BindDC(dc, &client))) {
        rt_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
        rt_->BeginDraw();
        rt_->SetTransform(D2D1::Matrix3x2F::Identity());
        rt_->Clear(colors_.bg);

        DrawPreviewBackdrop();
        Text(readout_, readoutRect_, title_.Get(), colors_.text);
        Text(note_, noteRect_, small_.Get(), colors_.subtle);
        for (const Header& h : headers_) Text(h.text, h.rect, strong_.Get(), colors_.subtle);
        for (const Header& h : hints_) Text(h.text, h.rect, small_.Get(), colors_.subtle);
        for (const Header& h : lines_) Text(h.text, h.rect, body_.Get(), colors_.text);
        if (statusRect_.right > statusRect_.left) {
            Text(status_, statusRect_, body_.Get(), colors_.subtle);
        }
        if (Dirty()) {
            Text(L"Changes are not applied yet.", pendingRect_, body_.Get(), colors_.subtle,
                 DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
        for (size_t i = 0; i < widgets_.size(); ++i) {
            const int index = static_cast<int>(i);
            DrawWidget(widgets_[i], index == hover_ || index == drag_,
                       focusVisible_ && index == focus_);
        }

        if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) {
            brush_.Reset();
            rt_.Reset();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
    EndPaint(hwnd_, &ps);
}

// A stand-in taskbar: a bar in the taskbar's colour with a row of bright
// "icons", so the dim on top of it reads like it does on the real one.
void SettingsWindow::DrawPreviewBackdrop() {
    const D2D1_RECT_F& r = previewRect_;
    Fill(r, kPreviewRadius, taskbarDark_ ? Rgb(0x1F2023) : Rgb(0xE9EEF4));

    static constexpr uint32_t kIcons[] = {0x4CC2FF, 0xFFB900, 0xF25022, 0x7FBA00, 0xB4A0FF,
                                          0x00B7C3, 0xFF8C00, 0xE74856, 0xF5F5F5, 0x0078D4,
                                          0x8E8CD8};
    const float size = 26.0f, gap = 16.0f;
    const int count = ARRAYSIZE(kIcons);
    const float total = count * size + (count - 1) * gap;
    float x = (r.left + r.right - total) / 2.0f;
    const float cy = (r.top + r.bottom) / 2.0f;
    for (int i = 0; i < count; ++i) {
        Fill(D2D1::RectF(x, cy - size / 2.0f, x + size, cy + size / 2.0f), 6.0f, Rgb(kIcons[i]));
        if (i % 3 == 1) {  // "running" marker under some of them
            Fill(D2D1::RectF(x + 8.0f, cy + size / 2.0f + 4.0f, x + size - 8.0f,
                             cy + size / 2.0f + 7.0f),
                 1.5f, taskbarDark_ ? Rgb(0xFFFFFF, 0.6f) : Rgb(0x000000, 0.45f));
        }
        x += size + gap;
    }

    const D2D1_COLOR_F ink = taskbarDark_ ? Rgb(0xFFFFFF) : Rgb(0x1A1A1A);
    Text(L"13:37", D2D1::RectF(r.right - 120.0f, r.top + 8.0f, r.right - 16.0f, cy), small_.Get(),
         ink, DWRITE_TEXT_ALIGNMENT_TRAILING);
    Text(L"10/12/2026", D2D1::RectF(r.right - 120.0f, cy, r.right - 16.0f, r.bottom - 8.0f),
         small_.Get(), ink, DWRITE_TEXT_ALIGNMENT_TRAILING);
    // Start button
    const float sx = r.left + 22.0f;
    for (int i = 0; i < 4; ++i) {
        const float px = sx + (i % 2) * 11.0f, py = cy - 10.5f + (i / 2) * 11.0f;
        Fill(D2D1::RectF(px, py, px + 10.0f, py + 10.0f), 1.5f, Rgb(0x4CC2FF));
    }
}

void SettingsWindow::DrawWidget(const Widget& w, bool hovered, bool focused) {
    const float a = w.enabled ? 1.0f : 0.36f;
    const D2D1_RECT_F& r = w.rect;
    const int value = Get(w.id);

    switch (w.kind) {
    case Kind::Segments: {
        float top = r.top;
        if (!w.label.empty()) {
            Text(w.label, D2D1::RectF(r.left, top, r.right, top + 20.0f), body_.Get(),
                 Faded(colors_.text, a));
            top += 22.0f;
        }
        const D2D1_RECT_F group = D2D1::RectF(r.left, top, r.right, top + 34.0f);
        Fill(group, 6.0f, Faded(colors_.control, a));
        Stroke(group, 6.0f, Faded(colors_.border, a));
        const float cell = (r.right - r.left) / static_cast<float>(w.options.size());
        for (size_t i = 0; i < w.options.size(); ++i) {
            const D2D1_RECT_F box = D2D1::RectF(r.left + cell * i + 3.0f, top + 3.0f,
                                                r.left + cell * (i + 1) - 3.0f, top + 31.0f);
            const bool selected = static_cast<int>(i) == value;
            if (selected) Fill(box, 4.0f, Faded(colors_.accent, a));
            Text(w.options[i], box, selected ? strong_.Get() : body_.Get(),
                 Faded(selected ? colors_.onAccent : colors_.text, a),
                 DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        break;
    }

    case Kind::Slider: {
        Text(w.label, D2D1::RectF(r.left, r.top, r.right - 90.0f, r.top + 20.0f), body_.Get(),
             Faded(colors_.text, a));
        Text(Format(w.id, value), D2D1::RectF(r.right - 110.0f, r.top, r.right, r.top + 20.0f),
             body_.Get(), Faded(colors_.subtle, a), DWRITE_TEXT_ALIGNMENT_TRAILING);

        const float cy = r.top + 34.0f;
        const float left = r.left + 10.0f, right = r.right - 10.0f;
        const float t = w.max > w.min
                            ? static_cast<float>(value - w.min) / static_cast<float>(w.max - w.min)
                            : 0.0f;
        const float tx = left + std::clamp(t, 0.0f, 1.0f) * (right - left);
        Fill(D2D1::RectF(left, cy - 2.0f, right, cy + 2.0f), 2.0f, Faded(colors_.track, a));
        Fill(D2D1::RectF(left, cy - 2.0f, tx, cy + 2.0f), 2.0f, Faded(colors_.accent, a));

        const D2D1_POINT_2F centre = D2D1::Point2F(tx, cy);
        brush_->SetColor(colors_.thumb);
        rt_->FillEllipse(D2D1::Ellipse(centre, 10.0f, 10.0f), brush_.Get());
        brush_->SetColor(colors_.border);
        rt_->DrawEllipse(D2D1::Ellipse(centre, 10.0f, 10.0f), brush_.Get(), 1.0f);
        const float dot = (hovered && w.enabled) ? 6.5f : 5.0f;
        brush_->SetColor(w.enabled ? colors_.accent : colors_.track);
        rt_->FillEllipse(D2D1::Ellipse(centre, dot, dot), brush_.Get());
        break;
    }

    case Kind::Check: {
        const float cy = (r.top + r.bottom) / 2.0f;
        const D2D1_RECT_F box = D2D1::RectF(r.left + 1.0f, cy - 9.0f, r.left + 19.0f, cy + 9.0f);
        if (value) {
            Fill(box, 4.0f, Faded(colors_.accent, a));
            brush_->SetColor(Faded(colors_.onAccent, a));
            rt_->DrawLine(D2D1::Point2F(box.left + 4.5f, cy + 0.5f),
                          D2D1::Point2F(box.left + 7.8f, cy + 3.8f), brush_.Get(), 1.7f,
                          roundStroke_.Get());
            rt_->DrawLine(D2D1::Point2F(box.left + 7.8f, cy + 3.8f),
                          D2D1::Point2F(box.left + 13.6f, cy - 3.6f), brush_.Get(), 1.7f,
                          roundStroke_.Get());
        } else {
            if (hovered) Fill(box, 4.0f, Faded(colors_.border, a));
            Stroke(box, 4.0f, Faded(colors_.subtle, a), 1.2f);
        }
        Text(w.label, D2D1::RectF(r.left + 30.0f, r.top, r.right, r.bottom), body_.Get(),
             Faded(colors_.text, a));
        break;
    }

    case Kind::Color: {  // a swatch button; the click opens the colour picker
        const float cy = (r.top + r.bottom) / 2.0f;
        Fill(r, 6.0f, Faded(hovered ? colors_.border : colors_.control, a));
        Stroke(r, 6.0f, Faded(colors_.border, a));
        Text(w.label + L"\x2026", D2D1::RectF(r.left + 14.0f, r.top, r.right - 64.0f, r.bottom),
             body_.Get(), Faded(colors_.text, a));
        const COLORREF c = static_cast<COLORREF>(value);
        const D2D1_RECT_F swatch = D2D1::RectF(r.right - 58.0f, cy - 10.0f, r.right - 10.0f, cy + 10.0f);
        Fill(swatch, 4.0f,
             Faded(D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f), a));
        Stroke(swatch, 4.0f, Faded(colors_.subtle, a), 1.2f);
        break;
    }

    case Kind::Button: {
        const bool accent = w.primary && w.enabled;
        if (accent) {
            Fill(r, 6.0f, Faded(colors_.accent, hovered ? 0.86f : 1.0f));
        } else {
            Fill(r, 6.0f, Faded(hovered ? colors_.border : colors_.control, a));
            Stroke(r, 6.0f, Faded(colors_.border, a));
        }
        Text(w.label, r, accent ? strong_.Get() : body_.Get(),
             accent ? colors_.onAccent : Faded(colors_.text, a), DWRITE_TEXT_ALIGNMENT_CENTER);
        break;
    }
    }

    if (focused) {
        Stroke(D2D1::RectF(r.left - 6.0f, r.top - 5.0f, r.right + 6.0f, r.bottom + 5.0f), 7.0f,
               colors_.text, 1.6f);
    }
}

// ---------------------------------------------------------------------------
// Input

D2D1_POINT_2F SettingsWindow::ToDip(LPARAM lp) const {
    const float scale = 96.0f / static_cast<float>(dpi_);
    return D2D1::Point2F(GET_X_LPARAM(lp) * scale, GET_Y_LPARAM(lp) * scale);
}

int SettingsWindow::HitTest(float x, float y) const {
    for (size_t i = 0; i < widgets_.size(); ++i) {
        const Widget& w = widgets_[i];
        if (w.enabled && Contains(w.rect, x, y)) return static_cast<int>(i);
    }
    return -1;
}

void SettingsWindow::Click(int index, float x) {
    Widget& w = widgets_[index];
    focus_ = index;
    focusVisible_ = false;
    switch (w.kind) {
    case Kind::Segments: {
        const float cell = (w.rect.right - w.rect.left) / static_cast<float>(w.options.size());
        const int option = std::clamp(static_cast<int>((x - w.rect.left) / cell), 0,
                                      static_cast<int>(w.options.size()) - 1);
        if (option != Get(w.id)) {
            Set(w.id, option);
            Changed();
        }
        break;
    }
    case Kind::Slider:
        drag_ = index;
        SetCapture(hwnd_);
        DragSlider(index, x);
        break;
    case Kind::Check:
        Set(w.id, !Get(w.id));
        Changed();
        break;
    case Kind::Color:
        PickColor();
        break;
    case Kind::Button:
        Press(w.id);  // may rebuild the widget list: `w` is dead after this
        break;
    }
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void SettingsWindow::DragSlider(int index, float x) {
    const Widget& w = widgets_[index];
    const float left = w.rect.left + 10.0f, right = w.rect.right - 10.0f;
    const float t = std::clamp((x - left) / (right - left), 0.0f, 1.0f);
    const int steps = static_cast<int>(std::lround(t * (w.max - w.min) / w.step));
    const int value = std::clamp(w.min + steps * w.step, w.min, w.max);
    if (value != Get(w.id)) {
        Set(w.id, value);
        Changed();
    }
}

void SettingsWindow::MoveFocus(int delta) {
    const int count = static_cast<int>(widgets_.size());
    if (count == 0) return;
    int index = focus_ < 0 ? (delta > 0 ? -1 : 0) : focus_;
    for (int i = 0; i < count; ++i) {
        index = (index + delta + count) % count;
        if (widgets_[index].enabled) break;
    }
    focus_ = index;
    focusVisible_ = true;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SettingsWindow::Adjust(int index, int delta) {
    if (index < 0 || index >= static_cast<int>(widgets_.size())) return;
    const Widget& w = widgets_[index];
    if (!w.enabled) return;
    const int value = Get(w.id);
    int next = value;
    switch (w.kind) {
    case Kind::Segments:
        next = std::clamp(value + (delta > 0 ? 1 : -1), 0, static_cast<int>(w.options.size()) - 1);
        break;
    case Kind::Slider:
        next = std::clamp(value + delta * w.step, w.min, w.max);
        break;
    case Kind::Check:
        next = !value;
        break;
    case Kind::Color:
    case Kind::Button:
        return;  // Space / Enter opens the picker or presses the button
    }
    focusVisible_ = true;
    if (next != value) {
        Set(w.id, next);
        Changed();
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

LRESULT CALLBACK SettingsWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    SettingsWindow* self;
    if (msg == WM_NCCREATE) {
        self = static_cast<SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!self || self->hwnd_ != hwnd) return DefWindowProcW(hwnd, msg, wp, lp);
    return self->HandleMessage(msg, wp, lp);
}

LRESULT SettingsWindow::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
        Paint();
        return 0;

    case WM_MOUSEMOVE: {
        const D2D1_POINT_2F p = ToDip(lp);
        if (drag_ >= 0) {
            DragSlider(drag_, p.x);
            return 0;
        }
        if (!tracking_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            tracking_ = TrackMouseEvent(&tme) != FALSE;
        }
        const int hit = HitTest(p.x, p.y);
        if (hit != hover_) {
            hover_ = hit;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        tracking_ = false;
        if (hover_ != -1) {
            hover_ = -1;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;

    case WM_LBUTTONDOWN: {
        const D2D1_POINT_2F p = ToDip(lp);
        const int hit = HitTest(p.x, p.y);
        if (hit >= 0) Click(hit, p.x);
        return 0;
    }

    case WM_LBUTTONUP:
        if (drag_ >= 0) ReleaseCapture();
        return 0;

    case WM_CAPTURECHANGED:
        if (drag_ >= 0) {
            drag_ = -1;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;

    case WM_KEYDOWN:
        switch (wp) {
        case VK_TAB: MoveFocus(GetKeyState(VK_SHIFT) < 0 ? -1 : 1); return 0;
        case VK_LEFT:
        case VK_DOWN: Adjust(focus_, -1); return 0;
        case VK_RIGHT:
        case VK_UP: Adjust(focus_, 1); return 0;
        case VK_PRIOR: Adjust(focus_, 10); return 0;
        case VK_NEXT: Adjust(focus_, -10); return 0;
        case VK_HOME: Adjust(focus_, -100000); return 0;
        case VK_END: Adjust(focus_, 100000); return 0;
        case VK_SPACE:
        case VK_RETURN:
            if (focus_ >= 0 && focus_ < static_cast<int>(widgets_.size()) && widgets_[focus_].enabled) {
                if (widgets_[focus_].kind == Kind::Check) Adjust(focus_, 1);
                else if (widgets_[focus_].kind == Kind::Color) PickColor();
                else if (widgets_[focus_].kind == Kind::Button) Press(widgets_[focus_].id);
            }
            return 0;
        case VK_ESCAPE: PostMessageW(hwnd_, WM_CLOSE, 0, 0); return 0;
        }
        break;

    case WM_CLOSE:
        if (modal_) return 0;
        if (Dirty()) {
            const Answer answer = AskApply();
            if (!hwnd_ || answer == Answer::Cancel) return 0;
            if (answer == Answer::Apply) ApplyDraft();
        }
        DestroyWindow(hwnd_);
        return 0;

    case WM_DPICHANGED: {
        dpi_ = HIWORD(wp);
        const RECT* suggested = reinterpret_cast<const RECT*>(lp);
        RECT r{0, 0, MulDiv(static_cast<int>(kWidth), static_cast<int>(dpi_), 96),
               MulDiv(static_cast<int>(clientHeight_), static_cast<int>(dpi_), 96)};
        AdjustWindowRectExForDpi(&r, kStyle, FALSE, 0, dpi_);
        SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top, r.right - r.left,
                     r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        UpdateState();
        return 0;
    }

    case WM_SETTINGCHANGE:  // dark/light mode
    case WM_DISPLAYCHANGE:  // monitor list
        Refresh();
        break;

    case WM_DESTROY:
        ReleaseGraphics();
        host_.GetGraphics().MarkDirty();
        host_.GetGraphics().Commit();
        brush_.Reset();
        rt_.Reset();
        hwnd_ = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace tg
