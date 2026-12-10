#pragma once

#include "Common.h"

#include <map>

namespace tg {

enum class Effect { SoftTide = 0, Breathing, Drift, Static };
inline constexpr int kEffectCount = 4;
inline constexpr int kAnimatedEffectCount = 3;  // Static has no darkness/cycle of its own

enum class Direction { RightToLeft = 0, LeftToRight, PingPong };

// What can be protected, and when. Every guard is an independent on/off option.
//   Taskbar  the taskbar strip
//   Desktop  wallpaper and desktop icons, behind every app window
//   Screen   the whole monitor, app windows included (waits while video plays)
enum class Guard { TaskbarAlways = 0, TaskbarIdle, DesktopAlways, DesktopIdle, ScreenIdle };
inline constexpr int kGuardCount = 5;

// Fixed behaviour that is not worth a slider.
inline constexpr int kProximityDip = 12;             // hover zone around the taskbar
inline constexpr double kFlashLiftSeconds = 3.0;     // lift when an app flashes for attention
inline constexpr double kIdleFadeSeconds = 5.0;      // fade into the idle dim
inline constexpr double kDesktopHoverSeconds = 4.0;  // desktop dim stays lifted this long after
                                                     // the cursor last moved over the desktop

// How one monitor is protected: which guards are on and what the dim looks
// like. Percentages are 0..100.
struct Profile {
    bool guard[kGuardCount] = {true, true, false, true, true};

    Effect effect = Effect::SoftTide;
    int baseDim = 40;    // constant dim under every effect
    int bandWidth = 45;  // Soft Tide: band width, % of the taskbar length
    Direction direction = Direction::RightToLeft;

    // Per animated effect (indexed by Effect):
    //   Soft Tide  band peak darkness      one pass every N s
    //   Breathing  deepest dim             one breath every N s
    //   Drift      darkest cloud           one drift loop every N s
    int darkness[kAnimatedEffectCount] = {100, 75, 50};
    int cycle[kAnimatedEffectCount] = {16, 20, 40};

    int idleDim = 85;  // how dark the idle guards go

    // "Hide desktop": a flat colour over wallpaper and icons, behind every app
    // window. Black lights no pixel at all; any other colour is the user's call.
    bool hideDesktop = false;
    COLORREF coverColor = RGB(0, 0, 0);
    int coverOpacity = 100;

    bool On(Guard g) const { return guard[static_cast<int>(g)]; }
    bool AnyIdle() const {
        return On(Guard::TaskbarIdle) || On(Guard::DesktopIdle) || On(Guard::ScreenIdle);
    }

    int& Darkness() { return darkness[AnimatedIndex()]; }
    int& Cycle() { return cycle[AnimatedIndex()]; }
    int Darkness() const { return darkness[AnimatedIndex()]; }
    int Cycle() const { return cycle[AnimatedIndex()]; }

    void Sanitize();  // clamps everything into its valid range

    bool operator==(const Profile&) const = default;

private:
    int AnimatedIndex() const {
        return effect == Effect::Static ? 0 : static_cast<int>(effect);
    }
};

// Everything the user can tune, stored in OLEDGuard.ini next to the exe.
struct Settings {
    bool enabled = true;

    Profile common;           // every monitor, unless `perMonitor` is on
    bool perMonitor = false;  // "Separate settings for each monitor"
    std::map<std::wstring, Profile> monitors;  // "DISPLAY2" -> its own profile

    int fadeOutMs = 150;      // cursor approaches: fade to transparent
    int fadeInMs = 600;       // fade the dim back in
    int redimDelayMs = 1500;  // wait after the cursor left

    int idleSeconds = 180;  // no mouse or keyboard input for this long = idle; 0 = never

    bool liftOnFlash = true;
    bool excludeFromCapture = true;
    bool hidePointer = true;  // hide the mouse pointer while idle

    // Updates are opt-in: nothing is fetched unless the user asks, or turns this on.
    bool autoUpdate = false;
    long long lastUpdateCheck = 0;  // state, not a setting: Unix seconds of the last automatic check

    std::vector<std::wstring> disabledMonitors;  // e.g. "DISPLAY2"

    // The profile a monitor uses.
    const Profile& For(const std::wstring& monitor) const;
    // The profile to change for a monitor; created from `common` on first use.
    Profile& Edit(const std::wstring& monitor);
    // Applies a change to the common profile and to every monitor's own one.
    template <typename F>
    void ForEachProfile(F&& change) {
        change(common);
        for (auto& entry : monitors) change(entry.second);
    }

    bool MonitorEnabled(const std::wstring& name) const;
    void SetMonitorEnabled(const std::wstring& name, bool enabled);
    void Sanitize();  // clamps everything into its valid range
};

const wchar_t* EffectName(Effect effect);
const wchar_t* GuardName(Guard guard);  // "Taskbar - always", ...

// What a fresh copy starts with (the sweep direction follows the Windows
// reading direction).
Settings DefaultSettings();
// Do both describe the same behaviour? Ignores `enabled` and
// `lastUpdateCheck`, which are state, and monitor profiles that are not in use.
bool SameSettings(const Settings& a, const Settings& b);

void LoadSettings(Settings& settings);
void SaveSettings(const Settings& settings);

// "Start with Windows": HKCU\...\Run.
bool GetAutoStart();
void SetAutoStart(bool enabled);

struct MonitorEntry {
    HMONITOR handle = nullptr;
    std::wstring name;  // "DISPLAY1"
    RECT rect{};
    bool primary = false;
};
std::vector<MonitorEntry> EnumMonitors();
std::wstring MonitorName(HMONITOR monitor);

}  // namespace tg
