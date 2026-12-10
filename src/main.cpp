#include "App.h"

#include <cwchar>

namespace {

struct Options {
    bool exit = false;        // --exit        ask the running instance to quit
    bool log = false;         // --log         write OLEDGuard.log next to the exe
    bool capturable = false;  // --capturable  let screenshots see the overlay (debugging)
    bool updated = false;     // --updated     started by the previous version after an update
};

Options ParseArgs() {
    Options options;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return options;
    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"--exit") == 0) options.exit = true;
        else if (_wcsicmp(argv[i], L"--log") == 0) options.log = true;
        else if (_wcsicmp(argv[i], L"--capturable") == 0) options.capturable = true;
        else if (_wcsicmp(argv[i], L"--updated") == 0) options.updated = true;
    }
    LocalFree(argv);
    return options;
}

constexpr wchar_t kMutexName[] = L"Local\\OLEDGuard.SingleInstance";

// The installer's entry in "Installed apps" shows the version it installed.
// After the app has updated itself, correct it (only if that entry is ours).
void RefreshInstalledVersion() {
    constexpr wchar_t kKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
                               L"{6C0B6E0E-3C0B-4C55-9B5E-0F1D6A7E21A4}_is1";
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kKey, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &key) != ERROR_SUCCESS) {
        return;
    }
    wchar_t location[MAX_PATH] = L"", exe[MAX_PATH] = L"";
    DWORD size = sizeof(location);
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (RegGetValueW(key, nullptr, L"InstallLocation", RRF_RT_REG_SZ, nullptr, location, &size) ==
            ERROR_SUCCESS &&
        *location && _wcsnicmp(exe, location, wcslen(location)) == 0) {
        const std::wstring version = tg::CurrentVersionText();
        RegSetValueExW(key, L"DisplayVersion", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(version.c_str()),
                       static_cast<DWORD>((version.size() + 1) * sizeof(wchar_t)));
    }
    RegCloseKey(key);
}

// Talks to the instance that already owns the mutex.
void SignalRunningInstance(bool exit) {
    const HWND ctrl = FindWindowW(tg::kControllerClass, nullptr);
    if (!ctrl) return;

    DWORD pid = 0;
    GetWindowThreadProcessId(ctrl, &pid);
    HANDLE process = nullptr;
    if (exit) process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    else AllowSetForegroundWindow(pid);  // let it bring its settings window to the front
    PostMessageW(ctrl, RegisterWindowMessageW(exit ? tg::kMsgExit : tg::kMsgOpenSettings), 0, 0);
    if (process) {
        WaitForSingleObject(process, 5000);  // so scripts can rely on it being gone
        CloseHandle(process);
    }
}

}  // namespace

int WINAPI wWinMain(_In_ HINSTANCE inst, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int) {
    const Options options = ParseArgs();

    HANDLE mutex = CreateMutexW(nullptr, FALSE, kMutexName);
    bool alreadyRunning = mutex && GetLastError() == ERROR_ALREADY_EXISTS;
    // After an update the previous version is still on its way out: wait for it.
    for (int i = 0; options.updated && alreadyRunning && i < 100; ++i) {
        CloseHandle(mutex);
        Sleep(100);
        mutex = CreateMutexW(nullptr, FALSE, kMutexName);
        alreadyRunning = mutex && GetLastError() == ERROR_ALREADY_EXISTS;
    }
    if (alreadyRunning || options.exit) {
        SignalRunningInstance(options.exit);
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    if (options.log) tg::LogEnable();
    if (options.updated) RefreshInstalledVersion();

    int result = 0;
    {
        tg::App app(inst, options.capturable);
        result = app.Run();
    }
    if (mutex) CloseHandle(mutex);
    return result;
}
