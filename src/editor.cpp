#include "mag/editor.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <limits>
#include <vector>

namespace mag {
namespace {

bool same(const std::optional<Pose>& a, const std::optional<Pose>& b) {
    if (!a || !b) {
        return !a && !b;
    }
    auto near = [](float x, float y) { return std::abs(x - y) <= 0.00001f; };
    return near(a->x, b->x) && near(a->y, b->y) && near(a->rotation, b->rotation) &&
           near(a->scaleX, b->scaleX) && near(a->scaleY, b->scaleY) && near(a->opacity, b->opacity);
}

std::optional<Pose> between(const std::optional<Pose>& a, const std::optional<Pose>& b, float t) {
    if (!a || !b) {
        return t < 1 ? a : b;
    }
    return interpolate(*a, *b, t);
}

struct Matrix {
    double a = 1, b = 0, c = 0, d = 1, x = 0, y = 0;
};
Matrix compose(const Matrix& p, const Matrix& q) {
    return {p.a * q.a + p.c * q.b, p.b * q.a + p.d * q.b,       p.a * q.c + p.c * q.d,
            p.b * q.c + p.d * q.d, p.a * q.x + p.c * q.y + p.x, p.b * q.x + p.d * q.y + p.y};
}
Matrix fromPose(const Pose& p) {
    const double c = std::cos(p.rotation), s = std::sin(p.rotation);
    return {c * p.scaleX, s * p.scaleX, -s * p.scaleY, c * p.scaleY, p.x, p.y};
}
Matrix inverse(const Matrix& m) {
    const double det = m.a * m.d - m.b * m.c;
    if (std::abs(det) < 1e-10 || !std::isfinite(det)) {
        throw std::invalid_argument("Cannot bind to a bone with a singular transform.");
    }
    Matrix r{m.d / det, -m.b / det, -m.c / det, m.a / det, 0, 0};
    r.x = -(r.a * m.x + r.c * m.y);
    r.y = -(r.b * m.x + r.d * m.y);
    return r;
}
Pose convert(const Matrix& basis, const Pose& p) {
    const auto m = compose(basis, fromPose(p));
    const double sx = std::hypot(m.a, m.b), syAbs = std::hypot(m.c, m.d);
    double angle = 0, sy = syAbs;
    if (sx > 1e-9) {
        angle = std::atan2(m.b, m.a);
        sy = (m.a * m.d - m.b * m.c) / sx;
        if (std::abs(m.a * m.c + m.b * m.d) > 1e-5 * std::max(1.0, sx * syAbs)) {
            throw std::invalid_argument(
                "This binding would require shear. Use uniform bone scale at the binding frame.");
        }
    } else if (syAbs > 1e-9) {
        angle = std::atan2(-m.c, m.d);
    }
    Pose result{float(m.x), float(m.y), float(angle), float(sx), float(sy), p.opacity};
    for (float v : {result.x, result.y, result.rotation, result.scaleX, result.scaleY}) {
        if (!std::isfinite(v) || std::abs(v) > 1000000) {
            throw std::invalid_argument("Binding transform is out of range.");
        }
    }
    return result;
}
Matrix boneWorld(const Animation& a, std::uint32_t id, std::size_t frame) {
    if (id == noBone) {
        return {};
    }
    std::vector<std::uint32_t> chain;
    for (auto i = id; i != noBone; i = a.bones.at(i).parent) {
        if (chain.size() >= a.bones.size()) {
            throw std::invalid_argument("Invalid bone chain.");
        }
        chain.push_back(i);
    }
    Matrix m;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        m = compose(m, fromPose(a.frames.at(frame).bones.at(*it)));
    }
    return m;
}

} // namespace

