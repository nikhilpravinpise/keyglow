// Colours are worked out per zone. A keyboard with a few lamps has one zone per lamp; one with many
// (a lamp per key) is split into four zones from left to right, so it looks the same and stays quick.
#pragma once
#include <algorithm>
#include <vector>

struct Zones {
    std::vector<float> x;  // horizontal centre of each zone, 0..1
    std::vector<int> of;   // which zone each lamp belongs to, in lamp order
};

inline Zones zonesFor(const std::vector<float>& lampX) {
    constexpr int kMostLampsAsZones = 8, kZones = 4;
    Zones z;
    const int n = static_cast<int>(lampX.size());
    if (n <= kMostLampsAsZones) {
        z.x = lampX;
        for (int i = 0; i < n; ++i) z.of.push_back(i);
        return z;
    }
    for (int i = 0; i < kZones; ++i) z.x.push_back((i + 0.5f) / kZones);
    for (float x : lampX) z.of.push_back(std::clamp(static_cast<int>(x * kZones), 0, kZones - 1));
    return z;
}
