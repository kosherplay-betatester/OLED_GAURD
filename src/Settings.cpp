#include "Settings.h"

#include <algorithm>
#include <cwchar>

namespace tg {

namespace {

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"OLEDGuard";

constexpr const wchar_t* kEffectKeys[kEffectCount] = {L"SoftTide", L"Breathing", L"Drift",
                                                      L"Static"};
constexpr const wchar_t* kEffectNames[kEffectCount] = {L"Soft Tide", L"Breathing", L"Drift",
                                                       L"Static dim"};
constexpr const wchar_t* kDirectionKeys[3] = {L"RightToLeft", L"LeftToRight", L"PingPong"};

constexpr wchar_t kProfileSection[] = L"Guard";
constexpr const wchar_t* kGuardKeys[kGuardCount] = {L"TaskbarAlways", L"TaskbarWhenIdle",
                                                    L"DesktopAlways", L"DesktopWhenIdle",
                                                    L"ScreenWhenIdle"};
constexpr const wchar_t* kGuardNames[kGuardCount] = {
    L"Taskbar \x2013 always", L"Taskbar \x2013 when idle", L"Desktop \x2013 always",
    L"Desktop \x2013 when idle", L"Whole screen \x2013 when idle"};

std::wstring ExePath() {
    wchar_t path[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return path;
}

std::wstring IniPath() {
    std::wstring path = ExePath();
    const size_t dot = path.find_last_of(L'.');
    if (dot != std::wstring::npos) path.resize(dot);
    return path + L".ini";
}

int ReadInt(const wchar_t* ini, const wchar_t* section, const wchar_t* key, int fallback) {
    return static_cast<int>(GetPrivateProfileIntW(section, key, fallback, ini));
}

void WriteInt(const wchar_t* ini, const wchar_t* section, const wchar_t* key, int value) {
    wchar_t text[16];
    swprintf_s(text, L"%d", value);
    WritePrivateProfileStringW(section, key, text, ini);
}

int ReadChoice(const wchar_t* ini, const wchar_t* section, const wchar_t* key,
               const wchar_t* const* names, int count, int fallback) {
    wchar_t text[32] = L"";
    GetPrivateProfileStringW(section, key, L"", text, ARRAYSIZE(text), ini);
    for (int i = 0; i < count; ++i) {
        if (_wcsicmp(text, names[i]) == 0) return i;
    }
    return fallback;
}

// The taskbar is mirrored when Windows runs in a right-to-left language, so
// the default sweep direction is mirrored too.
bool ShellIsRightToLeft() {
    wchar_t locale[LOCALE_NAME_MAX_LENGTH];
    DWORD layout = 0;
    return LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), locale,
                            ARRAYSIZE(locale), 0) &&
           GetLocaleInfoEx(locale, LOCALE_IREADINGLAYOUT | LOCALE_RETURN_NUMBER,
                           reinterpret_cast<LPWSTR>(&layout), sizeof(layout) / sizeof(wchar_t)) &&
           layout == 1;
}

}  // namespace

const wchar_t* EffectName(Effect effect) {
    return kEffectNames[static_cast<int>(effect)];
}

const wchar_t* GuardName(Guard guard) {
    return kGuardNames[static_cast<int>(guard)];
}

const Profile& Settings::For(const std::wstring& monitor) const {
    if (perMonitor) {
        const auto it = monitors.find(monitor);
        if (it != monitors.end()) return it->second;
    }
    return common;
}

Profile& Settings::Edit(const std::wstring& monitor) {
    if (!perMonitor || monitor.empty()) return common;
    return monitors.try_emplace(monitor, common).first->second;
}

bool Settings::MonitorEnabled(const std::wstring& name) const {
    return std::find(disabledMonitors.begin(), disabledMonitors.end(), name) ==
           disabledMonitors.end();
}

void Settings::SetMonitorEnabled(const std::wstring& name, bool enabledNow) {
    const auto it = std::find(disabledMonitors.begin(), disabledMonitors.end(), name);
    if (enabledNow && it != disabledMonitors.end()) disabledMonitors.erase(it);
    if (!enabledNow && it == disabledMonitors.end()) disabledMonitors.push_back(name);
}

