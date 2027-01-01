#include "sound.hpp"

#include <algorithm>
#include <cmath>

namespace {

constexpr float kQuietest = 0.0005f, kSilence = 0.0001f;  // about -66 and -80 dBFS
constexpr float kLeastSwing = 0.25f;                       // of the ceiling; smaller changes stay dim
constexpr float kFallPerSecond = 5.0f;                     // a hit is gone two keyboard updates later
constexpr float kGlow = 0.45f;                             // for sound with no beat, before the curve
constexpr float kDimmest = 0.12f;                          // of full brightness: the keys never go out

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
    const int block = rate_ / 50;  // 20 ms: short enough that a drum hit is not averaged away
    for (int i = 0; i < count; ++i) {
        // Two filters in a row, so that a loud treble note does not show up as bass.
        low_[0] += lowStep * (samples[i] - low_[0]);
        low_[1] += lowStep * (low_[0] - low_[1]);
        mid_[0] += midStep * (samples[i] - mid_[0]);
        mid_[1] += midStep * (mid_[0] - mid_[1]);
        const float band[3] = {low_[1], mid_[1] - low_[1], samples[i] - mid_[1]};
        for (int k = 0; k < 3; ++k) energy_[k] += band[k] * band[k];
        if (++blockFill_ < block) continue;
        for (int k = 0; k < 3; ++k) {
            hit_[k] = std::max(hit_[k], static_cast<float>(std::sqrt(energy_[k] / block)));
            energy_[k] = 0;
        }
        blockFill_ = 0;
    }
}

std::vector<Rgb> SoundColours::take(int zones, float seconds) {
    loudest_ = std::max({hit_[0], hit_[1], hit_[2], loudest_ * std::exp(-seconds / 5), kQuietest});
    // Where each band sits between its own recent quiet and recent loud, 0 to 1.
    float jump[3], share[3];
    for (int k = 0; k < 3; ++k) {
        const float heard = hit_[k] < kSilence ? 0 : hit_[k];
        hit_[k] = 0;
        // The loudest/16 limit stops a nearly empty band from turning its faint noise into flashes.
        ceiling_[k] = std::max({heard, ceiling_[k] * std::exp(-seconds / 3), loudest_ / 16});
        floor_[k] = heard < floor_[k] ? heard : floor_[k] + (heard - floor_[k]) * (1 - std::exp(-seconds / 1.5f));
        const float swing = std::max(ceiling_[k] - floor_[k], ceiling_[k] * kLeastSwing);
        jump[k] = std::clamp((heard - floor_[k]) / swing, 0.0f, 1.0f);
        share[k] = heard / ceiling_[k];
    }
    movement_ = std::max({jump[0], jump[1], jump[2], movement_ - seconds / 2});

    for (int k = 0; k < 3; ++k) {
        // A bass hit kicks the whole keyboard, the other bands only their own side.
        const float target = std::max({jump[k], jump[0], kGlow * (1 - movement_) * share[k]});
        level_[k] = std::max(target, level_[k] - seconds * kFallPerSecond);
    }
    hue_ += seconds * (0.04f + jump[0] * 0.06f);

    std::vector<Rgb> out;
    for (int z = 0; z < zones; ++z) {
        const float at = zones > 1 ? 2.0f * z / (zones - 1) : 0;  // 0 = bass, 2 = treble
        const int a = std::min(static_cast<int>(at), 1);
        const float level = level_[a] * (1 - (at - a)) + level_[a + 1] * (at - a);
        // Squared, because a half lit key looks far more than half bright.
        const float value = level > 0.96f ? 1 : level * level;
        out.push_back(fromHue(hue_ + z * 0.12f, kDimmest + (1 - kDimmest) * value));
    }
    return out;
}
