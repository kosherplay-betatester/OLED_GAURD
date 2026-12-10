#pragma once

#include "Common.h"
#include "Effects.h"
#include "Graphics.h"
#include "Settings.h"

#include <d2d1.h>
#include <dwrite.h>

namespace tg {

// What the settings window needs from the App.
class SettingsHost {
public:
    virtual Settings& GetSettings() = 0;
    // The user changed something: apply it live and save it soon.
    virtual void OnSettingsChanged() = 0;
    virtual Graphics& GetGraphics() = 0;
    // Windows "Animation effects" (off: every dim stays still).
    virtual bool AnimationsOn() const = 0;

protected:
    ~SettingsHost() = default;
};

// The settings window. One plain Win32 window drawn with Direct2D, so it looks
// the same in dark and light mode; the preview strip is the real effect,
// running on DirectComposition on top of a mock taskbar. Two pages: what to
// protect, and how the dim looks and behaves.
class SettingsWindow {
public:
    SettingsWindow(HINSTANCE inst, SettingsHost& host);
    ~SettingsWindow();

    void Show();  // creates the window or brings it to the front
    void Close();
    bool IsOpen() const { return hwnd_ != nullptr; }
    HWND Hwnd() const { return hwnd_; }

    // Settings were changed elsewhere (tray menu), or the theme/monitors did.
    void Refresh();
    // Drops everything tied to the graphics devices (before a device reset).
    void ReleaseGraphics();

private:
    enum class Kind { Segments, Slider, Check, Color };
    struct Widget {
        Kind kind;
        int id;
        D2D1_RECT_F rect;  // DIPs
        std::wstring label;
        std::vector<std::wstring> options;  // Segments
        int min = 0, max = 0, step = 1;     // Slider
        bool enabled = true;
    };
    struct Header {
        std::wstring text;
        D2D1_RECT_F rect;
    };
    struct Palette {
        D2D1_COLOR_F bg, text, subtle, control, border, accent, onAccent, track, thumb;
    };

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    void Layout();
    float LayoutPage(int page);  // fills the widget lists, returns the client height
    Profile& P() const;          // the profile being edited
    void PickColor();
    void UpdateState();  // labels, enabled flags, readout, preview
    void ApplyTheme();
    void ResizeToLayout();
    void BuildPreview();

    int Get(int id) const;
    void Set(int id, int value);
    std::wstring Format(int id, int value) const;
    void Changed();

    void Paint();
    bool EnsureRenderTarget();
    void DrawPreviewBackdrop();
    void DrawWidget(const Widget& w, bool hovered, bool focused);
    void Text(const std::wstring& text, const D2D1_RECT_F& rect, IDWriteTextFormat* format,
              const D2D1_COLOR_F& color, DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING);
    void Fill(const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& color);
    void Stroke(const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& color, float width = 1.0f);

    int HitTest(float x, float y) const;
    void Click(int index, float x);
    void DragSlider(int index, float x);
    void MoveFocus(int delta);
    void Adjust(int index, int delta);
    D2D1_POINT_2F ToDip(LPARAM lp) const;

    HINSTANCE inst_;
    SettingsHost& host_;
    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    bool dark_ = false;
    bool taskbarDark_ = true;
    Palette colors_{};

    std::vector<Widget> widgets_;
    std::vector<Header> headers_;
    std::vector<Header> hints_;  // small explanatory text
    std::vector<MonitorEntry> monitors_;
    D2D1_RECT_F previewRect_{};
    D2D1_RECT_F readoutRect_{};
    D2D1_RECT_F noteRect_{};
    float clientHeight_ = 0.0f;
    std::wstring readout_;
    std::wstring note_;
    bool autoStart_ = false;
    int page_ = 0;
    size_t selected_ = 0;      // monitor being edited (separate settings)
    bool relayout_ = false;    // the last change alters the layout
    bool viewChange_ = false;  // the last change was navigation, not a setting

    int hover_ = -1;
    int focus_ = -1;
    int drag_ = -1;
    bool focusVisible_ = false;
    bool tracking_ = false;

    ComPtr<ID2D1Factory> d2d_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<ID2D1DCRenderTarget> rt_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<ID2D1StrokeStyle> roundStroke_;
    ComPtr<IDWriteTextFormat> body_;
    ComPtr<IDWriteTextFormat> strong_;
    ComPtr<IDWriteTextFormat> small_;
    ComPtr<IDWriteTextFormat> title_;

    // live preview
    unsigned generation_ = 0;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual2> previewRoot_;
    EffectTree preview_;
};

}  // namespace tg
