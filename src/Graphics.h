#pragma once

#include "Common.h"

namespace tg {

// The D3D11 / Direct2D / DirectComposition devices shared by every overlay.
// Direct2D only paints the (static) surfaces, once; everything on screen is
// composed and animated by DWM through DirectComposition.
class Graphics {
public:
    // Creates the devices if they do not exist yet. Cheap when they do.
    bool Ensure();
    // True when the device was removed/reset and everything must be rebuilt.
    bool IsLost() const;
    // Drops all devices. Every user must release its resources first.
    void Reset();

    IDCompositionDesktopDevice* Dcomp() const { return dcomp_.Get(); }
    // Bumped each time the devices are (re)created, so users can tell that
    // what they hold belongs to a dead device.
    unsigned Generation() const { return generation_; }

    // A surface filled from premultiplied BGRA pixels (width * height of
    // them), or with opaque black when `pixels` is null.
    ComPtr<IDCompositionSurface> MakeSurface(int width, int height, const uint32_t* pixels);

    void MarkDirty() { dirty_ = true; }
    // Sends pending visual-tree changes to DWM. No-op when nothing changed.
    void Commit();

private:
    ComPtr<ID3D11Device> d3d_;
    ComPtr<ID2D1Device> d2d_;
    ComPtr<IDCompositionDesktopDevice> dcomp_;
    unsigned generation_ = 0;
    bool dirty_ = false;
};

}  // namespace tg