namespace {
float bounceOut(float t) {
    constexpr float n = 7.5625f, d = 2.75f;
    if (t < 1 / d) {
        return n * t * t;
    }
    if (t < 2 / d) {
        t -= 1.5f / d;
        return n * t * t + 0.75f;
    }
    if (t < 2.5f / d) {
        t -= 2.25f / d;
        return n * t * t + 0.9375f;
    }
    t -= 2.625f / d;
    return n * t * t + 0.984375f;
}
float easeIn(Ease ease, float t) {
    constexpr float pi = 3.14159265358979323846f;
    switch (ease) {
    case Ease::Sine:
        return 1 - std::cos(t * pi / 2);
    case Ease::Quad:
        return t * t;
    case Ease::Cubic:
        return t * t * t;
    case Ease::Quart:
        return t * t * t * t;
    case Ease::Quint:
        return t * t * t * t * t;
    case Ease::Expo:
        return t == 0 ? 0 : std::pow(2.0f, 10 * t - 10);
    case Ease::Circ:
        return 1 - std::sqrt(std::max(0.0f, 1 - t * t));
    case Ease::Back:
        return 2.70158f * t * t * t - 1.70158f * t * t;
    case Ease::Elastic:
        return t == 0 || t == 1
                   ? t
                   : -std::pow(2.0f, 10 * t - 10) * std::sin((10 * t - 10.75f) * 2 * pi / 3);
    case Ease::Bounce:
        return 1 - bounceOut(1 - t);
    default:
        return t;
    }
}
float cubic(float t, float p1, float p2) {
    const float u = 1 - t;
    return 3 * u * u * t * p1 + 3 * u * t * t * p2 + t * t * t;
}
} // namespace
float easeValue(const Curve& c, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    if (t == 0 || t == 1) {
        return t;
    }
    if (c.ease == Ease::Hold) {
        return 0;
    }
    if (c.ease == Ease::SmoothBezier) {
        return t * t * (3 - 2 * t); // standalone preview; tracks use sampleSegment
    }
    if (c.ease == Ease::Linear) {
        return t;
    }
    if (c.ease == Ease::Bezier) {
        float lo = 0, hi = 1;
        for (int i = 0; i < 24; ++i) {
            float m = (lo + hi) * 0.5f;
            if (cubic(m, c.x1, c.x2) < t) {
                lo = m;
            } else {
                hi = m;
            }
        }
        return cubic((lo + hi) * 0.5f, c.y1, c.y2);
    }
    auto in = [&](float x) { return easeIn(c.ease, x); };
    auto out = [&](float x) { return 1 - in(1 - x); };
    switch (c.direction) {
    case Direction::In:
        return in(t);
    case Direction::Out:
        return out(t);
    case Direction::InOut:
        return t < 0.5f ? in(t * 2) / 2 : 0.5f + out(t * 2 - 1) / 2;
    case Direction::OutIn:
        return t < 0.5f ? out(t * 2) / 2 : 0.5f + in(t * 2 - 1) / 2;
    }
    return t;
}
Pose interpolate(const Pose& a, const Pose& b, float t) {
    return {std::lerp(a.x, b.x, t),
            std::lerp(a.y, b.y, t),
            std::lerp(a.rotation, b.rotation, t),
            std::lerp(a.scaleX, b.scaleX, t),
            std::lerp(a.scaleY, b.scaleY, t),
            std::clamp(std::lerp(a.opacity, b.opacity, t), 0.0f, 1.0f)};
}

