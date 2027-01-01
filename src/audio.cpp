#include "audio.hpp"

#include <mmreg.h>
#include <algorithm>

using Microsoft::WRL::ComPtr;

void AudioLoopback::reset() {
    if (client_) client_->Stop();
    capture_.Reset();
    client_.Reset();
}

std::wstring AudioLoopback::defaultDeviceId() {
    ComPtr<IMMDevice> device;
    LPWSTR id = nullptr;
    if (!devices_ || FAILED(devices_->GetDefaultAudioEndpoint(eRender, eConsole, device.GetAddressOf())) ||
        FAILED(device->GetId(&id)))
        return {};
    std::wstring out = id;
    CoTaskMemFree(id);
    return out;
}

bool AudioLoopback::open() {
    if (!devices_ &&
        FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void**>(devices_.GetAddressOf()))))
        return false;
    ComPtr<IMMDevice> device;
    if (FAILED(devices_->GetDefaultAudioEndpoint(eRender, eConsole, device.GetAddressOf())) ||
        FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void**>(client_.ReleaseAndGetAddressOf()))))
        return false;
    WAVEFORMATEX* format = nullptr;
    if (FAILED(client_->GetMixFormat(&format))) {
        reset();
        return false;
    }
    channels_ = format->nChannels;
    floating_ = format->wBitsPerSample == 32;  // the shared mix format is float32 or, rarely, int16
    const int rate = static_cast<int>(format->nSamplesPerSec);
    const HRESULT hr = client_->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                                           2000000 /* 200 ms */, 0, format, nullptr);
    CoTaskMemFree(format);
    if (FAILED(hr) ||
        FAILED(client_->GetService(__uuidof(IAudioCaptureClient),
                                   reinterpret_cast<void**>(capture_.ReleaseAndGetAddressOf()))) ||
        FAILED(client_->Start())) {
        reset();
        return false;
    }
    sound_ = SoundColours(rate);
    deviceId_ = defaultDeviceId();
    return true;
}

std::vector<Rgb> AudioLoopback::colours(int zones) {
    const ULONGLONG now = GetTickCount64();
    if (now - checked_ > 1500) {
        checked_ = now;
        if (capture_ && defaultDeviceId() != deviceId_) reset();  // headphones plugged in, say
    }
    // With no device (or none that can be listened to) look again once a second, and glow meanwhile.
    if (!capture_ && (!tried_ || now - tried_ >= 1000)) {
        tried_ = now;
        open();
    }
    if (capture_) listen();

    LARGE_INTEGER time, frequency;
    QueryPerformanceCounter(&time);
    QueryPerformanceFrequency(&frequency);
    const float seconds = taken_ ? std::min(1.0f, static_cast<float>(time.QuadPart - taken_) / frequency.QuadPart) : 0.1f;
    taken_ = time.QuadPart;
    return sound_.take(zones, seconds);
}

void AudioLoopback::listen() {
    UINT32 packet = 0;
    HRESULT hr;
    while (SUCCEEDED(hr = capture_->GetNextPacketSize(&packet)) && packet) {
        BYTE* data = nullptr;
        UINT32 frames = 0;
        DWORD flags = 0;
        if (FAILED(hr = capture_->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
        mono_.assign(frames, 0.0f);
        if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
            for (UINT32 i = 0; i < frames; ++i) {
                float sum = 0;
                for (int c = 0; c < channels_; ++c)
                    sum += floating_ ? reinterpret_cast<const float*>(data)[i * channels_ + c]
                                     : reinterpret_cast<const int16_t*>(data)[i * channels_ + c] / 32768.0f;
                mono_[i] = sum / channels_;
            }
        }
        sound_.feed(mono_.data(), static_cast<int>(frames));
        capture_->ReleaseBuffer(frames);
    }
    if (FAILED(hr)) reset();
}
