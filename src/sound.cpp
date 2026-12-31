#include "sound.hpp"

#include <algorithm>
#include <cmath>

namespace {

constexpr float kQuietest = 0.0005f, kSilence = 0.0001f;  // about -66 and -80 dBFS

Rgb fromHue(float hue, float value) {
    const float h = (hue - std::floor(hue)) * 6;
    const float x = 1 - std::fabs(std::fmod(h, 2.0f) - 1);
    float r = 0, g = 0, b = 0;
    if (h < 1) r = 1, g = x;
    else if (h < 2) r = x, g = 1;
    else if (h < 3) g = 1, b = x;
    else if (h < 4) g = x, b = 1;
    else if (h < 5) r = x, b = 1;
    else r = 1, b = x;
    return Rgb{static_cast<uint8_t>(std::lround(r * value * 255)), static_cast<uint8_t>(std::lround(g * value * 255)),
               static_cast<uint8_t>(std::lround(b * value * 255))};
}

}  // namespace

void SoundColours::feed(const float* samples, int count) {
    // Split into below 200 Hz, 200 Hz to 2 kHz, and above.
    const float lowStep = 1 - std::exp(-6.2831853f * 200 / rate_);
    const float midStep = 1 - std::exp(-6.2831853f * 2000 / rate_);
    for (int i = 0; i < count; ++i) {
        low_ += lowStep * (samples[i] - low_);
        mid_ += midStep * (samples[i] - mid_);
        const float band[3] = {low_, mid_ - low_, samples[i] - mid_};
        for (int k = 0; k < 3; ++k) energy_[k] += band[k] * band[k];
    }
    heard_ += count;
}

std::vector<Rgb> SoundColours::take(int zones) {
    float rms[3];
    for (int k = 0; k < 3; ++k) {
        rms[k] = heard_ ? static_cast<float>(std::sqrt(energy_[k] / heard_)) : 0;
        energy_[k] = 0;
    }
    // The loudest recent moment sets full scale, so quiet films still light up. A weak band is
    // boosted up to four times more than the strongest one, no further.
    loudest_ = std::max({rms[0], rms[1], rms[2], loudest_ * 0.97f, kQuietest});
    for (int k = 0; k < 3; ++k) {
        peak_[k] = std::max({rms[k], peak_[k] * 0.97f, loudest_ / 4});
        const float target = rms[k] < kSilence ? 0 : rms[k] / peak_[k];
        level_[k] = target > level_[k] ? target : level_[k] * 0.6f + target * 0.4f;
    }
    heard_ = 0;
    hue_ += 0.004f + level_[0] * 0.01f;

    std::vector<Rgb> out;
    for (int z = 0; z < zones; ++z) {
        const float at = zones > 1 ? 2.0f * z / (zones - 1) : 0;  // 0 = bass, 2 = treble
        const int a = std::min(static_cast<int>(at), 1);
        const float level = level_[a] * (1 - (at - a)) + level_[a + 1] * (at - a);
        out.push_back(fromHue(hue_ + z * 0.12f, level < 0.04f ? 0 : std::min(1.0f, level)));
    }
    return out;
}
