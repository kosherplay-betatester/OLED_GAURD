#pragma once

#include "Common.h"

namespace tg {

// Lets the tray menu follow the system dark/light mode. Call once at startup.
void InitTheme();
// Call after the system theme changed, so open menus pick it up.
void RefreshMenuTheme();

bool AppsUseDarkTheme();     // "Choose your default app mode"
bool TaskbarUsesDarkTheme(); // "Choose your default Windows mode"

// Dark/light title bar, with the caption in the window's own background
// colour where Windows supports it (Windows 11).
void ApplyTitleBarTheme(HWND hwnd, bool dark, COLORREF caption);

}  // namespace tg
