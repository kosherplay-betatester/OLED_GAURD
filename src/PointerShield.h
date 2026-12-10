#pragma once

#include "Common.h"

namespace tg {

// Hides the mouse pointer on one monitor while the user is away, the way a
// screen saver does: an invisible window on top of everything owns the
// pointer and sets it to "none". The window has no bitmap at all, so it costs
// DWM nothing. It lives in this process, so the pointer is back the moment
// OLED Guard exits, however it exits.
//
// The first real mouse movement, click or wheel turn is reported to `owner`
// with `wakeMessage`; a click that lands on the shield is swallowed (it woke
// the screen, it should not also press whatever is underneath).
class PointerShield {
public:
    static bool RegisterWindowClass(HINSTANCE inst);

    PointerShield(HWND owner, UINT wakeMessage) : owner_(owner), wakeMessage_(wakeMessage) {}
    ~PointerShield();
    PointerShield(const PointerShield&) = delete;
    PointerShield& operator=(const PointerShield&) = delete;

    void Show(HINSTANCE inst, const RECT& monitor);
    void Hide();
    bool Visible() const { return visible_; }

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    void Wake();

    HWND owner_;
    UINT wakeMessage_;
    HWND hwnd_ = nullptr;
    bool visible_ = false;
    POINT shownAt_{};  // pointer position when the shield went up
};

}  // namespace tg
