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
    bool rigid = false;
    float split = 0.5f;
    std::vector<MeshVertex> vertices; // Normalized geometry offsets; weight of second bone.
    std::map<std::size_t, std::vector<MeshVertex>> deformationKeys; // Animated normalized offsets.
};
struct MeshPoint {
    float x, y, u, v;
};
struct FollowBinding {
    std::string sprite, bone;
    float referenceX = 0, referenceY = 0;
    bool horizontalOnly = true;
};
// Named virtual smart-bone dial: 0 is neutral, 1 is the authored action.
struct SmartEffect {
    bool bone = false;
    std::string target;
    Pose delta{0, 0, 0, 1, 1, 0};       // local offsets, scale multipliers, opacity offset
    std::uint32_t visibility = 0;       // 0 normal, 1 show, 2 hide, 3 visible interval
    Pose reference;                     // fallback pose for a hidden sprite
    float rangeStart = 0, rangeEnd = 1; // half-open [start, end), inclusive at 1
};
struct SmartControl {
    std::string name;
    std::vector<SmartEffect> effects;
    std::map<std::size_t, float> keys{{0, 0.0f}};
    std::string driverBone;
    std::uint32_t driverAxis = 0; // 0 = X, 1 = Y, 2 = rotation
    float driverNeutral = 0, driverSpan = 100;
};
// Reserved built-in dial; no authored target list is needed because it affects the whole rig.
inline constexpr char globalSquashName[] = "@mag/global-squash";
inline constexpr float globalSquashNeutral = 20.0f / 45.0f;
inline bool isGlobalSquash(const SmartControl& control) {
    return control.name == globalSquashName;
}
inline float smartNeutral(const SmartControl& control) {
    return isGlobalSquash(control) ? globalSquashNeutral : 0.0f;
}
inline float globalSquashValue(float percent) {
    return (percent - 80.0f) / 45.0f;
}
inline float globalSquashPercent(float value) {
    return 80.0f + 45.0f * value;
}
// Persistent, non-destructive spring constraint; angles are radians and length is stage pixels.
struct SpringBinding {
    std::string bone;
    float frequency = 4, damping = 0.35f, maxAngle = 0.65f, length = 40, direction = -1.5707963f;
};
using SpringTracks = std::vector<std::pair<std::uint32_t, std::vector<float>>>;
struct Clip {
    std::string name;
    Animation animation;
    float bpm = 120;
    // IK target pose x/y and outgoing easing; opacity selects bend direction (0/1).
    std::map<std::uint32_t, KeyTrack> ik;
    // Expression groups are derived from sprite names "group:variant".
    bool sharedRig = false;
    std::vector<MeshBinding> meshes;
    std::vector<FollowBinding> follows;
    std::vector<SmartControl> smart;
    std::vector<SpringBinding> springs;
};
inline constexpr char defaultPoseName[] = "@mag/default-pose";
using SpriteBounds = std::array<float, 4>; // x, y, width, height relative to sprite pivot
struct Project {
    std::vector<Clip> clips;
    std::uint32_t active = 0;
    // Editor-only UTF-8 source filenames, keyed by relative runtime atlas path.
    std::map<std::string, std::string> textureSources;
    std::map<std::string, SpriteBounds> spriteBounds;
};
inline SpriteBounds naturalBounds(const Sprite& s) {
    return {-s.pivotX, -s.pivotY, float(s.crop.width), float(s.crop.height)};
}
std::uint32_t defaultPoseSource(const Project& p);
std::uint32_t ensureDefaultPose(Project& p);
// MAGX (10): magic, version, active, clip count, shared compressed rig blocks.
// Each clip stores name, BPM, rig index, compressed sparse animation body and
// compressed IK/mesh metadata, optionally followed by a compressed SRC1 source
// path directory. Only MAGX is supported. No audio or texture bytes.
std::vector<std::uint8_t> encodeProject(const Project& project, bool fast = false);
Project decodeProject(std::span<const std::uint8_t> bytes);
Project importProject(const std::filesystem::path& path);
void exportProject(const std::filesystem::path& path, const Project& project);
std::string uniqueClipName(const Project& project, std::string name);
struct IKResult {
    Pose root, middle;
    bool reachable;
};
IKResult solveIK(const Animation& animation, std::size_t frame, std::uint32_t tip, float targetX,
                 float targetY, bool reverse);