Pose sampleSegment(const KeyTrack& keys, KeyTrack::const_iterator left,
                   KeyTrack::const_iterator right, std::size_t frame) {
    if (frame <= left->first) {
        return *left->second;
    }
    if (frame >= right->first) {
        return *right->second;
    }
    const auto curve = keys.curve(left->first);
    const double h = double(right->first - left->first), u = double(frame - left->first) / h;
    if (curve.ease != Ease::SmoothBezier) {
        return interpolate(*left->second, *right->second, easeValue(curve, float(u)));
    }
    // Shape-preserving cubic Bezier (Hermite form). Adjacent smooth segments
    // share the same time derivative, including unevenly spaced keys.
    auto tangent = [](double a, double b, double ha, double hb) {
        if (a == 0 || b == 0 || std::signbit(a) != std::signbit(b)) {
            return 0.0;
        }
        double w1 = 2 * hb + ha, w2 = hb + 2 * ha;
        return (w1 + w2) / (w1 / a + w2 / b);
    };
    auto channel = [&](float Pose::*member) {
        double y0 = (*left->second).*member, y1 = (*right->second).*member, d = (y1 - y0) / h,
               m0 = 0, m1 = 0;
        if (left != keys.begin()) {
            auto prev = std::prev(left);
            if (prev->second && keys.curve(prev->first).ease == Ease::SmoothBezier) {
                double hp = double(left->first - prev->first);
                m0 = tangent((y0 - ((*prev->second).*member)) / hp, d, hp, h);
            }
        }
        auto next = std::next(right);
        if (next != keys.end() && next->second &&
            keys.curve(right->first).ease == Ease::SmoothBezier) {
            double hn = double(next->first - right->first);
            m1 = tangent(d, (((*next->second).*member) - y1) / hn, h, hn);
        }
        double v = 1 - u;
        return float(v * v * v * y0 + 3 * v * v * u * (y0 + h * m0 / 3) +
                     3 * v * u * u * (y1 - h * m1 / 3) + u * u * u * y1);
    };
    return {channel(&Pose::x),        channel(&Pose::y),
            channel(&Pose::rotation), channel(&Pose::scaleX),
            channel(&Pose::scaleY),   std::clamp(channel(&Pose::opacity), 0.0f, 1.0f)};
}
std::optional<Pose> poseAt(const Animation& a, Target target, std::size_t frame) {
    const auto& f = a.frames.at(frame);
    if (target.bone) {
        return f.bones.at(target.index);
    }
    if (target.index >= a.sprites.size()) {
        throw std::out_of_range("Sprite index");
    }
    const auto it = std::find_if(f.sprites.begin(), f.sprites.end(),
                                 [&](const SpritePose& s) { return s.sprite == target.index; });
    if (it == f.sprites.end()) {
        return std::nullopt;
    }
    return it->pose;
}

KeyTrack captureTrack(const Animation& a, Target target) {
    KeyTrack keys;
    if (a.frames.empty()) {
        return keys;
    }
    // Constant runs become one key; retain all changed baked samples on import.
    auto last = poseAt(a, target, 0);
    keys[0] = last;
    for (std::size_t i = 1; i < a.frames.size(); ++i) {
        auto p = poseAt(a, target, i);
        if (!same(p, last)) {
            if (i > 1 && !keys.contains(i - 1)) {
                keys[i - 1] = last;
            }
            keys[i] = p;
        }
        last = p;
    }
    return keys;
}

