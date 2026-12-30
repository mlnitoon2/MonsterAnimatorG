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

// Roblox can crop only along the source axes. For a rotated crossing, split
// along the shorter vertical projection and trim the other axis per strip.
static void clippedSamples(const Sample& p, double bottom, auto emit) {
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
    const int count = int(std::clamp(std::ceil(std::abs(along) / 3), 1., 64.));
    for (int i = 0; i < count; ++i) {
        const double a = double(i) / count, span = 1. / count;
        const double edge =
            std::clamp(.5 + (bottom - p.y - along * (a + span / 2 - .5)) / across, 0., 1.);
        const double b = across > 0 ? 0 : edge, length = across > 0 ? edge : 1 - edge;
        if (length < 1e-6) {
            continue;
        }
        Sample part = p;
        part.piece = unsigned(i);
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
void visitSamples(const Clip& clip, bool& approximatedShear, Visit&& visit) {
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
            clippedSamples(pose, cuts[parent], [&](const Sample& piece) {
                visit(e.sprite, part ? a.sprites.size() + 1 + part->slot : j + 1, piece, m, s);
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
                                  const RestMap* rest = nullptr) {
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
        if (!atlas.width || !atlas.height) {
            throw std::invalid_argument("Atlas dimensions are invalid.");
        }
        scales.push_back(scaleAtlas ? std::min(1.0, 1024.0 / std::max(atlas.width, atlas.height))
                                    : 1.0);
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
    visitSamples(clip, result.approximatedShear,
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
    if (tracks.empty()) {
        throw std::runtime_error("No visible artwork in the selected clip.");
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
        const bool variants = std::next(lower) != other;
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
                restPose = it->second.second;
                const auto rank = it->second.first;
                // Exactly one fixed-z variant is visible in the rest pose.
                const auto chosen =
                    tracks.contains({layer.first, rank, layer.piece}) ? rank : lower->first.second;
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
    for (std::size_t i = 0; i < project.clips.size(); ++i) {
        bool shear = false;
        auto include = [&](std::uint32_t, std::size_t, const Sample& pose, const Matrix& m,
                           const Sprite& def) {
            auto it = project.spriteBounds.find(def.name);
            bounds.include(pose, m, def, it == project.spriteBounds.end() ? nullptr : &it->second);
        };
        if (i == project.active) {
            visitSamples(selected, shear, include);
        } else {
            auto clip = authoredClip(project.clips[i]);
            visitSamples(clip, shear, include);
        }
    }
    RestMap rest;
    auto restClip = authoredClip(project.clips.at(defaultPoseSource(project)));
    bool shear = false;
    visitSamples(
        restClip, shear,
        [&](std::uint32_t, std::size_t rank, const Sample& pose, const Matrix&, const Sprite& def) {
            if (pose.frame == 0 && rank <= restClip.animation.sprites.size()) {
                rest.emplace(std::make_pair(def.name, pose.piece), std::make_pair(rank, pose));
            }
        });
    return writeMAImpl(out, selected, ids, enableBounds, scaleAtlas, &bounds, &rest);
}
} // namespace mag
