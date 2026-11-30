#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace mag {

inline constexpr std::uint32_t noBone = 0xffffffffu;
inline constexpr std::uint32_t formatVersion = 4;
inline constexpr std::uint32_t maxPayload = 128u * 1024u * 1024u;

struct Pose {
    float x = 0, y = 0, rotation = 0, scaleX = 1, scaleY = 1, opacity = 1;
};
enum class Ease : std::uint32_t {
    Linear,
    Hold,
    Sine,
    Quad,
    Cubic,
    Quart,
    Quint,
    Expo,
    Circ,
    Back,
    Elastic,
    Bounce,
    Bezier
};
enum class Direction : std::uint32_t { In, Out, InOut, OutIn };
struct Curve {
    Ease ease = Ease::Linear;
    Direction direction = Direction::InOut;
    float x1 = 0.25f, y1 = 0.1f, x2 = 0.25f, y2 = 1.0f;
};
struct KeyTrack : std::map<std::size_t, std::optional<Pose>> {
    using std::map<std::size_t, std::optional<Pose>>::map;
    std::map<std::size_t, Curve> curves; // Outgoing segment at each key.
    Curve curve(std::size_t index) const {
        auto it = curves.find(index);
        return it == curves.end() ? Curve{} : it->second;
    }
};
struct Crop {
    std::uint32_t x = 0, y = 0, width = 0, height = 0;
};
struct Atlas {
    std::string path; // Relative UTF-8 game asset path, never image bytes.
    std::uint32_t width = 0, height = 0;
};
struct Bone {
    std::string name;
    std::uint32_t parent = noBone;
};
struct Sprite {
    std::string name;
    std::uint32_t atlas = 0, bone = noBone;
    Crop crop;
    float pivotX = 0, pivotY = 0;
};
struct SpritePose {
    std::uint32_t sprite = 0;
    Pose pose;
};
struct Frame {
    std::vector<Pose> bones;
    std::vector<SpritePose> sprites; // Back-to-front draw order; omitted sprites are hidden.
};
struct Animation {
    std::uint64_t builddate = 0, creationdate = 0; // UTC Unix seconds.
    bool loop = true;
    std::uint32_t fps = 30, width = 1, height = 1;
    std::vector<Atlas> atlases;
    std::vector<Bone> bones;
    std::vector<Sprite> sprites;
    std::vector<Frame> frames;
    std::vector<KeyTrack> boneKeys, spriteKeys; // Optional editor metadata.
};

// MAG4 container (MAG3 accepted on read): magic, u32 version, u32 raw size, u32 compressed size,
// zlib stream. Payload: u64 builddate, u64 creationdate, u32 loop, fps, width, height,
// atlas/bone/sprite/frame counts (u32), followed by the arrays in that order.
// Strings/blobs: u32 byte length followed by bytes; strings are UTF-8.
// Atlas: relative path, width, height. No image bytes. Bone: name, parent index (noBone for root).
// Sprite: name, atlas index, bone index, crop x/y/width/height, pivot x/y (f32).
// Frame: one Pose per bone, u32 visible sprite count, then sprite index and Pose.
// Pose: x, y, rotation (clockwise radians), scaleX, scaleY, opacity (six f32).
// After frames: u32 metadata byte length, then bone/sprite track counts,
// each track: u32 key count; keys: u32 frame, u32 visible, optional Pose,
// u32 easing, u32 direction, f32 x1/y1/x2/y2. Zero metadata means baked-only.
// All numbers are little-endian; coordinates are pixels, Y points down.
std::vector<std::uint8_t> encode(const Animation& animation, bool fast = false);
Animation decode(std::span<const std::uint8_t> bytes);
bool validAssetPath(const std::string& path);
Animation importBin(const std::filesystem::path& path);
void initialize(Animation& animation);
Crop trimCrop(Crop crop, std::span<const std::uint8_t> bgra, std::uint32_t width,
              std::uint32_t height);
Animation spriteSheet(Atlas atlas, std::uint32_t cellWidth, std::uint32_t cellHeight,
                      std::uint32_t fps, std::uint32_t count, bool loop);
void exportBin(const std::filesystem::path& path, const Animation& animation);

} // namespace mag