KeyTrack reduceBakedKeys(const KeyTrack& source) {
    if (source.size() < 8) {
        return source;
    }
    // Only treat consecutive runs of eight or more keys as potentially baked.
    // Never remove sparse authored keys merely because they happen to be redundant.
    std::vector<std::size_t> frames;
    frames.reserve(source.size());
    for (const auto& [frame, pose] : source) {
        frames.push_back(frame);
    }
    std::vector<bool> dense(frames.size(), false), keep(frames.size(), true);
    for (std::size_t begin = 0; begin < frames.size();) {
        std::size_t end = begin + 1;
        while (end < frames.size() && frames[end] == frames[end - 1] + 1) {
            ++end;
        }
        if (end - begin >= 8) {
            for (std::size_t i = begin; i < end; ++i) {
                dense[i] = true;
                if (i > begin && i + 1 < end) {
                    keep[i] = false;
                }
            }
        }
        begin = end;
    }
    for (std::size_t i = 1; i < frames.size(); ++i) {
        auto a = source.find(frames[i - 1]), b = source.find(frames[i]);
        if (a->second.has_value() != b->second.has_value() ||
            source.curve(a->first).ease == Ease::Hold) {
            keep[i - 1] = keep[i] = true;
        }
    }
    // A hidden run can be compressed, but its transition boundaries above are retained.
    if (std::all_of(keep.begin(), keep.end(), [](bool k) { return k; })) {
        return source;
    }
    auto append = [&](KeyTrack& out, std::size_t i) {
        auto frame = frames[i];
        out[frame] = source.at(frame);
        auto c = source.curve(frame);
        if (dense[i] && c.ease != Ease::Hold) {
            c = {Ease::SmoothBezier};
        }
        out.curves[frame] = c;
    };
    KeyTrack candidate;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        if (keep[i]) {
            append(candidate, i);
        }
    }
    const auto start = frames.front(), finish = frames.back();
    if (finish - start > 100000) {
        return source;
    }
    auto sample = [](const KeyTrack& k, KeyTrack::const_iterator a, KeyTrack::const_iterator b,
                     std::size_t frame) {
        if (!a->second || b == k.end() || !b->second) {
            return a->second;
        }
        return std::optional<Pose>(sampleSegment(k, a, b, frame));
    };
    std::vector<std::optional<Pose>> reference(finish - start + 1);
    auto a = source.begin(), b = std::next(a);
    for (std::size_t frame = start; frame <= finish; ++frame) {
        while (b != source.end() && b->first <= frame) {
            a = b;
            ++b;
        }
        reference[frame - start] = sample(source, a, b, frame);
    }
    auto error = [](const std::optional<Pose>& actual, const std::optional<Pose>& expected) {
        if (actual.has_value() != expected.has_value()) {
            return std::numeric_limits<double>::infinity();
        }
        if (!actual) {
            return 0.0;
        }
        const auto& a = *actual;
        const auto& b = *expected;
        // Half a local stage unit, 0.115 degree, 0.2% scale/opacity.
        // Compare raw rotation, not wrapped angles, so complete turns are retained.
        return std::max({std::abs(double(a.x) - b.x) / 0.5, std::abs(double(a.y) - b.y) / 0.5,
                         std::abs(double(a.rotation) - b.rotation) / 0.002,
                         std::abs(double(a.scaleX) - b.scaleX) / 0.002,
                         std::abs(double(a.scaleY) - b.scaleY) / 0.002,
                         std::abs(double(a.opacity) - b.opacity) / 0.002});
    };
    // Fit all channels jointly; retain the worst original sample of each failing segment.
    // Recheck the entire candidate each pass, because Bezier tangents also depend on
    // neighboring keys. The bounded pass count avoids pathological import stalls.
    for (int pass = 0; pass < 24; ++pass) {
        std::vector<std::size_t> add;
        bool failed = false;
        for (auto left = candidate.begin(), right = std::next(left); right != candidate.end();
             ++left, ++right) {
            double worst = 1.0;
            std::size_t at = left->first;
            for (auto f = left->first + 1; f < right->first; ++f) {
                const double deviation =
                    error(sample(candidate, left, right, f), reference[f - start]);
                if (deviation > worst) {
                    worst = deviation;
                    at = f;
                }
            }
            if (at == left->first) {
                continue;
            }
            failed = true;
            auto lo = std::upper_bound(frames.begin(), frames.end(), left->first);
            auto hi = std::lower_bound(frames.begin(), frames.end(), right->first);
            if (lo == hi) {
                continue; // Adjacent original keys: another segment may restore tangents.
            }
            auto k = std::lower_bound(lo, hi, at);
            if (k == hi) {
                --k;
            } else if (k != lo && at - *std::prev(k) < *k - at) {
                --k;
            }
            add.push_back(static_cast<std::size_t>(k - frames.begin()));
        }
        if (!failed) {
            return candidate.size() < source.size() ? candidate : source;
        }
        if (add.empty()) {
            break;
        }
        for (auto i : add) {
            append(candidate, i);
        }
        if (candidate.size() == source.size()) {
            break;
        }
    }
    // Never trade visibly different motion for a smaller key count.
    return source;
}

