#pragma once
#include "mag/project.hpp"
#include <iosfwd>
#include <string_view>

namespace mag {
struct MAExportResult {
    std::size_t layers = 0;
    bool approximatedShear = false;
    bool ignoredMeshes = false;
};
// One numeric Roblox image ID (or rbxassetid:// URL) per atlas, in atlas order.
std::vector<std::string> parseMAImageIds(std::string_view input, std::size_t count);
// Export one clip as Roblox Monster Animator format v3. The source is never mutated.
MAExportResult writeMA(std::ostream& out, const Clip& clip, const std::vector<std::string>& ids,
                       bool enableBounds = true, bool scaleAtlas = true);
// Export the active clip with a single padded union of visible bounds over the whole project.
// The active clip must contain its live authored frame samples.
MAExportResult writeMA(std::ostream& out, const Project& project,
                       const std::vector<std::string>& ids, bool enableBounds = true,
                       bool scaleAtlas = true);
} // namespace mag
