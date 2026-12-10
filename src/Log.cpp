#include "Common.h"

#include <cstdarg>
#include <cstdio>
#include <cwchar>

namespace tg {

namespace {
HANDLE g_file = INVALID_HANDLE_VALUE;
}

void LogEnable() {
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (n < 4 || n >= MAX_PATH) return;
    wcscpy_s(path + n - 3, 4, L"log");  // OLEDGuard.exe -> OLEDGuard.log
    g_file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

bool LogActive() {
    return g_file != INVALID_HANDLE_VALUE || IsDebuggerPresent();
}

void Log(const wchar_t* fmt, ...) {
    if (!LogActive()) return;

    wchar_t msg[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(msg, _TRUNCATE, fmt, ap);
    va_end(ap);

    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t line[600];
    const int len = swprintf_s(line, L"%02u:%02u:%02u.%03u %s\r\n", t.wHour, t.wMinute, t.wSecond,
                               t.wMilliseconds, msg);
    if (len <= 0) return;

    OutputDebugStringW(line);
    if (g_file != INVALID_HANDLE_VALUE) {
        char utf8[1800];
        const int bytes =
            WideCharToMultiByte(CP_UTF8, 0, line, len, utf8, sizeof(utf8), nullptr, nullptr);
        DWORD written = 0;
        if (bytes > 0) WriteFile(g_file, utf8, static_cast<DWORD>(bytes), &written, nullptr);
    }
}

double Now() {
    static const double kSecondsPerTick = [] {
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency(&frequency);
        return 1.0 / static_cast<double>(frequency.QuadPart);
    }();
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return static_cast<double>(counter.QuadPart) * kSecondsPerTick;
}

}  // namespace tg
