// Turns a small picture of the screen into one colour per keyboard zone.
#pragma once
#include <cstdint>
#include <vector>

#include "rgb.hpp"

struct Image {
    int width = 0, height = 0, stride = 0;  // stride in bytes
    const uint8_t* bgra = nullptr;
};

// lampX: horizontal centre of each lamp, 0..1, in lamp order.
std::vector<Rgb> zoneColours(const Image& image, const std::vector<float>& lampX);

// At least nine tenths of the picture is black: subtitles on an otherwise blanked video still count.
bool mostlyBlack(const Image& image);