float smartValue(const SmartControl& control, std::size_t frame);
float smartDriverValue(const Animation& a, const Frame& f, const SmartControl& control,
                       std::size_t frame);
void applySmart(const Animation& a, Frame& f, const std::vector<SmartControl>& controls,
                std::size_t frame, int previewControl = -1, float previewValue = 0);
void pruneSmart(Clip& clip);
void bakeSmart(Clip& clip);
Frame constrainedFrame(const Animation& a, std::size_t frame,
                       const std::map<std::uint32_t, KeyTrack>& ik,
                       const std::vector<SmartControl>& smart = {}, int previewControl = -1,
                       float previewValue = 0, const std::vector<FollowBinding>& follows = {});
void applyGlobalSquash(const Animation& a, Frame& f, const std::vector<SmartControl>& controls,
                       std::size_t frame, const std::vector<FollowBinding>& follows = {},
                       int previewControl = -1, float previewValue = 0);
bool validSpring(const Animation& a, const SpringBinding& binding);
SpringTracks evaluateSprings(const Animation& a, const std::map<std::uint32_t, KeyTrack>& ik,
                             const std::vector<SmartControl>& smart,
                             const std::vector<FollowBinding>& follows,
                             const std::vector<SpringBinding>& springs);
void applySprings(Frame& frame, std::size_t index, const SpringTracks& tracks);
void bakeIK(Animation& a, const std::map<std::uint32_t, KeyTrack>& ik);
void trimIKTrack(KeyTrack& keys, std::size_t count);
void syncSharedRig(Project& p, std::uint32_t source);
// Rig mutations preserve surviving authored tracks; reparenting keeps local transforms.
void deleteSprite(Clip& clip, std::uint32_t sprite);
void deleteBoneSubtree(Clip& clip, std::uint32_t bone);
void reparentBone(Clip& clip, std::uint32_t bone, std::uint32_t parent);
void connectRoots(Clip& clip, std::uint32_t root, std::size_t referenceFrame);
std::size_t cleanRootConnectors(Clip& clip, std::uint32_t root, std::size_t referenceFrame);
std::uint32_t prepareFootChain(Clip& clip, std::uint32_t tip, std::size_t referenceFrame = 0);
Pose footTarget(const Animation& a, const Frame& frame, std::uint32_t tip);
KeyTrack moveKeys(const KeyTrack& track, std::size_t first, std::size_t last, int offset,
                  std::size_t frameCount);
MeshBinding bindMesh(const Animation& a, std::size_t frame, std::uint32_t sprite,
                     std::uint32_t first, std::uint32_t second, bool vertical,
                     std::uint32_t divisions);
MeshBinding bindMesh(const Animation& a, const Frame& frame, std::uint32_t sprite,
                     std::uint32_t first, std::uint32_t second, bool vertical,
                     std::uint32_t divisions);
MeshBinding bindRigid(const Animation& a, const Frame& frame, std::uint32_t sprite,
                      std::uint32_t first, std::uint32_t second, bool vertical,
                      float splitOverride = -1);
bool validMesh(const Animation& a, const MeshBinding& mesh);
std::vector<MeshPoint> meshVertices(const Animation& a, const Frame& f, const SpritePose& pose,
                                    const MeshBinding& mesh);
void initializeMeshVertices(MeshBinding& mesh);
MeshBinding sampleMesh(const MeshBinding& mesh, std::size_t frame);
void moveMeshVertex(const Animation& a, const Frame& f, const SpritePose& pose, MeshBinding& mesh,
                    std::size_t vertex, float worldX, float worldY);
void pruneMeshes(Clip& clip);
bool validFollow(const Animation& a, const FollowBinding& follow);
FollowBinding bindFollow(const Animation& a, const Frame& f, std::uint32_t sprite,
                         std::uint32_t bone, bool horizontalOnly);
void applyFollows(const Animation& a, Frame& frame, const std::vector<FollowBinding>& follows);
void bakeFollows(Animation& a, const std::vector<FollowBinding>& follows);
void mirrorClip(Clip& clip);
Clip retargetClip(const Clip& source, const Clip& target);
struct Waveform {
    double duration = 0;
    std::vector<float> peaks;
};
Waveform readWaveform(const std::filesystem::path& path,
                      const std::filesystem::path& pcm16Output = {});
} // namespace mag