void Profile::Sanitize() {
    effect = static_cast<Effect>(std::clamp(static_cast<int>(effect), 0, kEffectCount - 1));
    direction = static_cast<Direction>(std::clamp(static_cast<int>(direction), 0, 2));
    baseDim = std::clamp(baseDim, 0, 90);
    bandWidth = std::clamp(bandWidth, 10, 100);
    for (int& d : darkness) d = std::clamp(d, 0, 100);
    for (int& c : cycle) c = std::clamp(c, 4, 120);
    idleDim = std::clamp(idleDim, 0, 100);
    coverColor &= 0x00FFFFFF;
    coverOpacity = std::clamp(coverOpacity, 5, 100);
}

void Settings::Sanitize() {
    ForEachProfile([](Profile& p) { p.Sanitize(); });
    fadeOutMs = std::clamp(fadeOutMs, 0, 1000);
    fadeInMs = std::clamp(fadeInMs, 0, 3000);
    redimDelayMs = std::clamp(redimDelayMs, 0, 10000);
    idleSeconds = std::clamp(idleSeconds, 0, 1800);
}

namespace {

// One profile = one ini section: [Guard] for all monitors, [Guard.DISPLAY2]
// for a monitor's own.
void LoadProfile(const wchar_t* ini, const wchar_t* section, Profile& p) {
    for (int i = 0; i < kGuardCount; ++i) {
        p.guard[i] = ReadInt(ini, section, kGuardKeys[i], p.guard[i]) != 0;
    }
    p.effect = static_cast<Effect>(
        ReadChoice(ini, section, L"Effect", kEffectKeys, kEffectCount, static_cast<int>(p.effect)));
    p.baseDim = ReadInt(ini, section, L"BaseDim", p.baseDim);
    p.idleDim = ReadInt(ini, section, L"IdleDimLevel", p.idleDim);
    p.bandWidth = ReadInt(ini, section, L"BandWidth", p.bandWidth);
    p.direction = static_cast<Direction>(
        ReadChoice(ini, section, L"Direction", kDirectionKeys, 3, static_cast<int>(p.direction)));
    for (int i = 0; i < kAnimatedEffectCount; ++i) {
        const std::wstring key = kEffectKeys[i];
        p.darkness[i] = ReadInt(ini, section, (key + L"Darkness").c_str(), p.darkness[i]);
        p.cycle[i] = ReadInt(ini, section, (key + L"CycleSeconds").c_str(), p.cycle[i]);
    }

    p.hideDesktop = ReadInt(ini, section, L"HideDesktop", p.hideDesktop) != 0;
    p.coverOpacity = ReadInt(ini, section, L"HideDesktopOpacity", p.coverOpacity);
    wchar_t colour[16] = L"";  // RRGGBB
    GetPrivateProfileStringW(section, L"HideDesktopColor", L"", colour, ARRAYSIZE(colour), ini);
    wchar_t* end = nullptr;
    const unsigned long rgb = wcstoul(colour, &end, 16);
    if (end != colour) p.coverColor = RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

void SaveProfile(const wchar_t* ini, const wchar_t* section, const Profile& p) {
    for (int i = 0; i < kGuardCount; ++i) WriteInt(ini, section, kGuardKeys[i], p.guard[i]);
    WritePrivateProfileStringW(section, L"Effect", kEffectKeys[static_cast<int>(p.effect)], ini);
    WriteInt(ini, section, L"BaseDim", p.baseDim);
    WriteInt(ini, section, L"IdleDimLevel", p.idleDim);
    WriteInt(ini, section, L"BandWidth", p.bandWidth);
    WritePrivateProfileStringW(section, L"Direction",
                               kDirectionKeys[static_cast<int>(p.direction)], ini);
    for (int i = 0; i < kAnimatedEffectCount; ++i) {
        const std::wstring key = kEffectKeys[i];
        WriteInt(ini, section, (key + L"Darkness").c_str(), p.darkness[i]);
        WriteInt(ini, section, (key + L"CycleSeconds").c_str(), p.cycle[i]);
    }

    WriteInt(ini, section, L"HideDesktop", p.hideDesktop);
    WriteInt(ini, section, L"HideDesktopOpacity", p.coverOpacity);
    wchar_t colour[16];
    swprintf_s(colour, L"%02X%02X%02X", GetRValue(p.coverColor), GetGValue(p.coverColor),
               GetBValue(p.coverColor));
    WritePrivateProfileStringW(section, L"HideDesktopColor", colour, ini);
}

}  // namespace

Settings DefaultSettings() {
    Settings s;
    // The taskbar is mirrored in right-to-left Windows, so is the default sweep.
    s.common.direction = ShellIsRightToLeft() ? Direction::LeftToRight : Direction::RightToLeft;
    return s;
}

bool SameSettings(const Settings& a, const Settings& b) {
    if (a.fadeOutMs != b.fadeOutMs || a.fadeInMs != b.fadeInMs ||
        a.redimDelayMs != b.redimDelayMs || a.idleSeconds != b.idleSeconds ||
        a.liftOnFlash != b.liftOnFlash || a.excludeFromCapture != b.excludeFromCapture ||
        a.hidePointer != b.hidePointer || a.autoUpdate != b.autoUpdate ||
        a.perMonitor != b.perMonitor || !(a.common == b.common)) {
        return false;
    }
    for (const std::wstring& name : a.disabledMonitors) {
        if (b.MonitorEnabled(name)) return false;
    }
    for (const std::wstring& name : b.disabledMonitors) {
        if (a.MonitorEnabled(name)) return false;
    }
    if (!a.perMonitor) return true;
    // A monitor without a profile of its own uses the shared one.
    for (const auto& entry : a.monitors) {
        if (!(entry.second == b.For(entry.first))) return false;
    }
    for (const auto& entry : b.monitors) {
        if (!(entry.second == a.For(entry.first))) return false;
    }
    return true;
}

void LoadSettings(Settings& s) {
    const std::wstring path = IniPath();
    const wchar_t* ini = path.c_str();
    s = DefaultSettings();

    s.enabled = ReadInt(ini, L"General", L"Enabled", s.enabled) != 0;
    s.liftOnFlash = ReadInt(ini, L"General", L"LiftOnFlash", s.liftOnFlash) != 0;
    s.excludeFromCapture =
        ReadInt(ini, L"General", L"ExcludeFromCapture", s.excludeFromCapture) != 0;
    s.perMonitor = ReadInt(ini, L"General", L"SeparateMonitorSettings", s.perMonitor) != 0;
    s.hidePointer = ReadInt(ini, L"General", L"HidePointerWhenIdle", s.hidePointer) != 0;

    s.autoUpdate = ReadInt(ini, L"Update", L"AutoUpdate", s.autoUpdate) != 0;
    wchar_t stamp[32] = L"";
    GetPrivateProfileStringW(L"Update", L"LastCheck", L"0", stamp, ARRAYSIZE(stamp), ini);
    s.lastUpdateCheck = _wcstoi64(stamp, nullptr, 10);

    s.fadeOutMs = ReadInt(ini, L"Hover", L"FadeOutMs", s.fadeOutMs);
    s.fadeInMs = ReadInt(ini, L"Hover", L"FadeInMs", s.fadeInMs);
    s.redimDelayMs = ReadInt(ini, L"Hover", L"RedimDelayMs", s.redimDelayMs);
    s.idleSeconds = ReadInt(ini, L"Idle", L"AfterSeconds", s.idleSeconds);

    LoadProfile(ini, kProfileSection, s.common);

    // [Guard.DISPLAY2]: that monitor's own profile; missing keys fall back to [Guard].
    s.monitors.clear();
    std::vector<wchar_t> names(8192);
    GetPrivateProfileSectionNamesW(names.data(), static_cast<DWORD>(names.size()), ini);
    const size_t prefix = wcslen(kProfileSection) + 1;
    for (const wchar_t* name = names.data(); *name; name += wcslen(name) + 1) {
        if (_wcsnicmp(name, kProfileSection, prefix - 1) != 0 || name[prefix - 1] != L'.' ||
            !name[prefix]) {
            continue;
        }
        Profile profile = s.common;
        LoadProfile(ini, name, profile);
        s.monitors[name + prefix] = profile;
    }

    // [Monitors] DISPLAY2=0 turns one monitor off.
    s.disabledMonitors.clear();
    std::vector<wchar_t> keys(4096);
    GetPrivateProfileStringW(L"Monitors", nullptr, L"", keys.data(),
                             static_cast<DWORD>(keys.size()), ini);
    for (const wchar_t* key = keys.data(); *key; key += wcslen(key) + 1) {
        if (ReadInt(ini, L"Monitors", key, 1) == 0) s.disabledMonitors.emplace_back(key);
    }

    s.Sanitize();
}

void SaveSettings(const Settings& s) {
    const std::wstring path = IniPath();
    const wchar_t* ini = path.c_str();

    WriteInt(ini, L"General", L"Enabled", s.enabled);
    WriteInt(ini, L"General", L"LiftOnFlash", s.liftOnFlash);
    WriteInt(ini, L"General", L"ExcludeFromCapture", s.excludeFromCapture);
    WriteInt(ini, L"General", L"SeparateMonitorSettings", s.perMonitor);
    WriteInt(ini, L"General", L"HidePointerWhenIdle", s.hidePointer);

    // Monitor sections that are no longer wanted (restore defaults) must go too.
    std::vector<wchar_t> names(8192);
    GetPrivateProfileSectionNamesW(names.data(), static_cast<DWORD>(names.size()), ini);
    std::vector<std::wstring> stale;
    const std::wstring prefix = std::wstring(kProfileSection) + L".";
    for (const wchar_t* name = names.data(); *name; name += wcslen(name) + 1) {
        if (_wcsnicmp(name, prefix.c_str(), prefix.size()) == 0 &&
            s.monitors.find(name + prefix.size()) == s.monitors.end()) {
            stale.emplace_back(name);
        }
    }
    for (const std::wstring& name : stale) WritePrivateProfileStringW(name.c_str(), nullptr, nullptr, ini);

    SaveProfile(ini, kProfileSection, s.common);
    for (const auto& [name, profile] : s.monitors) {
        SaveProfile(ini, (prefix + name).c_str(), profile);
    }

    WriteInt(ini, L"Hover", L"FadeOutMs", s.fadeOutMs);
    WriteInt(ini, L"Hover", L"FadeInMs", s.fadeInMs);
    WriteInt(ini, L"Hover", L"RedimDelayMs", s.redimDelayMs);
    WriteInt(ini, L"Idle", L"AfterSeconds", s.idleSeconds);

    WriteInt(ini, L"Update", L"AutoUpdate", s.autoUpdate);
    wchar_t stamp[32];
    swprintf_s(stamp, L"%lld", s.lastUpdateCheck);
    WritePrivateProfileStringW(L"Update", L"LastCheck", stamp, ini);

    WritePrivateProfileStringW(L"Monitors", nullptr, nullptr, ini);  // rewrite the section
    for (const std::wstring& name : s.disabledMonitors) {
        WriteInt(ini, L"Monitors", name.c_str(), 0);
    }
}

bool GetAutoStart() {
    wchar_t value[MAX_PATH + 8] = L"";
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, value,
                     &size) != ERROR_SUCCESS) {
        return false;
    }
    // Only counts when it points at this exe (the portable folder may have moved).
    return _wcsicmp(value, (L"\"" + ExePath() + L"\"").c_str()) == 0;
}

