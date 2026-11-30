#include "mag/animation.hpp"

#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace mag {
namespace {

static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);

constexpr std::uint32_t maxTracks = 10000;
constexpr std::uint32_t maxKeys = 1000000;

void require(bool condition) {
    if (!condition)
        throw std::invalid_argument("Invalid MAG animation");
}

void validate(const Clip& clip) {
    require(clip.fps > 0 && clip.frameCount > 0 && clip.tracks.size() <= maxTracks);
    std::unordered_set<std::uint32_t> parts;
    std::size_t total = 0;
    for (const auto& track : clip.tracks) {
        require(parts.insert(track.partId).second);
        require(track.keys.size() <= maxKeys - total);
        total += track.keys.size();
        std::uint32_t previous = 0;
        bool first = true;
        for (const auto& key : track.keys) {
            require(key.frame < clip.frameCount && (first || key.frame > previous));
            require(std::isfinite(key.x) && std::isfinite(key.y) &&
                    std::isfinite(key.rotation) && std::isfinite(key.scaleX) &&
                    std::isfinite(key.scaleY) && std::isfinite(key.opacity) &&
                    key.opacity >= 0 && key.opacity <= 1);
            previous = key.frame;
            first = false;
        }
    }
}

void put(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}

struct Reader {
    std::span<const std::uint8_t> bytes;
    std::size_t pos = 0;

    std::size_t remaining() const { return bytes.size() - pos; }

    std::uint32_t read() {
        require(remaining() >= 4);
        std::uint32_t value = 0;
        for (unsigned shift = 0; shift < 32; shift += 8)
            value |= static_cast<std::uint32_t>(bytes[pos++]) << shift;
        return value;
    }

    float number() { return std::bit_cast<float>(read()); }
};

} // namespace

std::vector<std::uint8_t> encode(const Clip& clip) {
    validate(clip);
    std::vector<std::uint8_t> out{'M', 'A', 'G', '1'};
    put(out, 1);
    put(out, clip.fps);
    put(out, clip.frameCount);
    put(out, static_cast<std::uint32_t>(clip.tracks.size()));
    for (const auto& track : clip.tracks) {
        put(out, track.partId);
        put(out, static_cast<std::uint32_t>(track.keys.size()));
        for (const auto& key : track.keys) {
            put(out, key.frame);
            for (float value : {key.x, key.y, key.rotation, key.scaleX, key.scaleY, key.opacity})
                put(out, std::bit_cast<std::uint32_t>(value));
        }
    }
    return out;
}

Clip decode(std::span<const std::uint8_t> bytes) {
    Reader reader{bytes};
    require(reader.read() == 0x3147414d && reader.read() == 1);
    Clip clip;
    clip.fps = reader.read();
    clip.frameCount = reader.read();
    const auto count = reader.read();
    require(count <= maxTracks && count <= reader.remaining() / 8);
    clip.tracks.reserve(count);
    std::uint32_t total = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        Track track;
        track.partId = reader.read();
        const auto keys = reader.read();
        require(keys <= maxKeys - total && keys <= reader.remaining() / 28);
        total += keys;
        track.keys.reserve(keys);
        for (std::uint32_t j = 0; j < keys; ++j)
            track.keys.push_back({reader.read(), reader.number(), reader.number(),
                                  reader.number(), reader.number(), reader.number(),
                                  reader.number()});
        clip.tracks.push_back(std::move(track));
    }
    require(reader.remaining() == 0);
    validate(clip);
    return clip;
}

} // namespace mag
