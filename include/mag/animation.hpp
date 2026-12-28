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
inline constexpr std::uint32_t formatVersion = 10;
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
    Bezier,
    SmoothBezier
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
using Tint = std::uint32_t; // 0xRRGGBB
struct Emitter {
    std::string sprite;
    float rate = 10, life = 1.6f, speed = 65, direction = -90, spread = 26, gravity = -12,
          start = .35f, end = 1.4f, spin = 25, opacity = .65f;
};
struct Particle {
    std::uint32_t sprite, bone;
    std::size_t slot;
    Pose pose;
};
struct Animation {
    std::uint64_t builddate = 0, creationdate = 0; // UTC Unix seconds.
    bool loop = true;
    std::uint32_t fps = 24, width = 1, height = 1;
    std::vector<Atlas> atlases;
    std::vector<Bone> bones;
    std::vector<Sprite> sprites;
    std::vector<Frame> frames;
    std::vector<KeyTrack> boneKeys, spriteKeys; // Optional editor metadata.
    std::map<std::string, Emitter> emitters;
    std::map<std::string, std::map<std::size_t, Tint>> tints;
};

// Internal animation payload shared by the current MAGX project codec.
// Header and rig definitions precede sparse frame events. Each event records
// a frame gap, changed bone channels, optional draw-order change and changed
// sprite channels. Pose deltas are bitwise XOR of IEEE float words, encoded
// as unsigned LEB128; original editor keys follow in a length-prefixed block.
std::vector<std::uint8_t> encodePayload(const Animation& animation);
Animation decodePayload(std::span<const std::uint8_t> bytes);
// Internal compressed payload helpers, not a standalone import format.
std::vector<std::uint8_t> encode(const Animation& animation, bool fast = false);
Animation decode(std::span<const std::uint8_t> bytes);
Tint tintAt(const Animation&, const std::string&, std::size_t);
std::vector<Particle> particlesAt(const Animation&, std::size_t);
bool validEmitter(const Emitter&);
void renameFX(Animation&, bool bone, const std::string&, const std::string&);
void trimFX(Animation&);
bool validAssetPath(const std::string& path);
void initialize(Animation& animation);
Crop trimCrop(Crop crop, std::span<const std::uint8_t> bgra, std::uint32_t width,
              std::uint32_t height);
Animation spriteSheet(Atlas atlas, std::uint32_t cellWidth, std::uint32_t cellHeight,
                      std::uint32_t fps, std::uint32_t count, bool loop);

} // namespace mag
