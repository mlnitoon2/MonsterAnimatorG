#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace mag {

struct Keyframe {
    std::uint32_t frame = 0;
    float x = 0;
    float y = 0;
    float rotation = 0; // Radians, clockwise in screen coordinates.
    float scaleX = 1;
    float scaleY = 1;
    float opacity = 1;
};

struct Track {
    std::uint32_t partId = 0;
    std::vector<Keyframe> keys;
};

struct Clip {
    std::uint32_t fps = 30;
    std::uint32_t frameCount = 1;
    std::vector<Track> tracks;
};

// Experimental v1: MAG1 magic, u16 version, u16 flags (zero), u32 fps,
// u32 frameCount, u32 trackCount. Each track: u32 partId, u32 keyCount,
// then keys: u32 frame and six IEEE-754 f32 values in Keyframe order.
// All numbers are little-endian. Tracks identify externally defined sprite parts.
std::vector<std::uint8_t> encode(const Clip& clip);
Clip decode(std::span<const std::uint8_t> bytes);

} // namespace mag
