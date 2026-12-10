#include "Theme.h"

namespace tg {

namespace {

constexpr wchar_t kPersonalize[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";

bool ReadLightFlag(const wchar_t* value) {
    DWORD light = 1;
    DWORD size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, kPersonalize, value, RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light != 0;
}

// uxtheme.dll exports these by ordinal only (Windows 10 1809+). They are what
// Explorer and the inbox apps use to get dark context menus.
using SetPreferredAppModeFn = int(WINAPI*)(int);  // #135
using FlushMenuThemesFn = void(WINAPI*)();        // #136
constexpr int kAppModeAllowDark = 1;

FlushMenuThemesFn g_flushMenuThemes = nullptr;

}  // namespace

void InitTheme() {
    const HMODULE uxtheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!uxtheme) return;
    const auto setPreferredAppMode =
        reinterpret_cast<SetPreferredAppModeFn>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(135)));
    g_flushMenuThemes =
        reinterpret_cast<FlushMenuThemesFn>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(136)));
    if (setPreferredAppMode) setPreferredAppMode(kAppModeAllowDark);
    RefreshMenuTheme();
}

void RefreshMenuTheme() {
    if (g_flushMenuThemes) g_flushMenuThemes();
}

bool AppsUseDarkTheme() {
    return !ReadLightFlag(L"AppsUseLightTheme");
}

bool TaskbarUsesDarkTheme() {
    return !ReadLightFlag(L"SystemUsesLightTheme");
}

void ApplyTitleBarTheme(HWND hwnd, bool dark, COLORREF caption) {
    const BOOL useDark = dark;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &useDark, sizeof(useDark));
    DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
}

}  // namespace tg
