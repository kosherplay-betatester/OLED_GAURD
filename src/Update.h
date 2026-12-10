#pragma once

#include "Common.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

namespace tg {

enum class UpdateState {
    Unknown,      // never checked in this run
    Checking,
    UpToDate,
    Available,    // `version` is newer than this exe
    Downloading,  // `percent`
    Installed,    // the new exe is in place; the app must restart
    Failed,       // `message`
};

struct UpdateStatus {
    UpdateState state = UpdateState::Unknown;
    std::wstring version;  // latest release, e.g. "1.2.0"
    std::wstring message;  // why it failed
    int percent = 0;
};

// "1.1.0"
std::wstring CurrentVersionText();

// Looks for a newer release on GitHub and, when asked to, installs it:
// downloads OLEDGuard.exe from the release, checks its size, SHA-256 and
// version resource, and swaps it for the running exe (which is kept as
// OLEDGuard.exe.old until the next start).
//
// All network and file work happens on one worker thread. After every status
// change `message` is posted to `notify`. Nothing is ever fetched unless
// Start is called.
class Updater {
public:
    ~Updater();

    // No-op while a run is in progress.
    void Start(HWND notify, UINT message, bool install);
    bool Busy() const { return busy_; }
    UpdateStatus Status() const;

    // Call once at startup: removes the previous exe left behind by an update.
    static void CleanUp();
    // The exe an update put in place, to be started with --updated.
    static std::wstring ExePath();

private:
    void Run(bool install);
    bool Get(const std::wstring& url, bool allowHttp, unsigned long long maxBytes,
             const std::function<bool(const BYTE*, DWORD, unsigned long long)>& sink,
             std::wstring& error);
    void Set(UpdateState state, const std::wstring& version = {}, const std::wstring& message = {},
             int percent = 0);

    mutable std::mutex mutex_;
    UpdateStatus status_;
    std::thread worker_;
    std::atomic<bool> busy_{false};
    std::atomic<bool> cancel_{false};
    void* request_ = nullptr;  // HINTERNET of the transfer in flight (guarded by mutex_)
    HWND notify_ = nullptr;
    UINT message_ = 0;
};

}  // namespace tg