void bakeTrack(Animation& a, Target target, const KeyTrack& keys) {
    if (keys.empty() || keys.rbegin()->first >= a.frames.size()) {
        throw std::invalid_argument("Keyframe outside the timeline.");
    }
    if (target.bone) {
        if (target.index >= a.bones.size()) {
            throw std::out_of_range("Bone index");
        }
        for (const auto& [frame, p] : keys) {
            if (!p) {
                throw std::invalid_argument("Bone key has no pose.");
            }
        }
    } else if (target.index >= a.sprites.size()) {
        throw std::out_of_range("Sprite index");
    }
    auto next = keys.begin();
    auto prev = next;
    for (std::size_t i = 0; i < a.frames.size(); ++i) {
        while (next != keys.end() && next->first <= i) {
            prev = next;
            ++next;
        }
        auto p = prev->second;
        if (next != keys.end() && next != prev && i >= prev->first) {
            p = (!prev->second || !next->second)
                    ? prev->second
                    : std::optional<Pose>(sampleSegment(keys, prev, next, i));
        }
        auto& f = a.frames[i];
        if (target.bone) {
            f.bones[target.index] = *p;
        } else {
            auto it = std::find_if(f.sprites.begin(), f.sprites.end(),
                                   [&](const SpritePose& s) { return s.sprite == target.index; });
            if (p && it != f.sprites.end()) {
                it->pose = *p;
            } else if (p) {
                // Keep existing layers intact; insert newly visible sprites in definition order
                // where possible.
                auto where =
                    std::find_if(f.sprites.begin(), f.sprites.end(),
                                 [&](const SpritePose& s) { return s.sprite > target.index; });
                f.sprites.insert(where, {target.index, *p});
            } else if (it != f.sprites.end()) {
                f.sprites.erase(it);
            }
        }
    }
}

void trimTrack(const Animation& a, Target target, KeyTrack& keys, std::size_t count) {
    if (!count || count > a.frames.size() || keys.empty()) {
        throw std::invalid_argument("Invalid timeline trim.");
    }
    auto next = keys.lower_bound(count);
    if (next == keys.end()) {
        return;
    }
    if (next == keys.begin()) {
        auto sample = poseAt(a, target, 0);
        keys.clear();
        keys.curves.clear();
        keys[0] = sample;
        return;
    }
    const auto previous = std::prev(next);
    // Before the next visible key a hidden track is held; no corrective samples needed.
    if (previous->second && next->second && previous->first + 1 < count) {
        for (auto frame = previous->first + 1; frame < count; ++frame) {
            keys[frame] = poseAt(a, target, frame);
            keys.curves[frame] = {};
        }
    }
    keys.erase(keys.lower_bound(count), keys.end());
    keys.curves.erase(keys.curves.lower_bound(count), keys.curves.end());
}
void changePivot(Animation& a, std::uint32_t sprite, float x, float y, KeyTrack& keys) {
    auto& s = a.sprites.at(sprite);
    const float dx = x - s.pivotX, dy = y - s.pivotY;
    // Preserve each authored key's visual position when changing the static pivot.
    auto changed = keys;
    for (auto& [frame, p] : changed) {
        if (p) {
            const auto m = fromPose(*p);
            p->x += float(m.a * dx + m.c * dy);
            p->y += float(m.b * dx + m.d * dy);
        }
    }
    bakeTrack(a, {false, sprite}, changed);
    s.pivotX = x;
    s.pivotY = y;
    keys = std::move(changed);
}

void bindSprite(Animation& a, std::uint32_t sprite, std::uint32_t bone, std::size_t referenceFrame,
                KeyTrack& keys) {
    auto& def = a.sprites.at(sprite);
    if (def.bone == bone) {
        return;
    }
    const auto basis = compose(inverse(boneWorld(a, bone, referenceFrame)),
                               boneWorld(a, def.bone, referenceFrame));
    auto converted = keys;
    for (auto& [frame, p] : converted) {
        if (p) {
            p = convert(basis, *p);
        }
    }
    // One reference-frame offset, not per-frame compensation: the sprite now follows the bone's
    // animation.
    bakeTrack(a, {false, sprite}, converted);
    def.bone = bone;
    keys = std::move(converted);
}

