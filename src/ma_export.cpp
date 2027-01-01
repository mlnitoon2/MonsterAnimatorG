#include "mag/ma_export.hpp"
#include "mag/editor.hpp"
#include "mag/clip_line.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <numbers>
#include <ostream>
#include <stdexcept>

namespace mag {
namespace {
struct Matrix {
    double a = 1, b = 0, c = 0, d = 1, x = 0, y = 0;
};
Matrix local(const Pose& p) {
    const double c = std::cos(p.rotation), s = std::sin(p.rotation);
    return {c * p.scaleX, s * p.scaleX, -s * p.scaleY, c * p.scaleY, p.x, p.y};
}
Matrix compose(const Matrix& p, const Matrix& q) {
    return {p.a * q.a + p.c * q.b, p.b * q.a + p.d * q.b,       p.a * q.c + p.c * q.d,
            p.b * q.c + p.d * q.d, p.a * q.x + p.c * q.y + p.x, p.b * q.x + p.d * q.y + p.y};
}
std::string_view trim(std::string_view s) {
    constexpr auto whitespace = " \t\r\n";
    auto first = s.find_first_not_of(whitespace);
    if (first == s.npos) {
        return {};
    }
    return s.substr(first, s.find_last_not_of(whitespace) - first + 1);
}
std::string lower(std::string s) {
    for (auto& c : s) {
        if (c >= 'A' && c <= 'Z') {
            c = char(c + 'a' - 'A');
        }
    }
    return s;
}
std::string imageId(std::string_view s) {
    s = trim(s);
    constexpr std::string_view prefix = "rbxassetid://";
    if (lower(std::string(s.substr(0, prefix.size()))) == prefix) {
        s = trim(s.substr(prefix.size()));
    }
    if (s.empty() || s.find_first_not_of("0123456789") != s.npos ||
        s.find_first_not_of('0') == s.npos) {
        throw std::invalid_argument("Enter a valid numeric Roblox image asset ID for each atlas.");
    }
    return std::string(prefix) + std::string(s);
}
void quoted(std::ostream& out, std::string_view value) {
    constexpr char hex[] = "0123456789abcdef";
    out << '"';
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') {
            out << '\\' << char(c);
        } else if (c < 32) {
            out << "\\u00" << hex[c >> 4] << hex[c & 15];
        } else {
            out << char(c);
        }
    }
    out << '"';
}
void number(std::ostream& out, double n) {
    if (!std::isfinite(n)) {
        throw std::runtime_error("Non-finite pose in MA export.");
    }
    // Retain subpixel motion; avoid negative zero in JSON.
    out << (std::abs(n) < 0.000005 ? 0.0 : n);
}
void pair(std::ostream& out, double x, double y) {
    out << '[';
    number(out, x);
    out << ',';
    number(out, y);
    out << ']';
}
struct Sample {
    std::size_t frame;
    double x, y, w, h, angle, transparency;
    bool flip;
    Tint color = 0xffffff;
    double left = 0, top = 0, width = 1, height = 1;
    unsigned piece = 0;
    bool pixelAligned = false;
};
struct Track {
    std::vector<Sample> samples;
};
struct Layer {
    std::uint32_t first;
    std::size_t second;
    unsigned piece = 0;
    auto operator<=>(const Layer&) const = default;
};
using RestMap = std::map<std::pair<std::string, unsigned>, std::pair<std::size_t, Sample>>;
using ClipCatalog = std::map<std::string, std::map<std::pair<std::size_t, unsigned>, Sample>>;

