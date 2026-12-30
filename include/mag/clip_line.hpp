#pragma once
#include "mag/animation.hpp"
#include <algorithm>
#include <limits>
#include <string_view>

namespace mag {
// An ordinary keyed bone stores the guide, so older MAGX readers retain it.
inline constexpr std::string_view clipPrefix = "[Clip below] ";
inline constexpr double noClip = std::numeric_limits<double>::infinity();

struct ClipLines {
    std::vector<double> bottom;
    double operator[](std::uint32_t bone) const {
        return bottom.empty() || bone == noBone ? noClip : bottom.at(bone);
    }
    ClipLines(const Animation& a, const auto& world) {
        for (std::size_t i = 0; i < a.bones.size(); ++i) {
            std::string_view name = a.bones[i].name;
            if (!name.starts_with(clipPrefix)) {
                continue;
            }
            name.remove_prefix(clipPrefix.size());
            auto target = std::find_if(a.bones.begin(), a.bones.end(),
                                       [&](const Bone& b) { return b.name == name; });
            if (target == a.bones.end()) {
                continue;
            }
            if (bottom.empty()) {
                bottom.resize(a.bones.size(), noClip);
            }
            bottom[target - a.bones.begin()] = world.at(i).y;
        }
        for (std::size_t i = 0; i < bottom.size(); ++i) {
            bottom[i] = std::min(bottom[i], (*this)[a.bones[i].parent]);
        }
    }
};
} // namespace mag
