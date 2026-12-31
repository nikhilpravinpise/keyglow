// A small copy of the primary screen through DXGI Desktop Duplication. The GPU does the shrinking.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <vector>

#include "colour.hpp"

class ScreenCapture {
public:
    enum class Result { NewFrame, NoChange, Unavailable };

    struct Frame {
        Image image;                    // valid until the next call
        bool protectedContent = false;  // Windows blanked copy-protected video
        LONGLONG presentTime = 0;       // QueryPerformanceCounter ticks
    };

    // Waits up to timeoutMs for the screen to change.
    Result next(Frame& frame, int timeoutMs);

private:
    bool open();
    void reset();

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGIOutputDuplication> duplication_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> mips_, staging_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view_;
    UINT level_ = 0, width_ = 0, height_ = 0;
    bool first_ = true;
    std::vector<uint8_t> pixels_;
};