KeyTrack rebaseBoneKeys(const Animation& a, std::uint32_t bone, std::uint32_t parent,
                        std::size_t referenceFrame, const KeyTrack& keys) {
    auto basis = compose(inverse(boneWorld(a, parent, referenceFrame)),
                         boneWorld(a, a.bones.at(bone).parent, referenceFrame));
    auto result = keys;
    for (auto& [frame, pose] : result) {
        if (pose) {
            pose = convert(basis, *pose);
        }
    }
    return result;
}
KeyTrack copyKeys(const KeyTrack& track, std::size_t first, std::size_t last) {
    KeyTrack copied;
    if (first > last) {
        throw std::invalid_argument("Invalid clipboard range.");
    }
    for (auto it = track.lower_bound(first); it != track.end() && it->first <= last; ++it) {
        const auto relative = it->first - first;
        copied[relative] = it->second;
        copied.curves[relative] = track.curve(it->first);
    }
    return copied;
}

void pasteKeys(Animation& a, Target target, KeyTrack& track, const KeyTrack& copied,
               std::size_t destination) {
    if (copied.empty() || destination >= a.frames.size() ||
        copied.rbegin()->first >= a.frames.size() - destination) {
        throw std::invalid_argument("Clipboard keys do not fit in the timeline.");
    }
    auto result = track;
    for (const auto& [offset, pose] : copied) {
        if (target.bone && !pose) {
            throw std::invalid_argument("Cannot paste a hidden pose onto a bone.");
        }
        result[destination + offset] = pose;
        result.curves[destination + offset] = copied.curve(offset);
    }
    bakeTrack(a, target, result);
    track = std::move(result);
}

std::uint32_t duplicateSprite(Animation& a, std::vector<KeyTrack>& tracks, std::uint32_t source) {
    if (tracks.size() != a.sprites.size() || source >= tracks.size()) {
        throw std::invalid_argument("Invalid sprite track.");
    }
    if (a.sprites.size() >= 10000 ||
        std::uint64_t(a.frames.size()) * (4 + 24 * a.bones.size() + 28 * (a.sprites.size() + 1)) >
            maxPayload / 2) {
        throw std::invalid_argument("Sprite limit reached.");
    }
    auto def = a.sprites[source];
    const auto base = def.name.size() <= 1000 ? def.name + " copy" : std::string("sprite copy");
    def.name = base;
    for (std::size_t n = 2; std::any_of(a.sprites.begin(), a.sprites.end(),
                                        [&](const auto& s) { return s.name == def.name; });
         ++n) {
        def.name = base + " " + std::to_string(n);
    }
    auto keys = tracks[source];
    const auto id = static_cast<std::uint32_t>(a.sprites.size());
    if (auto it = a.tints.find(a.sprites[source].name); it != a.tints.end()) {
        a.tints[def.name] = it->second;
    }
    a.sprites.push_back(std::move(def));
    tracks.push_back(std::move(keys));
    // Copy exact baked samples and visibility, not a lossy reconstruction.
    for (auto& frame : a.frames) {
        auto it = std::find_if(frame.sprites.begin(), frame.sprites.end(),
                               [&](const SpritePose& p) { return p.sprite == source; });
        if (it != frame.sprites.end()) {
            auto pose = it->pose;
            frame.sprites.push_back({id, pose});
        }
    }
    return id;
}

