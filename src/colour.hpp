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

// For Both mode: the hue of `screen` at the brightness of `sound`. A black part of the screen has no hue
// to give, so the sound's own colour stays.
Rgb pulseColour(Rgb screen, Rgb sound);

// The picture turned clockwise by `quarterTurns` quarters, using `storage` for the pixels. A rotated screen
// is captured unrotated, so it has to be turned back before left and right mean anything.
Image rotated(const Image& image, int quarterTurns, std::vector<uint8_t>& storage);

// At least nine tenths of the picture is black: subtitles on an otherwise blanked video still count.
bool mostlyBlack(const Image& image);
