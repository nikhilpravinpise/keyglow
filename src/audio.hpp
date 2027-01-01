// Listens to whatever the default speakers are playing (WASAPI loopback). Nothing is recorded.
#pragma once
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <string>
#include <vector>

#include "sound.hpp"
#include "sources.hpp"

class AudioLoopback : public AudioSource {
public:
    ~AudioLoopback() override { reset(); }
    std::vector<Rgb> colours(int zones) override;
    bool available() const override { return capture_ != nullptr; }

private:
    bool open();
    void reset();
    void listen();
    std::wstring defaultDeviceId();

    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> devices_;
    Microsoft::WRL::ComPtr<IAudioClient> client_;
    Microsoft::WRL::ComPtr<IAudioCaptureClient> capture_;  // set only while listening
    std::wstring deviceId_;
    ULONGLONG checked_ = 0, tried_ = 0;
    LONGLONG taken_ = 0;  // when colours were last taken, in performance counter ticks
    int channels_ = 2;
    bool floating_ = true;
    SoundColours sound_;
    std::vector<float> mono_;
};
