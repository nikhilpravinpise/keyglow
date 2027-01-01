// Listens to whatever the default speakers are playing (WASAPI loopback). Nothing is recorded.
#pragma once
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <string>
#include <vector>

#include "sound.hpp"

class AudioLoopback {
public:
    ~AudioLoopback() { reset(); }
    // Colours for what has played since the previous call, bass on the left.
    std::vector<Rgb> colours(int zones);

private:
    bool open();
    void reset();
    std::wstring defaultDeviceId();

    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> devices_;
    Microsoft::WRL::ComPtr<IAudioClient> client_;
    Microsoft::WRL::ComPtr<IAudioCaptureClient> capture_;
    std::wstring deviceId_;
    ULONGLONG checked_ = 0;
    LONGLONG taken_ = 0;  // when colours were last taken, in performance counter ticks
    int channels_ = 2;
    bool floating_ = true;
    SoundColours sound_;
    std::vector<float> mono_;
};
