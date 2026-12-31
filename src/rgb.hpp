#pragma once
#include <cstdint>
#include <cstdlib>
#include <vector>

struct Rgb {
    uint8_t r = 0, g = 0, b = 0;
    bool operator==(const Rgb& o) const { return r == o.r && g == o.g && b == o.b; }
    bool operator!=(const Rgb& o) const { return !(*this == o); }
};

// True when some channel of some zone differs by at least `threshold`.
inline bool differs(const std::vector<Rgb>& a, const std::vector<Rgb>& b, int threshold) {
    if (a.size() != b.size()) return true;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::abs(a[i].r - b[i].r) >= threshold || std::abs(a[i].g - b[i].g) >= threshold ||
            std::abs(a[i].b - b[i].b) >= threshold)
            return true;
    return false;
}
