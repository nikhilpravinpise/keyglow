// Turns sound into zone colours, for music and for video that Windows will not let anyone capture. The
// keys bounce: a soft glow between hits, full on a hit. The keyboard only takes about seven colours a second, so all of
// the movement has to come from contrast.
#pragma once
#include <vector>

#include "rgb.hpp"

class SoundColours {
public:
    explicit SoundColours(int sampleRate = 48000) : rate_(sampleRate) {}

    // Mono samples in -1..1, everything heard since the previous call.
    void feed(const float* samples, int count);
    // Colours for `zones` zones ordered left to right: bass on the left, treble on the right.
    // `seconds` is the time since the previous call.
    std::vector<Rgb> take(int zones, float seconds);

private:
    int rate_;
    float low_[2] = {0, 0}, mid_[2] = {0, 0};  // filter states
    double energy_[3] = {0, 0, 0};
    int blockFill_ = 0;
    float hit_[3] = {0, 0, 0};  // loudest 20 ms of each band since the previous call
    float floor_[3] = {0, 0, 0}, ceiling_[3] = {0, 0, 0}, loudest_ = 0;
    float level_[3] = {0, 0, 0};
    float movement_ = 0;  // how much the sound has been jumping lately
    float hue_ = 0;
};
