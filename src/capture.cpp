#include "capture.hpp"

#include <cstring>

using Microsoft::WRL::ComPtr;

void ScreenCapture::reset() {
    view_.Reset();
    mips_.Reset();
    staging_.Reset();
    duplication_.Reset();
    context_.Reset();
    device_.Reset();
}

bool ScreenCapture::open() {
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(factory.GetAddressOf()))))
        return false;

    // The primary screen is the one whose top left corner is 0,0.
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, adapter.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++a) {
        ComPtr<IDXGIOutput> output;
        for (UINT o = 0; adapter->EnumOutputs(o, output.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++o) {
            DXGI_OUTPUT_DESC desc;
            if (FAILED(output->GetDesc(&desc)) || !desc.AttachedToDesktop || desc.DesktopCoordinates.left != 0 ||
                desc.DesktopCoordinates.top != 0)
                continue;
            ComPtr<IDXGIOutput1> output1;
            if (FAILED(output.As(&output1)) ||
                FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                         D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                                         device_.ReleaseAndGetAddressOf(), nullptr, context_.ReleaseAndGetAddressOf())) ||
                FAILED(output1->DuplicateOutput(device_.Get(), duplication_.ReleaseAndGetAddressOf()))) {
                reset();
                return false;
            }
            DXGI_OUTDUPL_DESC dd;
            duplication_->GetDesc(&dd);
            // DXGI_MODE_ROTATION counts clockwise quarter turns from 1 (unrotated).
            quarterTurns_ = dd.Rotation > DXGI_MODE_ROTATION_IDENTITY ? dd.Rotation - DXGI_MODE_ROTATION_IDENTITY : 0;
            screenWidth_ = screenHeight_ = 0;
            first_ = true;
            return true;
        }
    }
    return false;
}

bool ScreenCapture::prepare(const D3D11_TEXTURE2D_DESC& screen) {
    if (screen.Width == screenWidth_ && screen.Height == screenHeight_) return true;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = screen.Width;
    td.Height = screen.Height;
    td.MipLevels = 0;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    level_ = 0;
    width_ = td.Width;
    height_ = td.Height;
    while (width_ > 96) {
        ++level_;
        width_ = width_ / 2;
        height_ = height_ > 1 ? height_ / 2 : 1;
    }
    D3D11_TEXTURE2D_DESC sd = td;
    sd.Width = width_;
    sd.Height = height_;
    sd.MipLevels = 1;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.MiscFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, mips_.ReleaseAndGetAddressOf())) ||
        FAILED(device_->CreateShaderResourceView(mips_.Get(), nullptr, view_.ReleaseAndGetAddressOf())) ||
        FAILED(device_->CreateTexture2D(&sd, nullptr, staging_.ReleaseAndGetAddressOf())))
        return false;
    screenWidth_ = screen.Width;
    screenHeight_ = screen.Height;
    return true;
}

ScreenCapture::Result ScreenCapture::next(Frame& frame, int timeoutMs) {
    // Fails on the lock screen, during UAC prompts and while the display mode changes: try again later.
    if (!duplication_ && !open()) return Result::Unavailable;

    DXGI_OUTDUPL_FRAME_INFO info{};
    ComPtr<IDXGIResource> resource;
    const HRESULT hr = duplication_->AcquireNextFrame(timeoutMs, &info, resource.GetAddressOf());
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) return Result::NoChange;
    if (FAILED(hr)) {
        reset();
        return Result::Unavailable;
    }
    // presentTime 0 means only the mouse pointer moved.
    const bool changed = first_ || info.LastPresentTime.QuadPart != 0;
    ComPtr<ID3D11Texture2D> screen;
    bool copied = false;
    if (changed && SUCCEEDED(resource.As(&screen))) {
        D3D11_TEXTURE2D_DESC desc;
        screen->GetDesc(&desc);
        if (prepare(desc)) {
            context_->CopySubresourceRegion(mips_.Get(), 0, 0, 0, 0, screen.Get(), 0, nullptr);
            copied = true;
        }
    }
    // Release at once so that Windows keeps collecting newer frames while we work.
    duplication_->ReleaseFrame();
    if (!copied) return Result::NoChange;

    context_->GenerateMips(view_.Get());
    context_->CopySubresourceRegion(staging_.Get(), 0, 0, 0, 0, mips_.Get(), level_, nullptr);
    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(context_->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        reset();
        return Result::Unavailable;
    }
    pixels_.resize(static_cast<size_t>(width_) * height_ * 4);
    for (UINT y = 0; y < height_; ++y)
        std::memcpy(&pixels_[static_cast<size_t>(y) * width_ * 4],
                    static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch, width_ * 4);
    context_->Unmap(staging_.Get(), 0);

    first_ = false;
    frame.image = rotated(Image{static_cast<int>(width_), static_cast<int>(height_), static_cast<int>(width_) * 4,
                                pixels_.data()},
                          quarterTurns_, turned_);
    frame.protectedContent = info.ProtectedContentMaskedOut != FALSE;
    frame.presentTime = info.LastPresentTime.QuadPart;
    return Result::NewFrame;
}
