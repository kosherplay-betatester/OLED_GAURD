#include "App.h"

#include <cwchar>

namespace {

struct Options {
    bool exit = false;        // --exit        ask the running instance to quit
    bool log = false;         // --log         write OLEDGuard.log next to the exe
    bool capturable = false;  // --capturable  let screenshots see the overlay (debugging)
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
    }
    LocalFree(argv);
    return options;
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

    const HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\OLEDGuard.SingleInstance");
    const bool alreadyRunning = mutex && GetLastError() == ERROR_ALREADY_EXISTS;
    if (alreadyRunning || options.exit) {
        SignalRunningInstance(options.exit);
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    if (options.log) tg::LogEnable();

    int result = 0;
    {
        tg::App app(inst, options.capturable);
        result = app.Run();
    }
    if (mutex) CloseHandle(mutex);
    return result;
}
