#pragma once

#include "mag/animation.hpp"
#include <map>
#include <optional>

namespace mag {

struct Target {
    bool bone = false;
    std::uint32_t index = 0;
};

// A missing sprite pose is a hidden sprite. Bone poses are always present.
float easeValue(const Curve& curve, float t);
void changePivot(Animation& a, std::uint32_t sprite, float x, float y, KeyTrack& keys);

Pose interpolate(const Pose& a, const Pose& b, float t);
// Sample a segment using neighboring authored keys for continuous auto-Bezier tangents.
Pose sampleSegment(const KeyTrack& keys, KeyTrack::const_iterator left,
                   KeyTrack::const_iterator right, std::size_t frame);
std::optional<Pose> poseAt(const Animation& a, Target target, std::size_t frame);
KeyTrack captureTrack(const Animation& a, Target target);
// Reduce dense baked samples into editable smooth-Bezier keys. Sparse authored keys,
// visibility transitions and explicit holds remain untouched. Error is measured in local pose
// space.
KeyTrack reduceBakedKeys(const KeyTrack& source);
void bakeTrack(Animation& a, Target target, const KeyTrack& keys);
// Preserve all retained samples and authored keys when trimming a partially completed segment.
void trimTrack(const Animation& a, Target target, KeyTrack& keys, std::size_t count);
void bindSprite(Animation& a, std::uint32_t sprite, std::uint32_t bone, std::size_t referenceFrame,
                KeyTrack& keys);

KeyTrack rebaseBoneKeys(const Animation& a, std::uint32_t bone, std::uint32_t parent,
                        std::size_t referenceFrame, const KeyTrack& keys);
// Clipboard keys are relative to the first copied frame.
KeyTrack copyKeys(const KeyTrack& track, std::size_t first, std::size_t last);
void pasteKeys(Animation& a, Target target, KeyTrack& track, const KeyTrack& copied,
               std::size_t destination);
std::uint32_t duplicateSprite(Animation& a, std::vector<KeyTrack>& tracks, std::uint32_t source);
std::uint32_t moveSpriteLayer(Animation& a, std::vector<KeyTrack>& tracks, std::uint32_t sprite,
                              bool forward);
std::uint32_t moveSpriteToLayer(Animation& a, std::vector<KeyTrack>& tracks, std::uint32_t sprite,
                                std::uint32_t destination);

// Preserve the sprite's atlas-space pivot when changing its crop.
void replaceCrop(Animation& a, std::uint32_t sprite, Crop crop);
// Clamp authored rotations and insert corrective samples only when easing overshoots.
KeyTrack limitRotation(const Animation& a, std::uint32_t bone, const KeyTrack& keys, float minimum,
                       float maximum);
// A virtual tip follows the authored bone with inertia. Parent basis converts the
// simulated world-space lag back to an editable local rotation (radians).
struct SpringSample {
    float pivotX, pivotY, tipX, tipY;
    float parentA = 1, parentB = 0, parentC = 0, parentD = 1;
};
struct SpringSettings {
    float frequency = 4, damping = 0.35f, maxAngle = 0.65f;
};
std::vector<float> springOffsets(std::span<const SpringSample> samples, unsigned fps, bool loop,
                                 const SpringSettings& settings);
} // namespace mag
