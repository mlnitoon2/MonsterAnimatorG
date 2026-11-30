#pragma once
#include "mag/animation.hpp"
#include <array>

namespace mag {
struct MeshVertex {
    float offsetX = 0, offsetY = 0, weight = 0;
};
struct MeshBinding {
    std::string sprite, firstBone, secondBone, parent;
    // Affine transforms from sprite parent bind space into each influencing bone.
    std::array<float, 6> first{}, second{};
    std::uint32_t divisions = 8;
    bool vertical = true;
    std::vector<MeshVertex> vertices; // Normalized geometry offsets; weight of second bone.
};
struct MeshPoint {
    float x, y, u, v;
};
struct Clip {
    std::string name;
    Animation animation;
    float bpm = 120;
    // IK target pose x/y and outgoing easing; opacity selects bend direction (0/1).
    std::map<std::uint32_t, KeyTrack> ik;
    // Expression groups are derived from sprite names "group:variant".
    bool sharedRig = false;
    std::vector<MeshBinding> meshes;
};
struct Project {
    std::vector<Clip> clips;
    std::uint32_t active = 0;
};
// MAG9: header (magic, version, active, clips), count of distinct rigs, compressed
// rig blocks, then named clips with BPM, rig index, compressed animation body,
// shared-rig flag and IK tracks. Each block is length-prefixed and starts with
// its raw u32 size. Each clip then has mesh bindings with per-vertex offsets and weights. MAG5-MAG8
// accepted.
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
void trimIKTrack(KeyTrack& keys, std::size_t count);
void syncSharedRig(Project& p, std::uint32_t source);
// Rig mutations preserve surviving authored tracks; reparenting keeps local transforms.
void deleteSprite(Clip& clip, std::uint32_t sprite);
void deleteBoneSubtree(Clip& clip, std::uint32_t bone);
void reparentBone(Clip& clip, std::uint32_t bone, std::uint32_t parent);
KeyTrack moveKeys(const KeyTrack& track, std::size_t first, std::size_t last, int offset,
                  std::size_t frameCount);
MeshBinding bindMesh(const Animation& a, std::size_t frame, std::uint32_t sprite,
                     std::uint32_t first, std::uint32_t second, bool vertical,
                     std::uint32_t divisions);
MeshBinding bindMesh(const Animation& a, const Frame& frame, std::uint32_t sprite,
                     std::uint32_t first, std::uint32_t second, bool vertical,
                     std::uint32_t divisions);
bool validMesh(const Animation& a, const MeshBinding& mesh);
std::vector<MeshPoint> meshVertices(const Animation& a, const Frame& f, const SpritePose& pose,
                                    const MeshBinding& mesh);
void initializeMeshVertices(MeshBinding& mesh);
void moveMeshVertex(const Animation& a, const Frame& f, const SpritePose& pose, MeshBinding& mesh,
                    std::size_t vertex, float worldX, float worldY);
void pruneMeshes(Clip& clip);
void mirrorClip(Clip& clip);
Clip retargetClip(const Clip& source, const Clip& target);
struct Waveform {
    double duration = 0;
    std::vector<float> peaks;
};
Waveform readWaveform(const std::filesystem::path& path);
} // namespace mag