std::uint32_t moveSpriteToLayer(Animation& a, std::vector<KeyTrack>& tracks, std::uint32_t sprite,
                                std::uint32_t destination) {
    if (tracks.size() != a.sprites.size() || sprite >= tracks.size() ||
        destination >= tracks.size()) {
        throw std::invalid_argument("Invalid sprite layer.");
    }
    if (sprite == destination) {
        return sprite;
    }
    auto move = [&](auto& items) {
        if (sprite < destination) {
            std::rotate(items.begin() + sprite, items.begin() + sprite + 1,
                        items.begin() + destination + 1);
        } else {
            std::rotate(items.begin() + destination, items.begin() + sprite,
                        items.begin() + sprite + 1);
        }
    };
    move(a.sprites);
    move(tracks);
    for (auto& f : a.frames) {
        for (auto& p : f.sprites) {
            if (p.sprite == sprite) {
                p.sprite = destination;
            } else if (sprite < destination && p.sprite > sprite && p.sprite <= destination) {
                --p.sprite;
            } else if (destination < sprite && p.sprite >= destination && p.sprite < sprite) {
                ++p.sprite;
            }
        }
        std::stable_sort(
            f.sprites.begin(), f.sprites.end(),
            [](const SpritePose& p, const SpritePose& q) { return p.sprite < q.sprite; });
    }
    return destination;
}
std::uint32_t moveSpriteLayer(Animation& a, std::vector<KeyTrack>& tracks, std::uint32_t sprite,
                              bool forward) {
    if (tracks.size() != a.sprites.size() || sprite >= tracks.size()) {
        throw std::invalid_argument("Invalid sprite layer.");
    }
    if ((forward && sprite + 1 >= tracks.size()) || (!forward && sprite == 0)) {
        return sprite;
    }
    return moveSpriteToLayer(a, tracks, sprite, forward ? sprite + 1 : sprite - 1);
}

