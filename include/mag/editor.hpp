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
using KeyTrack = std::map<std::size_t, std::optional<Pose>>;

Pose interpolate(const Pose& a, const Pose& b, float t);
std::optional<Pose> poseAt(const Animation& a, Target target, std::size_t frame);
KeyTrack captureTrack(const Animation& a, Target target);
void bakeTrack(Animation& a, Target target, const KeyTrack& keys);
void bindSprite(Animation& a, std::uint32_t sprite, std::uint32_t bone,
                std::size_t referenceFrame, KeyTrack& keys);

} // namespace mag
