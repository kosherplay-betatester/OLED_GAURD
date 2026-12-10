#include "Graphics.h"

namespace tg {

bool Graphics::Ensure() {
    if (dcomp_) return true;

    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    // The software rasteriser on purpose. This device only paints a few static
    // surfaces once; DWM then composes and animates them on the real GPU. Not
    // loading the GPU driver into our process saves ~30 MB of RAM and a dozen
    // threads, and never keeps a laptop's discrete GPU awake.
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0,
                                   D3D11_SDK_VERSION, &d3d_, nullptr, nullptr);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0,
                               D3D11_SDK_VERSION, &d3d_, nullptr, nullptr);
    }

    ComPtr<IDXGIDevice> dxgi;
    if (SUCCEEDED(hr)) hr = d3d_.As(&dxgi);
    if (SUCCEEDED(hr)) hr = D2D1CreateDevice(dxgi.Get(), nullptr, &d2d_);
    if (SUCCEEDED(hr)) hr = DCompositionCreateDevice2(d2d_.Get(), IID_PPV_ARGS(&dcomp_));
    if (FAILED(hr)) {
        Log(L"Graphics: device creation failed, hr=0x%08X", static_cast<unsigned>(hr));
        Reset();
        return false;
    }

    ++generation_;
    Log(L"Graphics: devices created (generation %u)", generation_);
    return true;
}

bool Graphics::IsLost() const {
    return d3d_ && d3d_->GetDeviceRemovedReason() != S_OK;
}

void Graphics::Reset() {
    dcomp_.Reset();
    d2d_.Reset();
    d3d_.Reset();
    dirty_ = false;
}

ComPtr<IDCompositionSurface> Graphics::MakeSurface(int width, int height,
                                                  const uint32_t* pixels) {
    if (!dcomp_ || width <= 0 || height <= 0) return nullptr;

    ComPtr<IDCompositionSurface> surface;
    HRESULT hr = dcomp_->CreateSurface(static_cast<UINT>(width), static_cast<UINT>(height),
                                       DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED,
                                       &surface);
    ComPtr<ID2D1DeviceContext> dc;
    POINT offset{};
    if (SUCCEEDED(hr)) hr = surface->BeginDraw(nullptr, IID_PPV_ARGS(&dc), &offset);
    if (SUCCEEDED(hr)) {
        // The surface lives inside a shared atlas: draw only inside our part.
        const D2D1_RECT_F area =
            D2D1::RectF(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
        dc->SetDpi(96.0f, 96.0f);
        dc->SetTransform(D2D1::Matrix3x2F::Translation(static_cast<float>(offset.x),
                                                       static_cast<float>(offset.y)));
        dc->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_ALIASED);
        HRESULT drawHr = S_OK;
        if (pixels) {
            ComPtr<ID2D1Bitmap> bitmap;
            drawHr = dc->CreateBitmap(
                D2D1::SizeU(static_cast<UINT32>(width), static_cast<UINT32>(height)), pixels,
                static_cast<UINT32>(width) * 4,
                D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                         D2D1_ALPHA_MODE_PREMULTIPLIED)),
                &bitmap);
            if (SUCCEEDED(drawHr)) {
                dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);
                dc->DrawBitmap(bitmap.Get(), &area, 1.0f,
                               D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR, &area);
                dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
            }
        } else {
            dc->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f));
        }
        dc->PopAxisAlignedClip();
        dc.Reset();
        hr = surface->EndDraw();
        if (SUCCEEDED(hr)) hr = drawHr;
    }
    if (FAILED(hr)) {
        Log(L"Graphics: MakeSurface %dx%d failed, hr=0x%08X", width, height,
            static_cast<unsigned>(hr));
        return nullptr;
    }
    return surface;
}

void Graphics::Commit() {
    if (!dirty_ || !dcomp_) return;
    dirty_ = false;
    const HRESULT hr = dcomp_->Commit();
    if (FAILED(hr)) Log(L"Graphics: Commit failed, hr=0x%08X", static_cast<unsigned>(hr));
}

}  // namespace tg
