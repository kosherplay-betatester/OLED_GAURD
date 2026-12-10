#pragma once

#include "Common.h"

namespace tg {

// The notification-area icon.
class Tray {
public:
    // `message` is posted to `owner` for clicks (NOTIFYICON_VERSION_4 layout).
    bool Add(HINSTANCE inst, HWND owner, UINT message);
    void Remove();
    // Call again after Explorer restarted ("TaskbarCreated").
    void Restore();
    // `active`: dimming right now (not switched off or paused).
    void Update(bool active, const wchar_t* tooltip);

private:
    void Apply(DWORD action);

    HINSTANCE inst_ = nullptr;
    HWND owner_ = nullptr;
    UINT message_ = 0;
    bool added_ = false;
    bool active_ = true;
    HICON icon_ = nullptr;
    std::wstring tooltip_;
};

}  // namespace tg
