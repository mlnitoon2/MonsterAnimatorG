#include "mag/gif.hpp"
#include <algorithm>
#include <array>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace mag {
namespace {
using RGB = std::array<unsigned, 3>;
struct Bin {
    std::uint64_t count = 0;
    std::array<std::uint64_t, 3> sum{};
    RGB average{};
    const RGB& color() const {
        return average;
    }
};
unsigned rgb(const std::uint8_t* p) {
    return (unsigned(p[2]) << 16) | (unsigned(p[1]) << 8) | p[0];
}
unsigned binIndex(unsigned c) {
    return ((c >> 9) & 0x7c00) | ((c >> 6) & 0x03e0) | ((c >> 3) & 31);
}
RGB unpack(unsigned c) {
    return {c >> 16, (c >> 8) & 255, c & 255};
}
struct Box {
    std::size_t begin, end;
    std::uint64_t count = 0;
    unsigned axis = 0, spread = 0;
};
Box measure(const std::vector<unsigned>& ids, const std::vector<Bin>& bins, std::size_t begin,
            std::size_t end) {
    Box b{begin, end};
    RGB lo{255, 255, 255}, hi{};
    for (auto i = begin; i < end; ++i) {
        const auto& bin = bins[ids[i]];
        auto c = bin.color();
        b.count += bin.count;
        for (unsigned k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], c[k]);
            hi[k] = std::max(hi[k], c[k]);
        }
    }
    for (unsigned k = 0; k < 3; ++k) {
        if (hi[k] - lo[k] > b.spread) {
            b.spread = hi[k] - lo[k];
            b.axis = k;
        }
    }
    return b;
}
struct Palette {
    std::vector<RGB> colors{{0, 0, 0}}; // zero is reserved for transparency
    std::unordered_map<unsigned, unsigned> exact;
    std::vector<std::uint8_t> lookup;
    unsigned index(const std::uint8_t* p) const {
        if (p[3] < 128) {
            return 0;
        }
        auto c = rgb(p);
        return lookup.empty() ? exact.at(c) : lookup[binIndex(c)];
    }
};
Palette makePalette(std::span<const std::uint8_t> p, unsigned width, unsigned left, unsigned top,
                    unsigned w, unsigned h) {
    Palette result;
    std::vector<Bin> bins(32768);
    bool exact = true;
    for (unsigned y = top; y < top + h; ++y) {
        auto row = p.data() + (std::size_t(y) * width + left) * 4;
        for (unsigned x = 0; x < w; ++x, row += 4) {
            if (row[3] < 128) {
                continue;
            }
            auto c = rgb(row);
            auto color = unpack(c);
            if (exact && !result.exact.contains(c)) {
                if (result.colors.size() == 256) {
                    exact = false;
                    result.exact.clear();
                    result.colors.resize(1);
                } else {
                    result.exact.emplace(c, static_cast<unsigned>(result.colors.size()));
                    result.colors.push_back(color);
                }
            }
            auto& b = bins[binIndex(c)];
            ++b.count;
            for (unsigned k = 0; k < 3; ++k) {
                b.sum[k] += color[k];
            }
        }
    }
    if (exact) {
        return result;
    }

    std::vector<unsigned> ids;
    for (unsigned i = 0; i < bins.size(); ++i) {
        if (bins[i].count) {
            auto& bin = bins[i];
            for (unsigned k = 0; k < 3; ++k) {
                bin.average[k] = static_cast<unsigned>(bin.sum[k] / bin.count);
            }
            ids.push_back(i);
        }
    }
    std::vector<Box> boxes{measure(ids, bins, 0, ids.size())};
    while (boxes.size() < 255) {
        auto best = boxes.end();
        std::uint64_t score = 0;
        for (auto it = boxes.begin(); it != boxes.end(); ++it) {
            if (it->end - it->begin < 2) {
                continue;
            }
            auto value = it->count * it->spread * it->spread;
            if (best == boxes.end() || value > score) {
                best = it;
                score = value;
            }
        }
        if (best == boxes.end()) {
            break;
        }
        auto b = *best;
        std::sort(ids.begin() + b.begin, ids.begin() + b.end, [&](unsigned a, unsigned c) {
            auto ca = bins[a].color()[b.axis], cb = bins[c].color()[b.axis];
            return ca == cb ? a < c : ca < cb;
        });
        std::uint64_t count = 0;
        auto mid = b.begin + 1;
        for (auto i = b.begin; i + 1 < b.end; ++i) {
            count += bins[ids[i]].count;
            mid = i + 1;
            if (count >= (b.count + 1) / 2) {
                break;
            }
        }
        *best = measure(ids, bins, b.begin, mid);
        boxes.push_back(measure(ids, bins, mid, b.end));
    }
    for (const auto& b : boxes) {
        std::array<std::uint64_t, 3> sum{};
        for (auto i = b.begin; i < b.end; ++i) {
            for (unsigned k = 0; k < 3; ++k) {
                sum[k] += bins[ids[i]].sum[k];
            }
        }
        result.colors.push_back({unsigned((sum[0] + b.count / 2) / b.count),
                                 unsigned((sum[1] + b.count / 2) / b.count),
                                 unsigned((sum[2] + b.count / 2) / b.count)});
    }
    result.lookup.resize(bins.size());
    for (unsigned id : ids) {
        auto c = bins[id].color();
        unsigned best = 1, distance = std::numeric_limits<unsigned>::max();
        for (unsigned j = 1; j < result.colors.size(); ++j) {
            auto v = result.colors[j];
            int r = int(c[0]) - int(v[0]), g = int(c[1]) - int(v[1]), b = int(c[2]) - int(v[2]);
            unsigned d = 3 * r * r + 4 * g * g + 2 * b * b;
            if (d < distance) {
                best = j;
                distance = d;
                if (!d) {
                    break;
                }
            }
        }
        result.lookup[id] = static_cast<std::uint8_t>(best);
    }
    return result;
}
} // namespace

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
    byte(0xf0); // two-entry global table, index zero is the transparent background
    byte(0);
    byte(0);
    for (unsigned i = 0; i < 6; ++i) {
        byte(0);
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

    // Crop each frame to the nontransparent artwork. Disposal 2 clears the
    // previous rectangle before the next image, while the logical canvas stays full-size.
    unsigned left = width, top = height, right = 0, bottom = 0;
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            if (p[(std::size_t(y) * width + x) * 4 + 3] < 128) {
                continue;
            }
            left = std::min(left, x);
            top = std::min(top, y);
            right = std::max(right, x + 1);
            bottom = std::max(bottom, y + 1);
        }
    }
    if (right == 0) {
        left = top = 0;
        right = bottom = 1;
    }
    unsigned w = right - left, h = bottom - top;
    auto palette = makePalette(p, width, left, top, w, h);
    unsigned tableBits = 1;
    while ((1u << tableBits) < palette.colors.size()) {
        ++tableBits;
    }
    unsigned tableSize = 1u << tableBits;
    unsigned minBits = std::max(2u, tableBits);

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
    word(left);
    word(top);
    word(w);
    word(h);
    byte(0x80 | (tableBits - 1));
    for (unsigned i = 0; i < tableSize; ++i) {
        auto c = i < palette.colors.size() ? palette.colors[i] : RGB{};
        for (auto v : c) {
            byte(v);
        }
    }
    byte(minBits);

    // GIF LZW with all 12-bit codes, using sparse reset via a touched-slot list.
    // The encoder is one insertion ahead of the decoder: grow the width after
    // emitting the code that lets the decoder fill the previous-width dictionary.
    std::vector<unsigned char> block;
    block.reserve(255);
    unsigned bits = 0, acc = 0, codeWidth = minBits + 1;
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
        bits += codeWidth;
        while (bits >= 8) {
            push(acc & 255);
            acc >>= 8;
            bits -= 8;
        }
    };
    const unsigned clear = 1u << minBits, end = clear + 1;
    unsigned next = end + 1;
    // A compact open-addressed dictionary fits in cache rather than allocating
    // a 2 MiB direct table for every frame. At most 4094 codes are live.
    constexpr unsigned hashSize = 8192;
    std::array<unsigned, hashSize> keys{};
    std::array<std::uint16_t, hashSize> dictionary{};
    std::vector<unsigned> touched;
    touched.reserve(4096);
    auto reset = [&] {
        for (auto slot : touched) {
            dictionary[slot] = 0;
        }
        touched.clear();
        next = end + 1;
        codeWidth = minBits + 1;
    };
    code(clear);
    int prefix = -1;
    for (unsigned y = top; y < bottom; ++y) {
        auto row = p.data() + (std::size_t(y) * width + left) * 4;
        for (unsigned x = 0; x < w; ++x, row += 4) {
            unsigned c = palette.index(row);
            if (prefix < 0) {
                prefix = static_cast<int>(c);
                continue;
            }
            const unsigned key = static_cast<unsigned>(prefix) * 256 + c;
            unsigned slot = (key * 2654435761u) >> 19;
            while (dictionary[slot] && keys[slot] != key) {
                slot = (slot + 1) & (hashSize - 1);
            }
            if (dictionary[slot]) {
                prefix = dictionary[slot];
                continue;
            }
            code(static_cast<unsigned>(prefix));
            if (next == (1u << codeWidth) && codeWidth < 12) {
                ++codeWidth;
            }
            if (next < 4096) {
                keys[slot] = key;
                dictionary[slot] = static_cast<std::uint16_t>(next++);
                touched.push_back(slot);
            } else {
                code(clear);
                reset();
            }
            prefix = static_cast<int>(c);
        }
    }
    if (prefix >= 0) {
        code(static_cast<unsigned>(prefix));
        if (next == (1u << codeWidth) && codeWidth < 12) {
            ++codeWidth;
        }
    }
    code(end);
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
