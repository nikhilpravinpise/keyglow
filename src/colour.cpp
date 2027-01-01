#include "colour.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace {

constexpr float kBarLevel = 16.0f / 255;  // darker than this everywhere in a line = black bar
constexpr float kMaxBar = 0.3f;           // never trim more than this from one side

float brightest(const Image& im, int x, int y) {
    const uint8_t* p = im.bgra + y * im.stride + x * 4;
    return std::max({p[0], p[1], p[2]}) / 255.0f;
}

bool rowIsDark(const Image& im, int y) {
    for (int x = 0; x < im.width; ++x)
        if (brightest(im, x, y) > kBarLevel) return false;
    return true;
}

bool columnIsDark(const Image& im, int x) {
    for (int y = 0; y < im.height; ++y)
        if (brightest(im, x, y) > kBarLevel) return false;
    return true;
}

struct Area {
    int left, top, right, bottom;  // right and bottom are exclusive
};

// The picture without letterbox or pillarbox bars.
Area content(const Image& im) {
    Area a{0, 0, im.width, im.height};
    const int maxX = static_cast<int>(im.width * kMaxBar), maxY = static_cast<int>(im.height * kMaxBar);
    while (a.top < maxY && rowIsDark(im, a.top)) ++a.top;
    while (im.height - a.bottom < maxY && rowIsDark(im, a.bottom - 1)) --a.bottom;
    while (a.left < maxX && columnIsDark(im, a.left)) ++a.left;
    while (im.width - a.right < maxX && columnIsDark(im, a.right - 1)) --a.right;
    return a;
}

float smoothstep(float low, float high, float v) {
    const float t = std::clamp((v - low) / (high - low), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

Rgb zoneColour(const Image& im, int left, int top, int right, int bottom) {
    float sum[3] = {0, 0, 0}, weights = 0, light = 0;
    int pixels = 0;
    for (int y = top; y < bottom; ++y) {
        const uint8_t* row = im.bgra + y * im.stride;
        for (int x = left; x < right; ++x) {
            const float b = row[x * 4] / 255.0f, g = row[x * 4 + 1] / 255.0f, r = row[x * 4 + 2] / 255.0f;
            const float high = std::max({r, g, b}), low = std::min({r, g, b});
            const float saturation = high > 0 ? (high - low) / high : 0;
            // Colourful pixels count for far more than grey ones, so white text does not wash a scene out.
            const float w = 0.04f * high + saturation * saturation * high;
            sum[0] += r * w;
            sum[1] += g * w;
            sum[2] += b * w;
            weights += w;
            light += high;
            ++pixels;
        }
    }
    if (!pixels || weights <= 0) return {};

    float c[3] = {sum[0] / weights, sum[1] / weights, sum[2] / weights};
    const float high = std::max({c[0], c[1], c[2]});
    if (high <= 0) return {};
    // Full brightness, then a gamma and saturation push because LEDs look paler than the screen.
    const float fade = smoothstep(0.02f, 0.12f, light / pixels);
    for (float& v : c) {
        v = std::max(0.0f, 1 - (1 - v / high) * 1.25f);
        v = std::pow(v, 1.6f) * fade;
    }
    return Rgb{static_cast<uint8_t>(std::lround(c[0] * 255)), static_cast<uint8_t>(std::lround(c[1] * 255)),
               static_cast<uint8_t>(std::lround(c[2] * 255))};
}

}  // namespace

bool mostlyBlack(const Image& image) {
    if (!image.bgra || image.width < 1 || image.height < 1) return true;
    int dark = 0;
    for (int y = 0; y < image.height; ++y)
        for (int x = 0; x < image.width; ++x)
            if (brightest(image, x, y) <= 24.0f / 255) ++dark;
    return dark * 10 >= image.width * image.height * 9;
}

std::vector<Rgb> zoneColours(const Image& image, const std::vector<float>& lampX) {
    std::vector<Rgb> out(lampX.size());
    if (!image.bgra || image.width < 1 || image.height < 1 || lampX.empty()) return out;

    std::vector<int> order(lampX.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return lampX[a] < lampX[b]; });

    const Area area = content(image);
    const int width = area.right - area.left;
    float from = 0;
    for (size_t i = 0; i < order.size(); ++i) {
        const float to = i + 1 < order.size() ? (lampX[order[i]] + lampX[order[i + 1]]) / 2 : 1.0f;
        const int left = area.left + std::min(static_cast<int>(from * width), width - 1);
        const int right = area.left + std::clamp(static_cast<int>(to * width), left - area.left + 1, width);
        out[order[i]] = zoneColour(image, left, area.top, right, area.bottom);
        from = to;
    }
    return out;
}

Rgb pulseColour(Rgb screen, Rgb sound) {
    const int top = std::max({screen.r, screen.g, screen.b});
    if (top < 24) return sound;
    const int bright = std::max({sound.r, sound.g, sound.b});
    const auto scale = [&](int c) { return static_cast<uint8_t>((c * bright + top / 2) / top); };
    return Rgb{scale(screen.r), scale(screen.g), scale(screen.b)};
}

Image rotated(const Image& image, int quarterTurns, std::vector<uint8_t>& storage) {
    const int turns = quarterTurns & 3;
    if (!turns || !image.bgra) return image;
    const bool swapped = turns != 2;
    const int width = swapped ? image.height : image.width, height = swapped ? image.width : image.height;
    storage.resize(static_cast<size_t>(width) * height * 4);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const int fromX = turns == 1 ? y : turns == 2 ? image.width - 1 - x : image.width - 1 - y;
            const int fromY = turns == 1 ? image.height - 1 - x : turns == 2 ? image.height - 1 - y : x;
            const uint8_t* from = image.bgra + fromY * image.stride + fromX * 4;
            std::copy(from, from + 4, &storage[(static_cast<size_t>(y) * width + x) * 4]);
        }
    return Image{width, height, width * 4, storage.data()};
}
