#pragma once
#include "mag/animation.hpp"

namespace mag {
struct Clip {
    std::string name;
    Animation animation;
    float bpm = 120;
    std::string audioPath; // Optional relative WAV reference; never embedded.
};
struct Project {
    std::vector<Clip> clips;
    std::uint32_t active = 0;
};
// MAG5: magic "MAG5", version 5, active index, clip count; then each clip:
// length-prefixed UTF-8 name, f32 BPM, length-prefixed relative audio path,
// length-prefixed compressed MAG4 animation. All little endian.
std::vector<std::uint8_t> encodeProject(const Project& project);
Project decodeProject(std::span<const std::uint8_t> bytes, std::string legacyName = "idle");
Project importProject(const std::filesystem::path& path);
void exportProject(const std::filesystem::path& path, const Project& project);
std::string uniqueClipName(const Project& project, std::string name);
struct IKResult {
    Pose root, middle;
    bool reachable;
};
IKResult solveIK(const Animation& animation, std::size_t frame, std::uint32_t tip, float targetX,
                 float targetY, bool reverse);
struct Waveform {
    double duration = 0;
    std::vector<float> peaks;
};
Waveform readWaveform(const std::filesystem::path& path);
} // namespace mag
