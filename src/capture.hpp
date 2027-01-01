// A small copy of the primary screen through DXGI Desktop Duplication. The GPU does the shrinking.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <vector>

#include "sources.hpp"

class ScreenCapture : public ScreenSource {
public:
    Result next(Frame& frame, int timeoutMs) override;

private:
    bool open();
    bool prepare(const D3D11_TEXTURE2D_DESC& screen);  // textures that fit the captured surface
    void reset();

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGIOutputDuplication> duplication_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> mips_, staging_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view_;
    UINT level_ = 0, width_ = 0, height_ = 0, screenWidth_ = 0, screenHeight_ = 0;
    int quarterTurns_ = 0;
    bool first_ = true;
    std::vector<uint8_t> pixels_, turned_;
};