void replaceCrop(Animation& a, std::uint32_t sprite, Crop crop) {
    auto& s = a.sprites.at(sprite);
    const auto& atlas = a.atlases.at(s.atlas);
    if (!crop.width || !crop.height || crop.x >= atlas.width || crop.y >= atlas.height ||
        crop.width > atlas.width - crop.x || crop.height > atlas.height - crop.y) {
        throw std::invalid_argument("Crop must fit inside the selected sprite sheet.");
    }
    s.pivotX += float(s.crop.x) - float(crop.x);
    s.pivotY += float(s.crop.y) - float(crop.y);
    s.crop = crop;
}
KeyTrack limitRotation(const Animation& a, std::uint32_t bone, const KeyTrack& keys, float minimum,
                       float maximum) {
    if (bone >= a.bones.size() || !std::isfinite(minimum) || !std::isfinite(maximum) ||
        minimum > maximum || keys.empty()) {
        throw std::invalid_argument("Invalid bone rotation limits.");
    }
    auto limited = keys;
    for (auto& [frame, p] : limited) {
        if (!p || frame >= a.frames.size()) {
            throw std::invalid_argument("Invalid bone key.");
        }
        p->rotation = std::clamp(p->rotation, minimum, maximum);
    }
    // If a curve overshoots, preserve the sampled motion of all channels by
    // adding frame keys across that particular segment, including its curve metadata.
    auto sample = limited;
    for (auto it = limited.begin(); it != limited.end(); ++it) {
        auto next = std::next(it);
        if (next == limited.end()) {
            break;
        }
        bool overshoot = false;
        for (auto frame = it->first + 1; frame < next->first; ++frame) {
            auto p = sampleSegment(limited, it, next, frame);
            if (p.rotation < minimum || p.rotation > maximum) {
                overshoot = true;
                break;
            }
        }
        if (!overshoot) {
            continue;
        }
        for (auto frame = it->first + 1; frame < next->first; ++frame) {
            auto p = sampleSegment(limited, it, next, frame);
            p.rotation = std::clamp(p.rotation, minimum, maximum);
            sample[frame] = p;
            sample.curves[frame] = {};
        }
    }
    return sample;
}
std::vector<float> springOffsets(std::span<const SpringSample> samples, unsigned fps, bool loop,
                                 const SpringSettings& settings) {
    if (!fps || !std::isfinite(settings.frequency) || settings.frequency < 0.5f ||
        settings.frequency > 12 || !std::isfinite(settings.damping) || settings.damping < 0.05f ||
        settings.damping > 2 || !std::isfinite(settings.maxAngle) || settings.maxAngle < 0 ||
        settings.maxAngle > 1.570797f) {
        throw std::invalid_argument("Invalid spring settings.");
    }
    std::vector<float> offsets(samples.size(), 0);
    if (samples.size() < 2 || settings.maxAngle == 0) {
        return offsets;
    }
    for (const auto& s : samples) {
        for (float v :
             {s.pivotX, s.pivotY, s.tipX, s.tipY, s.parentA, s.parentB, s.parentC, s.parentD}) {
            if (!std::isfinite(v)) {
                throw std::invalid_argument("Invalid spring pose.");
            }
        }
    }
    constexpr double pi = 3.14159265358979323846;
    const double omega = 2 * pi * settings.frequency;
    const unsigned steps = std::max(1u, (240u + fps - 1u) / fps);
    const double dt = 1.0 / fps / steps;
    double x = samples.front().tipX, y = samples.front().tipY, vx = 0, vy = 0;
    auto advance = [&](const SpringSample& from, const SpringSample& to) {
        for (unsigned step = 1; step <= steps; ++step) {
            const double t = double(step) / steps;
            const double tx = std::lerp(double(from.tipX), double(to.tipX), t);
            const double ty = std::lerp(double(from.tipY), double(to.tipY), t);
            // Implicit Euler: stable even at the stiffest settings or low clip FPS.
            const double divisor = 1 + 2 * settings.damping * omega * dt + omega * omega * dt * dt;
            vx = (vx + dt * omega * omega * (tx - x)) / divisor;
            vy = (vy + dt * omega * omega * (ty - y)) / divisor;
            x += dt * vx;
            y += dt * vy;
        }
    };
    auto angle = [&](const SpringSample& s) {
        const double det = double(s.parentA) * s.parentD - double(s.parentB) * s.parentC;
        if (std::abs(det) < 1e-8) {
            return 0.0f;
        }
        auto local = [&](double dx, double dy) {
            return std::array<double, 2>{(s.parentD * dx - s.parentC * dy) / det,
                                         (s.parentA * dy - s.parentB * dx) / det};
        };
        const auto ideal = local(double(s.tipX) - s.pivotX, double(s.tipY) - s.pivotY);
        const auto actual = local(x - s.pivotX, y - s.pivotY);
        const double length2 = ideal[0] * ideal[0] + ideal[1] * ideal[1];
        if (length2 < 1e-8) {
            return 0.0f;
        }
        const double cross = ideal[0] * actual[1] - ideal[1] * actual[0];
        const double dot = ideal[0] * actual[0] + ideal[1] * actual[1];
        // Prevent a fast translation straight along the axis from flipping the artwork.
        const double rotation = std::atan2(cross, std::max(length2 * 0.25, dot));
        return static_cast<float>(
            std::clamp(rotation, -double(settings.maxAngle), double(settings.maxAngle)));
    };
    if (loop) {
        // Warm up on repeated authored cycles, including the last-to-first transition.
        const auto cycles = std::clamp(std::ceil(3.0 * fps / samples.size()), 2.0, 24.0);
        for (unsigned pass = 0; pass < static_cast<unsigned>(cycles); ++pass) {
            for (std::size_t i = 1; i < samples.size(); ++i) {
                advance(samples[i - 1], samples[i]);
            }
            advance(samples.back(), samples.front());
        }
        offsets[0] = angle(samples.front());
    }
    for (std::size_t i = 1; i < samples.size(); ++i) {
        advance(samples[i - 1], samples[i]);
        offsets[i] = angle(samples[i]);
    }
    return offsets;
}
} // namespace mag
