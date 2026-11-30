#include "mag/animation.hpp"

#include <stdexcept>

int main() {
    mag::Clip clip{30, 60, {{17, {{0, 0, 0, 0, 1, 1, 1}, {30, 12, -4, 0.5f, 2, 1, 0.5f}}}}};
    const auto bytes = mag::encode(clip);
    if (bytes.size() != 84 || bytes[0] != 'M' || bytes[4] != 1 || bytes[8] != 30 ||
        bytes[12] != 60 || bytes[16] != 1 || bytes[20] != 17 || bytes[24] != 2)
        return 1;
    const auto roundtrip = mag::decode(bytes);
    if (roundtrip.tracks.size() != 1 || roundtrip.tracks[0].keys.size() != 2 ||
        roundtrip.tracks[0].keys[1].x != 12 || mag::encode(roundtrip) != bytes)
        return 2;
    for (std::size_t length = 0; length < bytes.size(); ++length) {
        try {
            mag::decode(std::span(bytes).first(length));
            return 3;
        } catch (const std::invalid_argument&) {
        }
    }
    auto invalid = bytes;
    invalid.push_back(0);
    try {
        mag::decode(invalid);
        return 4;
    } catch (const std::invalid_argument&) {
    }
    clip.tracks[0].keys[1].frame = 0;
    try {
        mag::encode(clip);
        return 5;
    } catch (const std::invalid_argument&) {
    }
    return 0;
}