double atlasScale(const Atlas& atlas, bool scaleAtlas) {
    if (!atlas.width || !atlas.height) {
        throw std::invalid_argument("Atlas dimensions are invalid.");
    }
    return scaleAtlas ? std::min(1.0, 1024.0 / std::max(atlas.width, atlas.height)) : 1.0;
}
struct PixelRect {
    std::int64_t x, y, w, h;
};
PixelRect scaledCrop(const Sprite& s, double scale) {
    const auto x = std::llround(s.crop.x * scale), y = std::llround(s.crop.y * scale);
    return {x, y, std::llround((double(s.crop.x) + s.crop.width) * scale) - x,
            std::llround((double(s.crop.y) + s.crop.height) * scale) - y};
}
PixelRect sampleCrop(const Sprite& s, const Sample& p, double scale) {
    const auto pixels = scaledCrop(s, scale);
    const auto left = pixels.x + std::llround(p.left * pixels.w);
    const auto right = pixels.x + std::llround((p.left + p.width) * pixels.w);
    const auto top = pixels.y + std::llround(p.top * pixels.h);
    const auto bottom = pixels.y + std::llround((p.top + p.height) * pixels.h);
    return {left, top, right - left, bottom - top};
}
bool validSampleCrop(const Sprite& s, const Sample& p, double scale) {
    const auto pixels = sampleCrop(s, p, scale);
    return pixels.w > 0 && pixels.h > 0;
}
// Roblox ImageRectSize cannot represent a fraction of a texture pixel. Bake a
// crossing into non-overlapping, pixel-aligned strips, trimming conservatively
// so no strip extends below the clipping line. Merge identical neighboring
// strips to keep the layer count small (one rectangle for an axis-aligned cut).
static void clippedSamples(Sample p, double bottom, const Sprite& sprite, double scale, auto emit) {
    if (bottom == noClip) {
        emit(p);
        return;
    }
    const auto pixels = scaledCrop(sprite, scale);
    if (pixels.w <= 0 || pixels.h <= 0) {
        return; // the scaled atlas contains no representable crop for this sprite
    }
    p.pixelAligned = true;
    const double angle = p.angle * std::numbers::pi / 180;
    const double c = std::cos(angle), s = std::sin(angle);
    const double dyX = s * p.w, dyY = c * p.h;
    const double radius = (std::abs(dyX) + std::abs(dyY)) / 2;
    if (p.y + radius <= bottom) {
        emit(p);
        return;
    }
    if (p.y - radius >= bottom) {
        return;
    }
    const bool columns = std::abs(dyX) <= std::abs(dyY);
    const double along = columns ? dyX : dyY, across = columns ? dyY : dyX;
    const auto alongPixels = columns ? pixels.w : pixels.h;
    const auto acrossPixels = columns ? pixels.h : pixels.w;
    // The partition is independent of animated scale or rotation magnitude;
    // switching between rows and columns uses a different set of layer IDs.
    const auto count = std::min<std::int64_t>(64, alongPixels);
    auto boundary = [&](std::int64_t i) { return i * alongPixels / count; };
    auto edgeAt = [&](std::int64_t i) {
        const auto worst = boundary(along > 0 ? i + 1 : i);
        const double t = double(worst) / alongPixels - .5;
        const double edge = std::clamp(.5 + (bottom - p.y - along * t) / across, 0., 1.);
        const double texel = edge * acrossPixels;
        // Tolerate floating point roundoff when the cut is exactly on a pixel edge.
        return std::int64_t(across > 0 ? std::floor(texel + 1e-9) : std::ceil(texel - 1e-9));
    };
    for (std::int64_t i = 0; i < count;) {
        const auto edge = edgeAt(i);
        auto next = i + 1;
        while (next < count && edgeAt(next) == edge) {
            ++next;
        }
        const auto kept = across > 0 ? edge : acrossPixels - edge;
        if (kept > 0) {
            const double a = double(boundary(i)) / alongPixels;
            const double span = double(boundary(next) - boundary(i)) / alongPixels;
            const double b = across > 0 ? 0 : double(edge) / acrossPixels;
            const double length = double(kept) / acrossPixels;
            Sample part = p;
            // Piece 0 is the intact sprite. Never interpolate an intact sprite
            // into the first strip or reuse a row layer as a column layer.
            part.piece = 1 + unsigned(i) * 4 + (columns ? 0 : 1) + (p.flip ? 2 : 0);
            part.width = columns ? span : length;
            part.height = columns ? length : span;
            const double left = columns ? a : b;
            part.left = p.flip ? 1 - left - part.width : left;
            part.top = columns ? b : a;
            const double u = (left + part.width / 2 - .5) * p.w;
            const double v = (part.top + part.height / 2 - .5) * p.h;
            part.x += c * u - s * v;
            part.y += s * u + c * v;
            part.w *= part.width;
            part.h *= part.height;
            emit(part);
        }
        i = next;
    }
}
struct Bounds {
    double left = std::numeric_limits<double>::infinity(), top = left;
    double right = -left, bottom = -left;
    void include(double x, double y) {
        left = std::min(left, x);
        top = std::min(top, y);
        right = std::max(right, x);
        bottom = std::max(bottom, y);
    }
    void include(const Sample& s, const Matrix& m, const Sprite& def,
                 const SpriteBounds* custom = nullptr) {
        if (custom) {
            for (double u : {double((*custom)[0]), double((*custom)[0] + (*custom)[2])}) {
                for (double v : {double((*custom)[1]), double((*custom)[1] + (*custom)[3])}) {
                    include(m.a * u + m.c * v + m.x, m.b * u + m.d * v + m.y);
                }
            }
            return;
        }
        const double a = s.angle * std::numbers::pi / 180;
        const double hw = (std::abs(std::cos(a)) * s.w + std::abs(std::sin(a)) * s.h) / 2;
        const double hh = (std::abs(std::sin(a)) * s.w + std::abs(std::cos(a)) * s.h) / 2;
        include(s.x - hw, s.y - hh);
        include(s.x + hw, s.y + hh);
        if (s.piece != 0) {
            return; // including the original corners would undo the clipped bounds
        }
        // Also enclose the true transformed corners if shear had to be approximated.
        for (double u : {-double(def.pivotX), double(def.crop.width) - def.pivotX}) {
            for (double v : {-double(def.pivotY), double(def.crop.height) - def.pivotY}) {
                include(m.a * u + m.c * v + m.x, m.b * u + m.d * v + m.y);
            }
        }
    }
};
void crop(std::ostream& out, const Sprite& s, const Sample& pose, double scale) {
    out << "\"rectOffset\":";
    if (pose.pixelAligned) {
        const auto pixels = sampleCrop(s, pose, scale);
        pair(out, double(pose.flip ? pixels.x + pixels.w : pixels.x), double(pixels.y));
        out << ",\"rectSize\":";
        pair(out, double(pose.flip ? -pixels.w : pixels.w), double(pixels.h));
        return;
    }
    pair(out, (s.crop.x + (pose.left + (pose.flip ? pose.width : 0)) * s.crop.width) * scale,
         (s.crop.y + pose.top * s.crop.height) * scale);
    out << ",\"rectSize\":";
    pair(out, (pose.flip ? -double(s.crop.width) : double(s.crop.width)) * pose.width * scale,
         s.crop.height * pose.height * scale);
}
void writePose(std::ostream& out, const Sample& p, const Sprite& s, const std::string& id,
               double scale, bool key) {
    out << '{';
    if (key) {
        out << "\"frame\":" << p.frame << ',';
    }
    out << "\"scaleType\":\"Stretch\",\"imageId\":";
    quoted(out, id);
    out << ",\"center\":";
    pair(out, p.x, p.y);
    out << ",\"size\":";
    pair(out, p.w, p.h);
    out << ",\"rotation\":";
    number(out, p.angle);
    out << ",\"transparency\":";
    number(out, p.transparency);
    out << ",\"color\":[" << (p.color >> 16) << ',' << ((p.color >> 8) & 255) << ','
        << (p.color & 255) << ']';
    out << ',';
    crop(out, s, p, scale);
    out << '}';
}
Sample hidden(Sample p, std::size_t frame) {
    p.frame = frame;
    p.transparency = 1;
    return p;
}
void append(Track& t, Sample p) {
    auto& keys = t.samples;
    if (keys.empty()) {
        if (p.frame > 0) {
            keys.push_back(hidden(p, 0));
            if (p.frame > 1) {
                keys.push_back(hidden(p, p.frame - 1));
            }
        }
    } else {
        const auto prev = keys.back();
        p.angle += 360 * std::round((prev.angle - p.angle) / 360);
        if (p.frame > prev.frame + 1) {
            keys.push_back(hidden(prev, prev.frame + 1));
            if (p.frame > prev.frame + 2) {
                keys.push_back(hidden(p, p.frame - 1));
            }
        }
    }
    keys.push_back(p);
}
// Share the exact MA sampling path between the selected clip and project bounds.
template <typename Visit>
void visitSamples(const Clip& clip, bool scaleAtlas, bool& approximatedShear, Visit&& visit) {
    const auto& a = clip.animation;
    if (a.frames.empty()) {
        return;
    }
    const auto name = lower(clip.name);
    const bool loop = name == "idle" || name == "mute";
    const auto total = a.frames.size();
    const auto springs = evaluateSprings(a, clip.ik, clip.smart, clip.follows, clip.springs);
    for (std::size_t i = 0; i <= total; ++i) {
        const auto sample = i == total ? (loop ? 0 : total - 1) : i;
        auto f = constrainedFrame(a, sample, clip.ik, clip.smart, -1, 0, clip.follows);
        applySprings(f, sample, springs);
        applyFollows(a, f, clip.follows);
        std::vector<Matrix> world;
        std::vector<double> alpha;
        world.reserve(a.bones.size());
        alpha.reserve(a.bones.size());
        for (std::size_t j = 0; j < a.bones.size(); ++j) {
            auto p = a.bones[j].parent;
            auto m = local(f.bones.at(j));
            world.push_back(p == noBone ? m : compose(world.at(p), m));
            alpha.push_back(f.bones[j].opacity * (p == noBone ? 1 : alpha.at(p)));
        }
        const ClipLines cuts(a, world);
        auto particles = particlesAt(a, sample);
        for (std::size_t j = 0; j < f.sprites.size() + particles.size(); ++j) {
            const auto* part = j < f.sprites.size() ? nullptr : &particles[j - f.sprites.size()];
            const auto e = part ? SpritePose{part->sprite, part->pose} : f.sprites[j];
            const auto& s = a.sprites.at(e.sprite);
            auto m = local(e.pose);
            double opacity = e.pose.opacity;
            auto parent = part ? part->bone : s.bone;
            if (parent != noBone) {
                m = compose(world.at(parent), m);
                opacity *= alpha.at(parent);
            }
            if (opacity <= 0 || !s.crop.width || !s.crop.height) {
                continue;
            }
            if (s.atlas >= a.atlases.size()) {
                throw std::runtime_error("Sprite references an unknown atlas.");
            }
            const double sx = std::hypot(m.a, m.b), ylen = std::hypot(m.c, m.d);
            const double det = m.a * m.d - m.b * m.c;
            if (!std::isfinite(sx) || !std::isfinite(ylen) || !std::isfinite(det) ||
                !std::isfinite(opacity)) {
                throw std::runtime_error("Non-finite transform in MA export.");
            }
            if (sx < 1e-8 || ylen < 1e-8 || std::abs(det) < 1e-12) {
                continue; // zero area: the renderer cannot display this sprite
            }
            if (std::abs(m.a * m.c + m.b * m.d) > 1e-4 * sx * ylen) {
                approximatedShear = true;
            }
            const bool flip = det < 0;
            const double u = s.crop.width / 2.0 - s.pivotX, v = s.crop.height / 2.0 - s.pivotY;
            const Sample pose{i,
                              m.a * u + m.c * v + m.x,
                              m.b * u + m.d * v + m.y,
                              sx * s.crop.width,
                              std::abs(det) / sx * s.crop.height,
                              std::atan2(flip ? -m.b : m.b, flip ? -m.a : m.a) * 180 /
                                  std::numbers::pi,
                              1 - std::clamp(opacity, 0.0, 1.0),
                              flip,
                              tintAt(a, s.name, sample)};
            clippedSamples(pose, cuts[parent], s, atlasScale(a.atlases[s.atlas], scaleAtlas),
                           [&](const Sample& piece) {
                               visit(e.sprite, part ? a.sprites.size() + 1 + part->slot : j + 1,
                                     piece, m, s);
                           });
        }
    }
}

