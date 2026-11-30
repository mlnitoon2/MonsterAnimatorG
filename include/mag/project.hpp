#pragma once
#include "mag/animation.hpp"

namespace mag {
struct Clip {
    std::string name;
    Animation animation;
    float bpm = 120;
    // IK target pose x/y and outgoing easing; opacity selects bend direction (0/1).
    std::map<std::uint32_t, KeyTrack> ik;
    // Expression groups are derived from sprite names "group:variant".
    bool sharedRig = false;
};
struct Project {
    std::vector<Clip> clips;
    std::uint32_t active = 0;
};
// MAG7: header (magic, version, active, clips), count of distinct rigs, compressed
// rig blocks, then named clips with BPM, rig index, compressed animation body,
// shared-rig flag and IK tracks. Each block is length-prefixed and starts with
// its raw u32 size. MAG5/MAG6 accepted; obsolete audio references are discarded.
std::vector<std::uint8_t> encodeProject(const Project& project, bool fast = false);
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
Frame constrainedFrame(const Animation& a, std::size_t frame,
                       const std::map<std::uint32_t, KeyTrack>& ik);
void bakeIK(Animation& a, const std::map<std::uint32_t, KeyTrack>& ik);
void syncSharedRig(Project& p, std::uint32_t source);
// Rig mutations preserve surviving authored tracks; reparenting keeps local transforms.
void deleteSprite(Clip& clip, std::uint32_t sprite);
void deleteBoneSubtree(Clip& clip, std::uint32_t bone);
void reparentBone(Clip& clip, std::uint32_t bone, std::uint32_t parent);
KeyTrack moveKeys(const KeyTrack& track, std::size_t first, std::size_t last, int offset,
                  std::size_t frameCount);
struct Waveform {
    double duration = 0;
    std::vector<float> peaks;
};
Waveform readWaveform(const std::filesystem::path& path);
} // namespace mag
