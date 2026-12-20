#pragma once

#include "mag/project.hpp"
#include <functional>

namespace mag {
// Straight-alpha, tightly packed BGRA (the same layout as the native sheet reader).
struct MohoImage {
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> pixels;
};
struct MohoImport {
    Project project;
    MohoImage atlas;
    std::vector<std::string> warnings;
    std::size_t images = 0, smartActions = 0;
};
using MohoImageLoader = std::function<MohoImage(const std::filesystem::path&)>;

// Read modern zipped .moho or JSON .mohoproj; never extract archive paths or execute scripts.
// Resolve PNGs locally, pack an atlas, flatten the scene and generate editable MAGX data.
MohoImport importMoho(const std::filesystem::path& path, std::string atlasPath,
                      const MohoImageLoader& loadImage);
// Write the packed atlas as a transparent PNG. Caller chooses a new, non-existing path.
void writeMohoAtlas(const std::filesystem::path& destination, const MohoImage& image);
} // namespace mag