// Inactive clips loaded from MAGX can contain already-baked smart/IK samples.
// Restore authored tracks first, using the same easing as the editor.
Clip authoredClip(const Clip& source) {
    auto clip = source;
    auto& a = clip.animation;
    auto normalize = [](KeyTrack& keys, bool preserveHold) {
        for (const auto& [frame, pose] : keys) {
            if (!preserveHold || keys.curve(frame).ease != Ease::Hold) {
                keys.curves[frame] = {Ease::SmoothBezier};
            }
        }
    };
    for (std::uint32_t i = 0; i < a.boneKeys.size(); ++i) {
        normalize(a.boneKeys[i], true);
        bakeTrack(a, {true, i}, a.boneKeys[i]);
    }
    for (std::uint32_t i = 0; i < a.spriteKeys.size(); ++i) {
        normalize(a.spriteKeys[i], true);
        bakeTrack(a, {false, i}, a.spriteKeys[i]);
    }
    for (auto& [tip, keys] : clip.ik) {
        normalize(keys, false);
    }
    return clip;
}
} // namespace

std::vector<std::string> parseMAImageIds(std::string_view input, std::size_t count) {
    std::vector<std::string> ids;
    while (true) {
        auto comma = input.find(',');
        ids.push_back(imageId(input.substr(0, comma)));
        if (comma == input.npos) {
            break;
        }
        input.remove_prefix(comma + 1);
    }
    if (ids.size() != count) {
        throw std::invalid_argument(
            "Enter exactly one image asset ID per atlas, separated by commas.");
    }
    return ids;
}
static MAExportResult writeMAImpl(std::ostream& out, const Clip& clip,
                                  const std::vector<std::string>& ids, bool enableBounds,
                                  bool scaleAtlas, const Bounds* projectBounds,
                                  const RestMap* rest = nullptr,
                                  const ClipCatalog* catalog = nullptr) {
    const auto& a = clip.animation;
    if (a.frames.empty() || !a.fps || !a.width || !a.height || a.atlases.empty() ||
        ids.size() != a.atlases.size()) {
        throw std::invalid_argument("MA export needs a nonempty clip and an ID for each atlas.");
    }
    std::vector<std::string> images;
    std::vector<double> scales;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        images.push_back(imageId(ids[i]));
        const auto& atlas = a.atlases[i];
        scales.push_back(atlasScale(atlas, scaleAtlas));
    }
    const auto name = lower(clip.name);
    const bool loop = name == "idle" || name == "mute";
    // MA's totalFrames denotes the inclusive final key index. Include a terminal
    // sample at N so the source's N/FPS duration is preserved.
    const auto total = a.frames.size();
    std::map<Layer, Track> tracks;
    Bounds bounds;
    MAExportResult result;
    result.ignoredMeshes = !clip.meshes.empty();
    std::size_t keyCount = 0;
    visitSamples(clip, scaleAtlas, result.approximatedShear,
                 [&](std::uint32_t sprite, std::size_t rank, const Sample& pose, const Matrix& m,
                     const Sprite& def) {
                     bounds.include(pose, m, def);
                     // MA zIndex is static; independent rank variants preserve dynamic draw order.
                     auto& track = tracks[{sprite, rank, pose.piece}];
                     auto before = track.samples.size();
                     append(track, pose);
                     keyCount += track.samples.size() - before;
                     if (keyCount > 4000000) {
                         throw std::runtime_error(
                             "MA export exceeds four million baked keys. Split the clip.");
                     }
                 });
    if (projectBounds) {
        bounds = *projectBounds;
    }
    // Keep the clipped layer catalog consistent across every clip, including
    // Default pose. Missing strips get transparent keys, not stale artwork.
    std::vector<bool> clipped(a.sprites.size());
    if (catalog) {
        for (std::uint32_t i = 0; i < a.sprites.size(); ++i) {
            const auto& def = a.sprites[i];
            auto it = catalog->find(def.name);
            if (it == catalog->end()) {
                continue;
            }
            clipped[i] = true;
            for (const auto& [key, pose] : it->second) {
                const auto [rank, piece] = key;
                if (rank > a.sprites.size() || !validSampleCrop(def, pose, scales.at(def.atlas))) {
                    continue;
                }
                auto [track, inserted] = tracks.try_emplace({i, rank, piece});
                if (inserted) {
                    track->second.samples = {hidden(pose, 0), hidden(pose, total)};
                    keyCount += 2;
                    if (keyCount > 4000000) {
                        throw std::runtime_error(
                            "MA export exceeds four million baked keys. Split the clip.");
                    }
                }
            }
        }
    }
    if (tracks.empty()) {
        throw std::runtime_error("No visible artwork in the selected clip.");
    }
    std::map<std::pair<std::uint32_t, unsigned>, std::size_t> restRanks;
    for (const auto& [layer, track] : tracks) {
        if (layer.second <= a.sprites.size()) {
            clipped[layer.first] = clipped[layer.first] || track.samples.front().pixelAligned;
            restRanks.try_emplace({layer.first, layer.piece}, layer.second);
        }
    }
    result.layers = tracks.size();
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(5);
    out << "{\"formatVersion\":3,\"pixelsPerFrame\":12,\"totalFrames\":" << total
        << ",\"fps\":" << a.fps << ",\"playbackSpeed\":1,\"audioOffsetFrames\":0,\"stageSize\":["
        << a.width << ',' << a.height << "],\"loop\":" << (loop ? "true" : "false")
        << ",\"cropEnabled\":false,\"bones\":[],\"boundingBox\":{\"enabled\":"
        << (enableBounds ? "true" : "false") << ",\"rotation\":0,\"center\":";
    pair(out, (bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2);
    out << ",\"size\":";
    pair(out, std::max(1.0, bounds.right - bounds.left + 16),
         std::max(1.0, bounds.bottom - bounds.top + 16));
    out << '}';
    if (scales.front() < 1 &&
        std::all_of(scales.begin(), scales.end(), [&](double v) { return v == scales.front(); })) {
        out << ",\"atlasCoordinateScale\":";
        number(out, scales.front());
    }
    out << ",\"sprites\":[";
    bool first = true;
    for (auto& [layer, track] : tracks) {
        auto& keys = track.samples;
        if (keys.back().frame < total) {
            auto last = keys.back();
            keys.push_back(hidden(last, last.frame + 1));
            if (last.frame + 1 < total) {
                keys.push_back(hidden(last, total));
            }
        }
        const auto& s = a.sprites[layer.first];
        const auto& id = images[s.atlas];
        const auto scale = scales[s.atlas];
        if (!first) {
            out << ',';
        }
        first = false;
        out << "{\"name\":";
        auto other = tracks.upper_bound({layer.first, std::numeric_limits<std::size_t>::max(),
                                         std::numeric_limits<unsigned>::max()});
        auto lower = tracks.lower_bound({layer.first, 0});
        const bool variants = std::next(lower) != other || clipped[layer.first];
        const bool particle = layer.second > a.sprites.size();
        const auto suffix =
            layer.piece ? " [cut " + std::to_string(layer.piece) + "]" : std::string{};
        if (particle) {
            quoted(out, s.name + " [particle " + std::to_string(layer.second - a.sprites.size()) +
                            "]" + suffix);
            out << ",\"particle\":true";
        } else {
            quoted(out,
                   (variants ? s.name + " [layer " + std::to_string(layer.second) + "]" : s.name) +
                       suffix);
        }
        out << ",\"imageId\":";
        quoted(out, id);
        out << ",\"zIndex\":" << layer.second
            << ",\"locked\":false,\"hidden\":false,\"bindings\":[],"
               "\"anchor\":{\"x\":0.5,\"y\":0.5},\"scaleType\":\"Stretch\",";
        crop(out, s, keys.front(), scale);
        out << ",\"rest\":";
        auto restPose = keys.front();
        if (rest && !particle) {
            if (auto it = rest->find({s.name, layer.piece}); it != rest->end()) {
                const auto& candidate = it->second.second;
                restPose = candidate.pixelAligned && !validSampleCrop(s, candidate, scale)
                               ? hidden(keys.front(), 0)
                               : candidate;
                const auto rank = it->second.first;
                // Exactly one fixed-z variant is visible in the rest pose.
                const auto chosen = tracks.contains({layer.first, rank, layer.piece})
                                        ? rank
                                        : restRanks.at({layer.first, layer.piece});
                if (layer.second != chosen) {
                    restPose.transparency = 1;
                }
            } else {
                restPose.transparency = 1;
            }
        }
        writePose(out, restPose, s, id, scale, false);
        out << ",\"keyframes\":[";
        for (std::size_t i = 0; i < keys.size(); ++i) {
            if (i) {
                out << ',';
            }
            writePose(out, keys[i], s, id, scale, true);
        }
        out << "]}";
    }
    out << "]}";
    if (!out) {
        throw std::runtime_error("Could not write MA JSON.");
    }
    return result;
}
MAExportResult writeMA(std::ostream& out, const Clip& clip, const std::vector<std::string>& ids,
                       bool enableBounds, bool scaleAtlas) {
    return writeMAImpl(out, clip, ids, enableBounds, scaleAtlas, nullptr);
}
MAExportResult writeMA(std::ostream& out, const Project& project,
                       const std::vector<std::string>& ids, bool enableBounds, bool scaleAtlas) {
    const auto& selected = project.clips.at(project.active);
    Bounds bounds;
    ClipCatalog catalog;
    for (std::size_t i = 0; i < project.clips.size(); ++i) {
        bool shear = false;
        auto include = [&](std::uint32_t, std::size_t rank, const Sample& pose, const Matrix& m,
                           const Sprite& def) {
            auto it = project.spriteBounds.find(def.name);
            bounds.include(pose, m, def, it == project.spriteBounds.end() ? nullptr : &it->second);
            if (pose.pixelAligned && rank <= project.clips[i].animation.sprites.size()) {
                catalog[def.name].try_emplace(std::make_pair(rank, pose.piece), pose);
            }
        };
        if (i == project.active) {
            visitSamples(selected, scaleAtlas, shear, include);
        } else {
            auto clip = authoredClip(project.clips[i]);
            visitSamples(clip, scaleAtlas, shear, include);
        }
    }
    RestMap rest;
    auto restClip = authoredClip(project.clips.at(defaultPoseSource(project)));
    bool shear = false;
    visitSamples(
        restClip, scaleAtlas, shear,
        [&](std::uint32_t, std::size_t rank, const Sample& pose, const Matrix&, const Sprite& def) {
            if (pose.frame == 0 && rank <= restClip.animation.sprites.size()) {
                rest.emplace(std::make_pair(def.name, pose.piece), std::make_pair(rank, pose));
            }
        });
    return writeMAImpl(out, selected, ids, enableBounds, scaleAtlas, &bounds, &rest, &catalog);
}
} // namespace mag
