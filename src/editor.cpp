#include "mag/editor.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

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
                    : between(prev->second, next->second,
                              easeValue(keys.curve(prev->first),
                                        float(i - prev->first) / float(next->first - prev->first)));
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

} // namespace mag