void SetAutoStart(bool enabled) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key,
                        nullptr) != ERROR_SUCCESS) {
        return;
    }
    if (enabled) {
        const std::wstring command = L"\"" + ExePath() + L"\"";
        RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                       static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(key, kRunValue);
    }
    RegCloseKey(key);
}

std::wstring MonitorName(HMONITOR monitor) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!monitor || !GetMonitorInfoW(monitor, &mi)) return {};
    const wchar_t* name = mi.szDevice;
    if (wcsncmp(name, L"\\\\.\\", 4) == 0) name += 4;  // "\\.\DISPLAY1" -> "DISPLAY1"
    return name;
}

std::vector<MonitorEntry> EnumMonitors() {
    std::vector<MonitorEntry> monitors;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM param) -> BOOL {
            MONITORINFO mi{sizeof(mi)};
            if (GetMonitorInfoW(monitor, &mi)) {
                MonitorEntry entry;
                entry.handle = monitor;
                entry.name = MonitorName(monitor);
                entry.rect = mi.rcMonitor;
                entry.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
                reinterpret_cast<std::vector<MonitorEntry>*>(param)->push_back(std::move(entry));
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&monitors));
    std::sort(monitors.begin(), monitors.end(),
              [](const MonitorEntry& a, const MonitorEntry& b) { return a.name < b.name; });
    return monitors;
}

}  // namespace tg
