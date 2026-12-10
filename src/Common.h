#pragma once

#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <d2d1_1.h>
#include <dcomp.h>
#include <wrl/client.h>

#include <memory>
#include <string>
#include <vector>

namespace tg {

using Microsoft::WRL::ComPtr;

// Diagnostics. Does nothing unless the app was started with --log (writes
// OLEDGuard.log next to the exe) or a debugger is attached.
void LogEnable();
bool LogActive();
void Log(_Printf_format_string_ const wchar_t* fmt, ...);

// Monotonic seconds. Every overlay derives its animation phase from this one
// clock, so an effect always resumes exactly where it would have been.
double Now();

}  // namespace tg
