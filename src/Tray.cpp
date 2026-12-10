#include "Tray.h"

#include "../res/resource.h"
#include "Theme.h"

namespace tg {

namespace {
constexpr UINT kTrayId = 1;
}

bool Tray::Add(HINSTANCE inst, HWND owner, UINT message) {
    inst_ = inst;
    owner_ = owner;
    message_ = message;
    Apply(NIM_ADD);
    return added_;
}

void Tray::Restore() {
    added_ = false;
    Apply(NIM_ADD);
}

void Tray::Remove() {
    if (added_) {
        NOTIFYICONDATAW nid{sizeof(nid)};
        nid.hWnd = owner_;
        nid.uID = kTrayId;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        added_ = false;
    }
    if (icon_) {
        DestroyIcon(icon_);
        icon_ = nullptr;
    }
}

void Tray::Update(bool active, const wchar_t* tooltip) {
    active_ = active;
    tooltip_ = tooltip;
    Apply(added_ ? NIM_MODIFY : NIM_ADD);
}

void Tray::Apply(DWORD action) {
    if (!owner_) return;

    // White glyph on a dark taskbar, dark glyph on a light one; a bare outline
    // while switched off or paused.
    const bool dark = TaskbarUsesDarkTheme();
    const int id = dark ? (active_ ? IDI_TRAY_DARK : IDI_TRAY_DARK_OFF)
                        : (active_ ? IDI_TRAY_LIGHT : IDI_TRAY_LIGHT_OFF);
    const HICON icon = static_cast<HICON>(
        LoadImageW(inst_, MAKEINTRESOURCEW(id), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                   GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));

    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = owner_;
    nid.uID = kTrayId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = message_;
    nid.hIcon = icon;
    wcsncpy_s(nid.szTip, tooltip_.empty() ? L"OLED Guard" : tooltip_.c_str(), _TRUNCATE);

    if (Shell_NotifyIconW(action, &nid)) {
        if (action == NIM_ADD) {
            nid.uVersion = NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION, &nid);
            added_ = true;
        }
    } else if (action == NIM_ADD) {
        added_ = false;  // Explorer is not up yet; "TaskbarCreated" will retry
    }

    if (icon_) DestroyIcon(icon_);
    icon_ = icon;
}

}  // namespace tg
