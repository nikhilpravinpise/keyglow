// Turns sound into zone colours, for video that Windows will not let anyone capture.
#pragma once
#include <vector>

#include "rgb.hpp"

class SoundColours {
public:
    explicit SoundColours(int sampleRate = 48000) : rate_(sampleRate) {}

    // Mono samples in -1..1, everything heard since the previous call.
    void feed(const float* samples, int count);
    // Colours for `zones` zones ordered left to right: bass on the left, treble on the right.
    std::vector<Rgb> take(int zones);

private:
    int rate_;
    float low_ = 0, mid_ = 0;  // one-pole filter states
    double energy_[3] = {0, 0, 0};
    int heard_ = 0;
    float level_[3] = {0, 0, 0}, peak_[3] = {0, 0, 0}, loudest_ = 0;
    float hue_ = 0;
};
