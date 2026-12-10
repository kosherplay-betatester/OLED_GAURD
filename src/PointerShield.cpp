#include "PointerShield.h"

namespace tg {

namespace {

constexpr wchar_t kShieldClass[] = L"OLEDGuard.PointerShield";

#ifdef TG_TEST_HOOKS
// Test builds only: with hold.flag next to the exe, mouse movement does not
// take the shield down (clicks still do), so a script can look at it.
bool HoldForTest() {
    wchar_t path[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return false;
    wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - path), L"hold.flag");
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}
#endif

}  // namespace

bool PointerShield::RegisterWindowClass(HINSTANCE inst) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = &PointerShield::WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = kShieldClass;  // no class cursor: WM_SETCURSOR decides
    return RegisterClassExW(&wc) != 0;
}

PointerShield::~PointerShield() {
    if (hwnd_) DestroyWindow(hwnd_);
}

void PointerShield::Show(HINSTANCE inst, const RECT& monitor) {
    if (!hwnd_) {
        // No redirection bitmap and nothing composed into it: invisible, yet
        // an ordinary window for hit-testing.
        hwnd_ = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
                                    WS_EX_NOACTIVATE,
                                kShieldClass, L"OLED Guard pointer shield", WS_POPUP, 0, 0, 0, 0,
                                nullptr, nullptr, inst, this);
        if (!hwnd_) return;
        // Explorer treats a monitor-sized window as a fullscreen app and
        // lowers the taskbar; this property opts out (see Overlay::Create).
        SetPropW(hwnd_, L"NonRudeHWND", reinterpret_cast<HANDLE>(static_cast<INT_PTR>(1)));
    }
    GetCursorPos(&shownAt_);
    // One pixel row short of the monitor, so that no Windows build can take
    // it for a fullscreen app even without the property.
    SetWindowPos(hwnd_, HWND_TOPMOST, monitor.left, monitor.top, monitor.right - monitor.left,
                 monitor.bottom - monitor.top - 1, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    visible_ = true;
}

void PointerShield::Hide() {
    if (hwnd_ && visible_) ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
}

void PointerShield::Wake() {
    Hide();  // at once: the pointer must never lag behind the hand
    if (owner_) PostMessageW(owner_, wakeMessage_, 0, 0);
}

LRESULT CALLBACK PointerShield::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PointerShield* self;
    if (msg == WM_NCCREATE) {
        self = static_cast<PointerShield*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<PointerShield*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

    switch (msg) {
    case WM_SETCURSOR:
        SetCursor(nullptr);
        return TRUE;

    case WM_MOUSEMOVE: {
        // Windows also sends this when a window appears under a pointer that
        // did not move; only a real movement counts.
        POINT now{};
        GetCursorPos(&now);
        if (now.x == self->shownAt_.x && now.y == self->shownAt_.y) return 0;
#ifdef TG_TEST_HOOKS
        if (HoldForTest()) return 0;
#endif
        self->Wake();
        return 0;
    }

    case WM_MOUSEACTIVATE:  // a click: wake up, and do not pass it on
        self->Wake();
        return MA_NOACTIVATEANDEAT;

    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
    case WM_POINTERDOWN:
        self->Wake();
        return 0;

    case WM_NCDESTROY:
        RemovePropW(hwnd, L"NonRudeHWND");
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        self->hwnd_ = nullptr;
        self->visible_ = false;
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace tg
