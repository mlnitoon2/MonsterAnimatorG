#include "mag/gif.hpp"
#include <algorithm>
#include <stdexcept>
#include <vector>
namespace mag {
void GifWriter::byte(unsigned v) {
    out.put(static_cast<char>(v & 255));
}
void GifWriter::word(unsigned v) {
    byte(v);
    byte(v >> 8);
}
GifWriter::GifWriter(const std::filesystem::path& path, unsigned w, unsigned h, unsigned rate,
                     bool loop)
    : out(path, std::ios::binary | std::ios::trunc), width(w), height(h), fps(rate) {
    if (!out || !w || !h || w > 65535 || h > 65535 || !rate || rate > 240) {
        throw std::invalid_argument("Invalid GIF output.");
    }
    out.write("GIF89a", 6);
    word(w);
    word(h);
    byte(0xf7);
    byte(0);
    byte(0);
    // Index zero is transparent. RGB332 index 0 maps to black at index 1.
    for (unsigned i = 0; i < 256; ++i) {
        unsigned c = i == 0 ? 0 : i - 1;
        byte(((c >> 5) & 7) * 255 / 7);
        byte(((c >> 2) & 7) * 255 / 7);
        byte((c & 3) * 255 / 3);
    }
    if (loop) {
        byte(0x21);
        byte(0xff);
        byte(11);
        out.write("NETSCAPE2.0", 11);
        byte(3);
        byte(1);
        word(0);
        byte(0);
    }
}
void GifWriter::add(std::span<const std::uint8_t> p) {
    if (p.size() != std::size_t(width) * height * 4) {
        throw std::invalid_argument("Invalid GIF frame.");
    }
    byte(0x21);
    byte(0xf9);
    byte(4);
    byte(9);
    auto delay = std::max<std::uint64_t>(1, ((frame + 1) * 100 + fps / 2) / fps -
                                                (frame * 100 + fps / 2) / fps);
    word(static_cast<unsigned>(delay));
    byte(0);
    byte(0);
    byte(0x2c);
    word(0);
    word(0);
    word(width);
    word(height);
    byte(0);
    byte(8);
    // Reset dictionary before code width could grow past nine bits.
    // Use a bounded nine-bit LZW dictionary; frequent clear codes keep width fixed.
    std::vector<unsigned char> block;
    block.reserve(255);
    unsigned bits = 0, acc = 0;
    auto push = [&](unsigned v) {
        block.push_back(static_cast<unsigned char>(v));
        if (block.size() == 255) {
            byte(255);
            out.write(reinterpret_cast<const char*>(block.data()), 255);
            block.clear();
        }
    };
    auto code = [&](unsigned v) {
        acc |= v << bits;
        bits += 9;
        while (bits >= 8) {
            push(acc & 255);
            acc >>= 8;
            bits -= 8;
        }
    };
    code(256);
    std::vector<unsigned short> dictionary(512 * 256);
    unsigned next = 258;
    int prefix = -1;
    for (std::size_t i = 0; i < p.size(); i += 4) {
        unsigned c = (p[i + 2] & 0xe0) | ((p[i + 1] & 0xe0) >> 3) | (p[i] >> 6);
        c = p[i + 3] < 128 ? 0 : std::min(255u, c + 1);
        if (prefix < 0) {
            prefix = static_cast<int>(c);
            continue;
        }
        auto index = static_cast<unsigned>(prefix) * 256 + c;
        if (dictionary[index]) {
            prefix = dictionary[index];
            continue;
        }
        code(static_cast<unsigned>(prefix));
        if (next < 510) {
            dictionary[index] = static_cast<unsigned short>(next++);
        } else {
            code(256);
            std::fill(dictionary.begin(), dictionary.end(), 0);
            next = 258;
        }
        prefix = static_cast<int>(c);
    }
    if (prefix >= 0) {
        code(static_cast<unsigned>(prefix));
    }
    code(257);
    if (bits) {
        push(acc & 255);
    }
    if (!block.empty()) {
        byte(static_cast<unsigned>(block.size()));
        out.write(reinterpret_cast<const char*>(block.data()),
                  static_cast<std::streamsize>(block.size()));
    }
    byte(0);
    ++frame;
    if (!out) {
        throw std::runtime_error("GIF write failed.");
    }
}
void GifWriter::finish() {
    byte(0x3b);
    out.close();
    if (!out) {
        throw std::runtime_error("GIF write failed.");
    }
}
} // namespace mag
