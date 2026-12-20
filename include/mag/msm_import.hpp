#pragma once
#include "mag/project.hpp"
#include <functional>
#include <stdexcept>

namespace mag {
struct MsmImport {
    Project project;
    std::vector<std::string> warnings;
    std::size_t layers = 0, clips = 0;
    std::size_t sampledKeys = 0, editableKeys = 0, dials = 0, sharedDials = 0, ikTracks = 0;
};
enum class MsmAssetKind { Xml, Texture };
struct MsmAssetError : std::runtime_error {
    MsmAssetKind kind;
    std::string reference;
    MsmAssetError(MsmAssetKind kind, std::string reference, const std::string& message);
};
using MsmImageSize =
    std::function<std::pair<std::uint32_t, std::uint32_t>(const std::filesystem::path&)>;
struct MsmOptions {
    std::filesystem::path dataRoot;
    std::map<std::string, std::filesystem::path> xmlOverrides, textureOverrides;
    std::uint32_t fps = 60;
    bool simplifyKeys = true, inferControls = true;
};
// Distinguish a plausible MSM source table from MAGX or arbitrary files.
bool isMsmBin(const std::filesystem::path& path);
// Import a supported little-endian compact MSM BIN with local TexturePacker XML.
// Only reads source files; the image callback probes the decoded texture dimensions.
MsmImport importMsm(const std::filesystem::path& path, const MsmOptions& options,
                    const MsmImageSize& imageSize);
// Export the original game's layer format using a matching original BIN as the
// template. Does not write any files; unsupported structural edits are rejected.
std::vector<std::uint8_t> exportMsm(const std::filesystem::path& original, const Project& project,
                                    const MsmOptions& options, const MsmImageSize& imageSize);
} // namespace mag
