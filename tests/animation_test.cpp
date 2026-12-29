#include "mag/animation.hpp"
#include "mag/editor.hpp"
#include "mag/project.hpp"
#include "mag/gif.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <stdexcept>

int testMAExport();
int testMohoImport(const std::filesystem::path& fixture);
int testMsmImport(const std::filesystem::path& fixture);

static void testDefaultSprite() {
    for (bool linked : {false, true}) {
        mag::Project p;
        mag::Clip idle;
        idle.name = "idle";
        idle.sharedRig = linked;
        auto& a = idle.animation;
        a.frames.resize(3);
        a.atlases.push_back({"sheet.png", 32, 32});
        a.sprites.push_back({"body", 0, mag::noBone, {0, 0, 8, 8}});
        a.spriteKeys.push_back({{0, mag::Pose{}}, {2, mag::Pose{12, 7}}});
        mag::bakeTrack(a, {false, 0}, a.spriteKeys.front());
        p.clips.push_back(idle);
        auto id = mag::ensureDefaultPose(p);
        auto& rest = p.clips[id].animation;
        rest.sprites.push_back({"eye", 0, mag::noBone, {8, 0, 8, 8}});
        rest.spriteKeys.push_back({{0, mag::Pose{4, 5}}});
        mag::bakeTrack(rest, {false, 1}, rest.spriteKeys.back());
        idle.name = "independent";
        idle.sharedRig = false;
        idle.animation.atlases.front().path = "other.png";
        p.clips.push_back(idle);
        mag::syncSharedRig(p, id);
        mag::syncSharedRig(p, id);
        auto saved = mag::decodeProject(mag::encodeProject(p));
        const auto& anim = saved.clips.front().animation;
        if (anim.sprites.size() != 2 || anim.frames.size() != 3 ||
            anim.spriteKeys.at(0).at(2)->x != 12 || anim.spriteKeys.at(1).size() != 1 ||
            mag::poseAt(anim, {false, 1}, 2).value().y != 5 ||
            saved.clips.at(id).animation.frames.size() != 1 ||
            saved.clips.back().animation.sprites.size() != 1) {
            throw std::runtime_error("Default pose sprite synchronization failed");
        }
    }
}

int main(int argc, char** argv) {
    testDefaultSprite();
    {
        mag::Animation a;
        mag::Frame base;
        mag::SmartControl dial;
        dial.name = "Blink [Random]";
        dial.keys = {{0, 0}, {4, 1}, {8, 0}, {12, 1}};
        for (unsigned i = 0; i < 9; ++i) {
            mag::Sprite sprite;
            sprite.name = std::to_string(i);
            a.sprites.push_back(sprite);
            base.sprites.push_back({i, {}});
            mag::SmartEffect effect;
            effect.target = sprite.name;
            effect.visibility = 2;
            dial.effects.push_back(effect);
        }
        auto pick = [&](int frame) {
            auto f = base;
            mag::applySmart(a, f, {dial}, frame);
            int result = -1;
            for (const auto& item : f.sprites) {
                if (item.pose.opacity < 1) {
                    if (result >= 0) {
                        throw std::runtime_error("Multiple random targets");
                    }
                    result = static_cast<int>(item.sprite);
                }
            }
            return result;
        };
        if (pick(0) != -1 || pick(4) < 0 || pick(2) != pick(4) || pick(6) != pick(4) ||
            pick(8) != -1 || pick(12) != pick(20) || pick(12) == pick(4)) {
            return 332;
        }
    }
    if (testMsmImport(argc > 1 ? std::filesystem::path(argv[1])
                               : std::filesystem::path("interop.bin"))) {
        return 1;
    }
    {
        std::vector<mag::SpringSample> samples(96, {0, 0, 0, -40});
        const auto still = mag::springOffsets(samples, 24, false, {});
        for (float angle : still) {
            if (std::abs(angle) > 1e-6f) {
                return 235;
            }
        }
        for (std::size_t i = 4; i < samples.size(); ++i) {
            samples[i].pivotX = samples[i].tipX = 80;
        }
        const auto shaken = mag::springOffsets(samples, 24, false, {});
        if (shaken[0] != 0 || std::abs(shaken[4]) < 0.1f || std::abs(shaken.back()) > 0.001f) {
            return 236;
        }
        for (float angle : shaken) {
            if (!std::isfinite(angle) || std::abs(angle) > 0.65001f) {
                return 237;
            }
        }
        const auto looping = mag::springOffsets(samples, 24, true, {});
        if (looping != mag::springOffsets(samples, 24, true, {})) {
            return 238;
        }
    }
    {
        mag::Clip clip{"springs", {}};
        auto& a = clip.animation;
        a.bones = {{"root", mag::noBone}, {"spring", 0}};
        a.frames.resize(12);
        for (std::size_t f = 0; f < a.frames.size(); ++f) {
            a.frames[f].bones = {{f < 4 ? 0.0f : 80.0f, 0}, {0, 0}};
        }
        a.loop = false;
        clip.springs.push_back({"spring", 4, 0.35f, 0.65f, 40, -1.5707963f});
        mag::Project project{{clip}, 0};
        auto loaded = mag::decodeProject(mag::encodeProject(project));
        auto& roundtrip = loaded.clips.front();
        if (roundtrip.springs.size() != 1 || roundtrip.springs[0].bone != "spring") {
            return 239;
        }
        const auto tracks =
            mag::evaluateSprings(roundtrip.animation, {}, {}, {}, roundtrip.springs);
        auto pose = roundtrip.animation.frames[4];
        mag::applySprings(pose, 4, tracks);
        if (std::abs(pose.bones[1].rotation) < 0.1f ||
            roundtrip.animation.frames[4].bones[1].rotation != 0) {
            return 240;
        }
    }
    if (auto result = testMAExport()) {
        return 210 + result;
    }
    if (testMohoImport(argc > 1 ? std::filesystem::path(argv[1])
                                : std::filesystem::path("interop.bin"))) {
        return 241;
    }
    auto a = mag::spriteSheet({"gfx/monsters/1_sheet.png", 2, 1}, 1, 1, 24, 0, false);
    a.builddate = 1700000001;
    a.creationdate = 1700000000;
    a.bones.push_back({"child", 0});
    for (auto& frame : a.frames) {
        frame.bones.push_back({2, 3, 0.1f, 1, 1, 0.5f});
    }
    a.sprites[1].bone = 1;
    a.frames[1].sprites[0].pose = {4, 5, 0.2f, -2, 1, 0.75f};
    for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
        a.boneKeys.push_back(mag::captureTrack(a, {true, i}));
    }
    for (std::uint32_t i = 0; i < a.sprites.size(); ++i) {
        a.spriteKeys.push_back(mag::captureTrack(a, {false, i}));
    }
    a.boneKeys[0].curves[0] = {mag::Ease::Bezier, mag::Direction::OutIn, 0.2f, -0.5f, 0.8f, 1.5f};
    // Global squash/stretch is an independent, serialized dial and leaves
    // authored transforms and following ground artwork untouched.
    {
        mag::Clip clip{"squash", a};
        auto& anim = clip.animation;
        anim.frames.assign(3, a.frames.front());
        anim.boneKeys.clear();
        anim.spriteKeys.clear();
        for (auto& f : anim.frames) {
            f.bones[0] = {100, 100, 0, 1, 1, 1};
            f.sprites = {{0, {20, 30, 0, 1, 1, 1}}};
        }
        anim.sprites[0].bone = mag::noBone;
        for (std::uint32_t i = 0; i < anim.bones.size(); ++i) {
            anim.boneKeys.push_back(mag::captureTrack(anim, {true, i}));
        }
        for (std::uint32_t i = 0; i < anim.sprites.size(); ++i) {
            anim.spriteKeys.push_back(mag::captureTrack(anim, {false, i}));
        }
        mag::SmartControl global;
        global.name = mag::globalSquashName;
        global.keys = {{0, mag::globalSquashValue(80)}, {2, mag::globalSquashValue(125)}};
        clip.smart = {global};
        clip.follows = {{anim.sprites[0].name, anim.bones[0].name, 100, 100, true}};
        auto roundtrip = mag::decodeProject(mag::encodeProject(mag::Project{{clip}, 0}));
        auto& restored = roundtrip.clips.front();
        auto full = mag::constrainedFrame(restored.animation, 2, {}, restored.smart, -1, 0,
                                          restored.follows);
        auto neutral = mag::constrainedFrame(restored.animation, 0, {}, restored.smart, 0,
                                             mag::globalSquashNeutral, restored.follows);
        if (restored.smart.size() != 1 || !mag::isGlobalSquash(restored.smart[0]) ||
            std::abs(full.bones[0].scaleY - 1.25f) > 1e-5f ||
            std::abs(full.bones[0].scaleX - 0.8f) > 1e-5f || full.sprites[0].pose.scaleY != 1 ||
            neutral.bones[0].scaleY != 1 || restored.animation.frames[2].bones[0].scaleY != 1 ||
            std::abs(mag::globalSquashPercent(mag::smartValue(restored.smart[0], 1)) - 102.5f) >
                1e-5f) {
            return 205;
        }
    }
    // Unbound artwork, independent shadow roots and a shadow on the body
    // retain their original position/size under the global squash dial.
    {
        mag::Animation rig;
        rig.width = rig.height = 100;
        rig.bones = {{"Body", mag::noBone}, {"Shadow", mag::noBone}, {"Ground shadow", 0}};
        rig.sprites = {{"Free art", 0, mag::noBone},
                       {"Body", 0, 0},
                       {"SHADOW", 0, 1},
                       {"drop shadow", 0, 0},
                       {"Ground shadow", 0, 2}};
        mag::Frame f;
        f.bones = {{20, 20}, {10, 70}, {10, 50}};
        for (unsigned i = 0; i < rig.sprites.size(); ++i) {
            f.sprites.push_back({i, {10, 15}});
        }
        mag::SmartControl dial;
        dial.name = mag::globalSquashName;
        dial.keys = {{0, mag::globalSquashValue(125)}};
        mag::applyGlobalSquash(rig, f, {dial}, 0);
        auto near = [](float a, float b) { return std::abs(a - b) < 1e-4f; };
        if (!near(f.bones[0].scaleY, 1.25f) || !near(f.bones[1].y, 70) ||
            !near(f.bones[1].scaleY, 1) || !near(f.sprites[0].pose.y, 15) ||
            !near(f.sprites[0].pose.scaleY, 1) ||
            !near(f.bones[0].scaleY * f.sprites[3].pose.y, 15) ||
            !near(f.bones[0].scaleY * f.sprites[3].pose.scaleY, 1) ||
            !near(f.bones[0].scaleY * f.bones[2].y, 50) ||
            !near(f.bones[0].scaleY * f.bones[2].scaleY, 1)) {
            return 206;
        }
    }
    // Global squash/stretch must preserve active world-space IK pins in both axes.
    {
        mag::Animation rig;
        rig.bones = {{"master", mag::noBone}, {"hip", 0},   {"knee", 1}, {"foot", 2},
                     {"shoulder", 0},         {"elbow", 4}, {"hand", 5}};
        rig.frames.assign(3,
                          {{mag::Pose{40, 40, 0.2f}, mag::Pose{-5, 0}, mag::Pose{0, 10},
                            mag::Pose{0, 10}, mag::Pose{5, 0}, mag::Pose{10, 0}, mag::Pose{10, 0}},
                           {}});
        auto foot = mag::footTarget(rig, rig.frames[0], 3);
        auto hand = mag::footTarget(rig, rig.frames[0], 6);
        std::map<std::uint32_t, mag::KeyTrack> ik{{3, {{0, foot}, {2, std::nullopt}}},
                                                  {6, {{0, hand}}}};
        mag::SmartControl dial;
        dial.name = mag::globalSquashName;
        dial.keys = {{0, mag::globalSquashValue(80)},
                     {1, mag::globalSquashValue(125)},
                     {2, mag::globalSquashValue(80)}};
        for (float percent : {80.0f, 90.0f, 100.0f, 110.0f, 125.0f}) {
            auto f = mag::constrainedFrame(rig, 0, ik, {dial}, 0, mag::globalSquashValue(percent));
            auto left = mag::footTarget(rig, f, 3), right = mag::footTarget(rig, f, 6);
            if (std::hypot(left.x - foot.x, left.y - foot.y) > 0.02f ||
                std::hypot(right.x - hand.x, right.y - hand.y) > 0.02f ||
                std::abs(f.bones[0].scaleY - percent / 100.0f) > 1e-5f) {
                return 243;
            }
        }
        for (std::size_t frame = 0; frame < 2; ++frame) {
            auto keyed = mag::constrainedFrame(rig, frame, ik, {dial});
            auto l = mag::footTarget(rig, keyed, 3), r = mag::footTarget(rig, keyed, 6);
            if (std::hypot(l.x - foot.x, l.y - foot.y) > 0.02f ||
                std::hypot(r.x - hand.x, r.y - hand.y) > 0.02f) {
                return 246;
            }
        }
        auto released = mag::constrainedFrame(rig, 2, ik, {dial});
        auto unpinned = mag::constrainedFrame(rig, 2, {}, {dial});
        auto l = mag::footTarget(rig, released, 3), u = mag::footTarget(rig, unpinned, 3);
        if (std::hypot(l.x - u.x, l.y - u.y) > 0.001f || rig.frames[0].bones[0].scaleY != 1) {
            return 244;
        }
        // An IK chain rooted directly at the top-level squashed bone also stays pinned.
        mag::Animation direct;
        direct.bones = {{"upper", mag::noBone}, {"lower", 0}, {"tip", 1}};
        direct.frames = {{{mag::Pose{40, 40}, mag::Pose{0, 10}, mag::Pose{0, 10}}, {}}};
        const auto pin = mag::footTarget(direct, direct.frames[0], 2);
        auto solved = mag::constrainedFrame(direct, 0, {{2, {{0, pin}}}}, {dial});
        const auto end = mag::footTarget(direct, solved, 2);
        if (std::hypot(end.x - pin.x, end.y - pin.y) > 0.02f ||
            std::abs(solved.bones[0].scaleY - 0.8f) > 1e-5f) {
            return 245;
        }
        mag::Animation longRig;
        longRig.bones = {{"master", mag::noBone},
                         {"chain [IK chain]", 0},
                         {"joint1", 1},
                         {"joint2", 2},
                         {"tip", 3}};
        longRig.frames = {
            {{mag::Pose{40, 40}, mag::Pose{}, mag::Pose{0, 10}, mag::Pose{0, 10}, mag::Pose{0, 10}},
             {}}};
        const auto longPin = mag::footTarget(longRig, longRig.frames[0], 4);
        const auto longSolved = mag::constrainedFrame(longRig, 0, {{4, {{0, longPin}}}}, {dial});
        const auto longEnd = mag::footTarget(longRig, longSolved, 4);
        if (std::hypot(longEnd.x - longPin.x, longEnd.y - longPin.y) > 0.02f) {
            return 247;
        }
        if (argc > 1) {
            mag::Clip clip{"squash_ik", rig};
            clip.ik = ik;
            clip.smart = {dial};
            for (std::uint32_t i = 0; i < rig.bones.size(); ++i) {
                clip.animation.boneKeys.push_back(mag::captureTrack(rig, {true, i}));
            }
            const auto path = std::string(argv[1]) + ".squash_ik.bin";
            mag::exportProject(path, mag::Project{{clip}, 0});
            const auto baked = mag::importProject(path);
            const auto& anim = baked.clips.front().animation;
            for (std::size_t frame = 0; frame < 2; ++frame) {
                const auto l = mag::footTarget(anim, anim.frames[frame], 3);
                const auto r = mag::footTarget(anim, anim.frames[frame], 6);
                if (std::hypot(l.x - foot.x, l.y - foot.y) > 0.02f ||
                    std::hypot(r.x - hand.x, r.y - hand.y) > 0.02f) {
                    return 248;
                }
            }
        }
    }
    // Smart-bone actions are additive to authored poses, reusable across targets,
    // and are baked exactly once into the runtime frames.
    {
        mag::Clip clip{"smart", a};
        auto& anim = clip.animation;
        anim.frames.assign(3, a.frames[0]);
        for (auto& f : anim.frames) {
            f.bones[1] = {12, 34, 0, 1, 1, 1};
            f.sprites = {{0, mag::Pose{20, 10, 0, 2, 3, 1}}};
        }
        anim.boneKeys.clear();
        anim.spriteKeys.clear();
        for (std::uint32_t i = 0; i < anim.bones.size(); ++i) {
            anim.boneKeys.push_back(mag::captureTrack(anim, {true, i}));
        }
        for (std::uint32_t i = 0; i < anim.sprites.size(); ++i) {
            anim.spriteKeys.push_back(mag::captureTrack(anim, {false, i}));
        }
        mag::SmartControl control;
        control.name = "Blink and squash";
        control.keys = {{0, 0}, {2, 1}};
        mag::SmartEffect squash;
        squash.bone = true;
        squash.target = anim.bones[1].name;
        squash.delta = {0, 0, 0, 1.25f, 0.8f, 0};
        mag::SmartEffect blink;
        blink.target = anim.sprites[0].name;
        blink.delta = {0, 0, 0, 1, 0.05f, 0};
        mag::SmartEffect eyelid;
        eyelid.target = anim.sprites[1].name;
        eyelid.visibility = 1;
        eyelid.reference = {7, 8, 0, 1, 1, 1};
        control.effects = {squash, blink, eyelid};
        clip.smart.push_back(control);
        auto middle = mag::constrainedFrame(anim, 1, {}, clip.smart);
        auto neutral = mag::constrainedFrame(anim, 0, {}, clip.smart);
        auto full = mag::constrainedFrame(anim, 2, {}, clip.smart);
        if (neutral.sprites.size() != 1 || full.sprites.size() != 2 || middle.sprites.size() != 2 ||
            std::abs(middle.sprites[1].pose.opacity - 0.5f) > 1e-5f ||
            std::abs(full.sprites[0].pose.scaleY - 0.15f) > 1e-5f ||
            std::abs(full.bones[1].scaleX - 1.25f) > 1e-5f ||
            std::abs(full.bones[1].scaleY - 0.8f) > 1e-5f ||
            anim.frames[2].sprites[0].pose.scaleY != 3) {
            return 190;
        }
        auto preview = mag::constrainedFrame(anim, 0, {}, clip.smart, 0, 1);
        if (preview.sprites.size() != 2 || preview.sprites[1].pose.opacity != 1 ||
            clip.smart[0].keys.at(0) != 0) {
            return 191;
        }
        mag::bakeSmart(clip);
        auto once = clip.animation.frames[2].sprites[0].pose.scaleY;
        mag::bakeSmart(clip);
        if (std::abs(once - 0.15f) > 1e-5f ||
            clip.animation.frames[2].sprites[0].pose.scaleY != once) {
            return 192;
        }
        auto project = mag::decodeProject(mag::encodeProject(mag::Project{{clip}, 0}));
        auto& decoded = project.clips.front();
        if (decoded.smart.size() != 1 || decoded.smart.front().effects.size() != 3 ||
            decoded.smart.front().keys.at(2) != 1 ||
            decoded.animation.spriteKeys[0].at(0)->scaleY != 3 ||
            std::abs(decoded.animation.frames[2].sprites[0].pose.scaleY - once) > 1e-5f) {
            return 193;
        }
        mag::bakeSmart(decoded);
        if (decoded.animation.frames[2].sprites[0].pose.scaleY != once) {
            return 194;
        }
        mag::deleteSprite(decoded, 1);
        if (decoded.smart.size() != 1 || decoded.smart.front().effects.size() != 2) {
            return 195;
        }
        // Discrete sprite sequence: only the chosen variant exists at each dial value,
        // including a sprite hidden in the base animation and the exact 100% endpoint.
        mag::SmartControl sequence;
        sequence.name = "Sequence";
        sequence.keys = {{0, 0}, {1, 0.5f}, {2, 1}};
        mag::SmartEffect first, second;
        first.target = anim.sprites[0].name;
        first.visibility = 3;
        first.rangeEnd = 0.5f;
        first.reference = anim.frames[0].sprites[0].pose;
        second.target = anim.sprites[1].name;
        second.visibility = 3;
        second.rangeStart = 0.5f;
        second.reference = {7, 8, 0, 1, 1, 1};
        sequence.effects = {first, second};
        mag::Clip seq{"sequence", a};
        seq.animation = anim;
        seq.smart = {sequence};
        // Return to the original authored tracks, since anim was already baked above.
        mag::bakeSmart(seq);
        for (std::size_t f = 0; f < 3; ++f) {
            const auto& sprites = seq.animation.frames[f].sprites;
            if (sprites.size() != 1 || sprites[0].sprite != (f == 0 ? 0u : 1u)) {
                return 196;
            }
        }
        // Also restore a sequence member that exists with opacity zero.
        auto zeroAlpha = anim.frames[0];
        auto hidden = second.reference;
        hidden.opacity = 0;
        zeroAlpha.sprites.push_back({1, hidden});
        mag::applySmart(anim, zeroAlpha, {sequence}, 1);
        if (zeroAlpha.sprites.size() != 1 || zeroAlpha.sprites[0].sprite != 1 ||
            zeroAlpha.sprites[0].pose.opacity != 1) {
            return 198;
        }
        auto sequenceRoundtrip = mag::decodeProject(mag::encodeProject({{seq}, 0}));
        const auto& restored = sequenceRoundtrip.clips.front().smart.front().effects;
        if (restored.size() != 2 || restored[0].rangeEnd != 0.5f ||
            restored[1].rangeStart != 0.5f || restored[1].visibility != 3) {
            return 197;
        }
    }
    // A physical bone can drive several independent sprite transforms in both directions.
    {
        mag::Clip clip{"driver", a};
        auto& anim = clip.animation;
        mag::SmartControl control;
        control.name = "Controller";
        control.driverBone = anim.bones[0].name;
        control.driverSpan = 100;
        control.driverNeutral = anim.frames[0].bones[0].x;
        mag::SmartEffect effect;
        effect.target = anim.sprites[0].name;
        effect.delta.rotation = 0.5f;
        control.effects.push_back(effect);
        clip.smart.push_back(control);
        auto f = anim.frames[0];
        const auto original = f.sprites[0].pose.rotation;
        f.bones[0].x = control.driverNeutral + 100;
        mag::applySmart(anim, f, clip.smart, 0);
        if (std::abs(f.sprites[0].pose.rotation - original - 0.5f) > 0.0001f) {
            return 240;
        }
        f = anim.frames[0];
        f.bones[0].x = control.driverNeutral - 100;
        mag::applySmart(anim, f, clip.smart, 0);
        if (std::abs(f.sprites[0].pose.rotation - original + 0.5f) > 0.0001f) {
            return 241;
        }
        auto restored = mag::decodeProject(mag::encodeProject({{clip}, 0}));
        if (restored.clips[0].smart[0].driverBone != control.driverBone ||
            restored.clips[0].smart[0].driverSpan != 100) {
            return 242;
        }
    }
    // Smooth tracks share tangents through unevenly spaced intermediate keys.
    mag::KeyTrack smooth{{0, mag::Pose{}},
                         {20, mag::Pose{20, 10, 0.5f, 1, 1, 1}},
                         {50, mag::Pose{50, 25, 1.0f, 1, 1, 0.5f}}};
    smooth.curves[0] = smooth.curves[20] = {mag::Ease::SmoothBezier};
    auto mid = smooth.find(20), first = smooth.begin(), last = smooth.find(50);
    auto left = mag::sampleSegment(smooth, first, mid, 19),
         right = mag::sampleSegment(smooth, mid, last, 21);
    if (std::abs((20 - left.x) - (right.x - 20)) > 0.15f || left.x >= 20 || right.x <= 20) {
        return 151;
    }
    mag::KeyTrack single{{0, mag::Pose{}}, {20, mag::Pose{20, 0}}};
    single.curves[0] = {mag::Ease::SmoothBezier};
    auto quarter = mag::sampleSegment(single, single.begin(), std::next(single.begin()), 5);
    if (std::abs(quarter.x - 3.125f) > 0.001f) {
        return 186;
    }
    // Reconstruct a baked smooth segment, not one editable key per frame.
    mag::KeyTrack baked;
    for (std::size_t f = 0; f <= 20; ++f) {
        baked[f] = mag::sampleSegment(single, single.begin(), std::next(single.begin()), f);
    }
    auto reduced = mag::reduceBakedKeys(baked);
    if (reduced.size() != 2 || reduced.curve(0).ease != mag::Ease::SmoothBezier) {
        return 187;
    }
    for (std::size_t f = 0; f <= 20; ++f) {
        auto p = mag::sampleSegment(reduced, reduced.begin(), std::next(reduced.begin()), f);
        if (std::abs(p.x - baked.at(f)->x) > 0.5f) {
            return 188;
        }
    }
    // Visibility boundaries and sparse authored keys must survive repair.
    mag::KeyTrack visibility;
    for (std::size_t f = 0; f <= 30; ++f) {
        visibility[f] = f >= 10 && f < 20 ? std::nullopt : std::optional<mag::Pose>(mag::Pose{});
    }
    auto cleanedVisibility = mag::reduceBakedKeys(visibility);
    if (cleanedVisibility.size() >= visibility.size() || !cleanedVisibility.contains(9) ||
        !cleanedVisibility.contains(10) || !cleanedVisibility.contains(19) ||
        !cleanedVisibility.contains(20) || cleanedVisibility.at(10).has_value() ||
        !cleanedVisibility.at(20).has_value()) {
        return 189;
    }
    if (mag::reduceBakedKeys(smooth).size() != smooth.size()) {
        return 190;
    }
    auto spline = a;
    spline.frames.resize(51, a.frames[0]);
    spline.boneKeys[0] = smooth;
    mag::bakeTrack(spline, {true, 0}, smooth);
    auto decodedSpline = mag::decode(mag::encode(spline));
    if (decodedSpline.boneKeys[0].curve(20).ease != mag::Ease::SmoothBezier ||
        decodedSpline.frames[20].bones[0].x != 20 ||
        decodedSpline.frames[21].bones[0].x != right.x) {
        return 152;
    }
    auto rigid = mag::bindRigid(a, a.frames[1], 1, 0, 1, true, 0.4f);
    auto entry = a.frames[1].sprites[0];
    auto rest = mag::meshVertices(a, a.frames[1], entry, rigid);
    auto bentFrame = a.frames[1];
    bentFrame.bones[1].rotation += 1.0f;
    auto rigidBent = mag::meshVertices(a, bentFrame, entry, rigid);
    if (rest.size() != 8 || rigidBent.size() != 8 || rest[0].x != rigidBent[0].x ||
        rest[0].y != rigidBent[0].y || std::abs(rest[2].v - 0.4f) > 0.0001f ||
        std::hypot(rigidBent[7].x - rest[7].x, rigidBent[7].y - rest[7].y) < 0.01f) {
        return 155;
    }
    mag::Project rigidProject{{{"rigid", a}}, 0};
    rigidProject.clips[0].meshes = {rigid};
    auto rigidDecoded = mag::decodeProject(mag::encodeProject(rigidProject));
    if (!rigidDecoded.clips[0].meshes[0].rigid || rigidDecoded.clips[0].meshes[0].split != 0.4f) {
        return 156;
    }
    const auto data = mag::encode(a);
    const auto b = mag::decode(data);
    if (b.builddate != a.builddate || b.creationdate != a.creationdate || b.loop ||
        b.frames.size() != 2 || b.bones[1].parent != 0 || b.sprites[1].crop.x != 1 ||
        b.frames[1].sprites[0].pose.x != 4 || b.frames[1].sprites[0].pose.scaleX != -2 ||
        b.atlases[0].path != "gfx/monsters/1_sheet.png" || mag::encode(b) != data) {
        return 1;
    }
    for (std::size_t i = 0; i < data.size(); ++i) {
        try {
            mag::decode(std::span(data).first(i));
            return 2;
        } catch (const std::invalid_argument&) {
        }
    }
    auto bad = data;
    bad.back() ^= 1;
    try {
        mag::decode(bad);
        return 3;
    } catch (const std::invalid_argument&) {
    }
    auto invalid = a;
    invalid.sprites[0].crop.width = 3;
    try {
        mag::encode(invalid);
        return 4;
    } catch (const std::invalid_argument&) {
    }
    invalid = a;
    invalid.bones[0].parent = 1;
    try {
        mag::encode(invalid);
        return 5;
    } catch (const std::invalid_argument&) {
    }
    invalid = a;
    invalid.atlases[0].path = "../secret.png";
    try {
        mag::encode(invalid);
        return 7;
    } catch (const std::invalid_argument&) {
    }
    std::vector<std::uint8_t> pixels(4 * 4 * 4);
    pixels[(1 * 4 + 2) * 4 + 3] = 255;
    const auto crop = mag::trimCrop({0, 0, 4, 4}, pixels, 4, 4);
    if (crop.x != 2 || crop.y != 1 || crop.width != 1 || crop.height != 1) {
        return 8;
    }
    mag::Animation rig;
    rig.atlases.push_back({"gfx/test.png", 10, 10});
    rig.bones.push_back({"root", mag::noBone});
    rig.sprites.push_back({"head", 0, mag::noBone, {0, 0, 10, 10}, 5, 5});
    rig.frames.resize(11);
    for (auto& f : rig.frames) {
        f.bones.push_back({});
        f.sprites.push_back({0, {10, 0}});
    }
    auto boneKeys = mag::captureTrack(rig, {true, 0});
    auto spriteKeys = mag::captureTrack(rig, {false, 0});
    if (boneKeys.size() != 1 || spriteKeys.size() != 1) {
        return 9;
    }
    boneKeys[10] = mag::Pose{20, 0, 3.14159265f, 1, 1, 0.5f};
    mag::bakeTrack(rig, {true, 0}, boneKeys);
    if (std::abs(rig.frames[5].bones[0].x - 10) > 0.001f ||
        std::abs(rig.frames[5].bones[0].rotation - 1.5707963f) > 0.001f) {
        return 10;
    }
    mag::bindSprite(rig, 0, 0, 0, spriteKeys);
    if (rig.sprites[0].bone != 0 || rig.frames[10].sprites[0].pose.x != 10) {
        return 11;
    }
    spriteKeys[10] = std::nullopt;
    mag::bakeTrack(rig, {false, 0}, spriteKeys);
    if (rig.frames[9].sprites.empty() || !rig.frames[10].sprites.empty()) {
        return 12;
    }
    spriteKeys.erase(10);
    mag::bakeTrack(rig, {false, 0}, spriteKeys);
    if (rig.frames[10].sprites.empty()) {
        return 13;
    }
    mag::bindSprite(rig, 0, mag::noBone, 10, spriteKeys);
    if (rig.sprites[0].bone != mag::noBone ||
        std::abs(rig.frames[10].sprites[0].pose.x - 10) > 0.001f) {
        return 14;
    }
    if (mag::decode(mag::encode(rig)).frames.size() != 11) {
        return 15;
    }
    if (b.boneKeys.size() != 2 || b.spriteKeys.size() != 2 ||
        b.boneKeys[0].size() != a.boneKeys[0].size() ||
        b.boneKeys[0].curve(0).ease != mag::Ease::Bezier ||
        b.boneKeys[0].curve(0).direction != mag::Direction::OutIn ||
        b.boneKeys[0].curve(0).y1 != -0.5f) {
        return 16;
    }
    for (unsigned i = 0; i <= 12; ++i) {
        for (unsigned d = 0; d < 4; ++d) {
            mag::Curve c{static_cast<mag::Ease>(i), static_cast<mag::Direction>(d)};
            if (mag::easeValue(c, 0) != 0 || mag::easeValue(c, 1) != 1) {
                return 17;
            }
            for (int j = 1; j < 100; ++j) {
                if (!std::isfinite(mag::easeValue(c, j / 100.0f))) {
                    return 18;
                }
            }
        }
    }
    mag::Curve quad{mag::Ease::Quad, mag::Direction::In};
    if (std::abs(mag::easeValue(quad, 0.5f) - 0.25f) > 0.0001f) {
        return 19;
    }
    quad.direction = mag::Direction::Out;
    if (std::abs(mag::easeValue(quad, 0.5f) - 0.75f) > 0.0001f) {
        return 20;
    }
    boneKeys.curves[0] = {mag::Ease::Quint, mag::Direction::In};
    mag::bakeTrack(rig, {true, 0}, boneKeys);
    if (std::abs(rig.frames[5].bones[0].x - 0.625f) > 0.001f) {
        return 21;
    }
    rig.boneKeys = {boneKeys};
    rig.spriteKeys = {spriteKeys};
    auto saved = mag::decode(mag::encode(rig));
    if (saved.boneKeys[0].size() != 2 || saved.boneKeys[0].curve(0).ease != mag::Ease::Quint ||
        saved.boneKeys[0].at(10)->x != 20 ||
        saved.frames[5].bones[0].x != rig.frames[5].bones[0].x) {
        return 22;
    }
    auto pivotRig = rig;
    auto pk = spriteKeys;
    auto original = pk.begin()->second.value();
    mag::changePivot(pivotRig, 0, 8, 5, pk);
    if (pivotRig.sprites[0].pivotX != 8 ||
        std::abs(pk.begin()->second->x -
                 (original.x + std::cos(original.rotation) * original.scaleX * 3)) > 0.001f) {
        return 23;
    }
    // Copy a sparse range with curve metadata and hidden sprite keys.
    mag::Animation editing = rig;
    editing.boneKeys.clear();
    editing.spriteKeys.clear();
    editing.frames.resize(21, editing.frames.back());
    auto originalKeys = boneKeys;
    auto copied = mag::copyKeys(originalKeys, 0, 10);
    if (copied.size() != 2 || copied.curve(0).ease != mag::Ease::Quint) {
        return 24;
    }
    mag::pasteKeys(editing, {true, 0}, originalKeys, copied, 10);
    if (originalKeys.size() != 3 || originalKeys.at(20)->x != 20 ||
        originalKeys.curve(10).ease != mag::Ease::Quint) {
        return 25;
    }
    try {
        mag::pasteKeys(editing, {true, 0}, originalKeys, copied, 11);
        return 26;
    } catch (const std::invalid_argument&) {
    }
    auto hidden = spriteKeys;
    hidden[20] = std::nullopt;
    mag::bakeTrack(editing, {false, 0}, hidden);
    std::vector<mag::KeyTrack> tracks{hidden};
    const auto id = mag::duplicateSprite(editing, tracks, 0);
    if (id != 1 || tracks.size() != 2 || editing.frames[0].sprites.size() != 2 ||
        !editing.frames[20].sprites.empty() || tracks[1].at(20).has_value()) {
        return 27;
    }
    auto repeat = editing;
    auto repeatTracks = tracks;
    auto copyId = mag::duplicateSprite(repeat, repeatTracks, 0);
    if (copyId != 2 || repeat.sprites[2].name == repeat.sprites[1].name ||
        repeatTracks[2].size() != hidden.size() || repeatTracks[2].at(20)) {
        return 103;
    }
    auto originalTop = repeat.sprites[2].name;
    if (mag::moveSpriteToLayer(repeat, repeatTracks, 2, 0) != 0 ||
        repeat.sprites[0].name != originalTop || repeat.frames[0].sprites.front().sprite != 0 ||
        repeatTracks[0].at(20)) {
        return 117;
    }
    if (mag::moveSpriteToLayer(repeat, repeatTracks, 0, 2) != 2 ||
        repeat.sprites[2].name != originalTop || repeat.frames[0].sprites.back().sprite != 2 ||
        repeatTracks[2].at(20)) {
        return 118;
    }
    editing.sprites[1].name = "copy";
    if (mag::moveSpriteLayer(editing, tracks, 1, false) != 0 || editing.sprites[0].name != "copy" ||
        editing.frames[0].sprites[0].sprite != 0) {
        return 28;
    }
    if (mag::moveSpriteLayer(editing, tracks, 0, true) != 1 || editing.sprites[1].name != "copy" ||
        editing.frames[0].sprites.back().sprite != 1) {
        return 29;
    }
    editing.boneKeys = {originalKeys};
    editing.spriteKeys = tracks;
    auto again = mag::decode(mag::encode(editing));
    if (again.spriteKeys.size() != 2 || again.boneKeys[0].size() != 3 ||
        again.sprites[1].name != "copy") {
        return 30;
    }
    mag::Project combined{{{"idle", a, 120}, {"singing", editing, 96}}, 0};
    auto bundle = mag::encodeProject(combined);
    auto reopened = mag::decodeProject(bundle);
    if (reopened.clips.size() != 2 || reopened.clips[1].name != "singing" ||
        reopened.clips[1].bpm != 96 || reopened.clips[1].animation.boneKeys[0].size() != 3 ||
        mag::encodeProject(reopened) != bundle) {
        return 31;
    }
    if (mag::uniqueClipName(combined, "idle") != "idle_2") {
        return 32;
    }
    auto badBundle = bundle;
    badBundle.pop_back();
    try {
        mag::decodeProject(badBundle);
        return 33;
    } catch (const std::invalid_argument&) {
    }
    mag::Animation arm;
    arm.bones = {{"upper", mag::noBone}, {"lower", 0}, {"tip", 1}};
    arm.frames = {{{mag::Pose{}, mag::Pose{10, 0}, mag::Pose{10, 0}}, {}}};
    for (bool reverse : {false, true}) {
        auto solution = mag::solveIK(arm, 0, 2, 10, 10, reverse);
        auto p = solution.root.rotation, q = solution.middle.rotation;
        float x = 10 * std::cos(p) + 10 * std::cos(p + q),
              y = 10 * std::sin(p) + 10 * std::sin(p + q);
        if (!solution.reachable || std::abs(x - 10) > 0.001f || std::abs(y - 10) > 0.001f) {
            return 34;
        }
        if ((solution.middle.rotation < 0) != reverse) {
            return 35;
        }
    }
    {
        // Two independent legs must keep their feet planted without rotating the master.
        mag::Clip legs{"legs", {}};
        auto& la = legs.animation;
        la.bones = {{"master", mag::noBone}, {"left hip", 0},   {"left knee", 1}, {"left foot", 2},
                    {"right hip", 0},        {"right knee", 4}, {"right foot", 5}};
        la.frames = {{{mag::Pose{}, mag::Pose{-5, 0}, mag::Pose{0, 10}, mag::Pose{0, 10},
                       mag::Pose{5, 0}, mag::Pose{0, 10}, mag::Pose{0, 10}},
                      {}}};
        auto l = mag::footTarget(la, la.frames[0], 3), r = mag::footTarget(la, la.frames[0], 6);
        la.frames.push_back(la.frames[0]);
        la.frames[1].bones[0].y = 5;
        legs.ik[3][0] = l;
        legs.ik[6][0] = r;
        auto crouch = mag::constrainedFrame(la, 1, legs.ik);
        auto left = mag::footTarget(la, crouch, 3), right = mag::footTarget(la, crouch, 6);
        if (std::hypot(left.x - l.x, left.y - l.y) > 0.001f ||
            std::hypot(right.x - r.x, right.y - r.y) > 0.001f || crouch.bones[0].rotation != 0 ||
            crouch.bones[0].y != 5) {
            return 160;
        }
        auto moved = r;
        moved.x += 3;
        legs.ik[6][1] = moved;
        auto step = mag::footTarget(la, mag::constrainedFrame(la, 1, legs.ik), 6);
        if (std::hypot(step.x - moved.x, step.y - moved.y) > 0.001f) {
            return 161;
        }
        mag::Clip direct{"direct", arm};
        auto newTip = mag::prepareFootChain(direct, 2);
        auto knee = direct.animation.bones[newTip].parent,
             upper = direct.animation.bones[knee].parent;
        if (direct.animation.bones.size() != 4 || direct.animation.bones[upper].parent != 0) {
            return 162;
        }
    }
    {
        mag::Clip shortLeg{"short", {}};
        auto& a = shortLeg.animation;
        a.width = a.height = 100;
        a.bones = {{"master", mag::noBone}, {"foot", 0}};
        a.frames = {{{mag::Pose{}, mag::Pose{0, 20}}, {}}};
        auto tip = mag::prepareFootChain(shortLeg, 1);
        if (a.bones.size() != 4 || a.bones[a.bones[a.bones[tip].parent].parent].parent != 0) {
            return 163;
        }
        auto pin = mag::footTarget(a, a.frames[0], tip);
        if (std::abs(pin.y - 20) > 0.001f) {
            return 164;
        }
        a.frames[0].bones[0].y = 5;
        auto solved = mag::footTarget(a, mag::constrainedFrame(a, 0, {{tip, {{0, pin}}}}), tip);
        if (std::hypot(solved.x - pin.x, solved.y - pin.y) > 0.001f) {
            return 165;
        }
        mag::Clip redundant{"redundant", {}};
        auto& rig = redundant.animation;
        rig.width = rig.height = 100;
        rig.bones = {{"master", mag::noBone},
                     {"connector", mag::noBone},
                     {"hip", 1},
                     {"knee", 2},
                     {"foot", 3}};
        rig.frames = {
            {{mag::Pose{}, mag::Pose{}, mag::Pose{0.5f, 0}, mag::Pose{0, 10}, mag::Pose{0, 10}},
             {}}};
        if (mag::cleanRootConnectors(redundant, 0, 0) != 1 || rig.bones.size() != 4 ||
            rig.bones[1].name != "hip" || rig.bones[1].parent != 0) {
            return 166;
        }
    }
    auto far = mag::solveIK(arm, 0, 2, 100, 0, false);
    if (far.reachable || std::abs(far.root.rotation) > 0.001f ||
        std::abs(far.middle.rotation) > 0.001f) {
        return 36;
    }
    {
        // Stretchable arms follow a distant target without scaling the upper segment.
        mag::Animation stretch;
        stretch.bones = {{"upper", mag::noBone}, {"lower", 0}, {"grip [Stretch IK]", 1}};
        stretch.frames = {{{mag::Pose{}, mag::Pose{2, -10}, mag::Pose{-1, -10}}, {}}};
        for (const auto target : {mag::Pose{8, -35}, mag::Pose{4, -15}}) {
            for (bool reverse : {false, true}) {
                auto pin = target;
                pin.opacity = reverse ? 1.0f : 0.0f;
                auto solved = mag::constrainedFrame(stretch, 0, {{2, {{0, pin}}}});
                auto end = mag::footTarget(stretch, solved, 2);
                if (std::hypot(end.x - target.x, end.y - target.y) > 0.002f ||
                    solved.bones[0].scaleX != 1 || solved.bones[0].scaleY != 1 ||
                    solved.bones[1].scaleX != 1 ||
                    (target.y < -20 ? solved.bones[1].scaleY <= 1 : solved.bones[1].scaleY != 1)) {
                    return 231;
                }
            }
        }
    }
    // Marked chains solve all joints, but the master and end-joint rotation stay authored.
    {
        mag::Animation neck;
        neck.bones = {{"master", mag::noBone}, {"neck [IK chain]", 0}};
        for (unsigned i = 2; i <= 7; ++i) {
            neck.bones.push_back({"joint" + std::to_string(i), i - 1});
        }
        mag::Frame pose;
        pose.bones = {mag::Pose{30, 90}, mag::Pose{}};
        for (unsigned i = 2; i <= 7; ++i) {
            pose.bones.push_back(mag::Pose{0, -10});
        }
        pose.bones.back().rotation = 0.3f;
        neck.frames = {pose};
        for (auto target : {mag::Pose{55, 50, 0, 1, 1, 0}, mag::Pose{30, 55, 0, 1, 1, 0},
                            mag::Pose{30, 55, 0, 1, 1, 1}}) {
            auto solved = mag::constrainedFrame(neck, 0, {{7, {{0, target}}}});
            auto end = mag::footTarget(neck, solved, 7);
            if (std::hypot(end.x - target.x, end.y - target.y) > 0.08f ||
                solved.bones[0].rotation != 0 || solved.bones.back().rotation != 0.3f) {
                return 211;
            }
        }
        const mag::Pose farTarget{30, -100, 0, 1, 1, 0};
        auto solved = mag::constrainedFrame(neck, 0, {{7, {{0, farTarget}}}});
        auto end = mag::footTarget(neck, solved, 7);
        if (std::hypot(end.x - 30, end.y - 30) > 0.01f) {
            return 212;
        }
    }
    // Every previous project signature, and the internal payload wrapper, is rejected.
    for (unsigned version = 1; version <= 9; ++version) {
        auto old = bundle;
        old[3] = static_cast<std::uint8_t>('0' + version);
        old[4] = static_cast<std::uint8_t>(version);
        try {
            mag::decodeProject(old);
            return 39;
        } catch (const std::invalid_argument&) {
        }
    }
    try {
        mag::decodeProject(data);
        return 43;
    } catch (const std::invalid_argument&) {
    }
    // Static frames occupy no event bytes; a long hold retains full sample count.
    auto held = a;
    held.boneKeys.clear();
    held.spriteKeys.clear();
    held.frames.assign(1000, a.frames[0]);
    auto heldBytes = mag::encodePayload(held);
    auto heldDecoded = mag::decodePayload(heldBytes);
    if (heldBytes.size() > 512 || heldDecoded.frames.size() != 1000) {
        return 66;
    }
    // Exact signed zeros, channel changes, disappearing sprites and draw-order changes.
    auto motion = held;
    motion.frames.resize(120);
    for (unsigned i = 0; i < motion.frames.size(); ++i) {
        auto& f = motion.frames[i];
        f.bones[0].x = float(i) * 0.125f;
        f.bones[0].rotation = i % 2 ? -0.0f : 0.0f;
        if (i % 3 == 0) {
            f.sprites.clear();
        } else if (i % 3 == 1) {
            f.sprites = {{1, {float(i), -2, 0.3f, 1, 1, 0.75f}}, {0, {}}};
        } else {
            f.sprites = {{0, {}}, {1, {float(i), -2, 0.3f, 1, 1, 0.75f}}};
        }
    }
    auto motionBytes = mag::encodePayload(motion);
    auto exact = mag::decodePayload(motionBytes);
    if (mag::encodePayload(exact) != motionBytes ||
        !std::signbit(exact.frames[1].bones[0].rotation) ||
        exact.frames[1].sprites[0].sprite != 1 || !exact.frames[3].sprites.empty()) {
        return 67;
    }
    if (motionBytes.size() >= 120 * (4 + 24 * 2 + 28 * 2)) {
        return 79;
    }
    arm.frames.resize(11, arm.frames.front());
    for (std::uint32_t i = 0; i < arm.bones.size(); ++i) {
        arm.boneKeys.push_back(mag::captureTrack(arm, {true, i}));
    }
    mag::KeyTrack targets;
    targets[0] = mag::Pose{10, 0};
    targets[10] = mag::Pose{10, 10};
    targets[0]->opacity = 0;
    targets[10]->opacity = 0;
    mag::Project constrained{{{"arm", arm, 120, {{2, targets}}, true}}, 0};
    auto round = mag::decodeProject(mag::encodeProject(constrained));
    if (!round.clips[0].sharedRig || round.clips[0].ik.at(2).size() != 2) {
        return 40;
    }
    auto solved = mag::constrainedFrame(arm, 5, round.clips[0].ik);
    auto p = solved.bones[0].rotation, q = solved.bones[1].rotation;
    if (std::abs(10 * std::cos(p) + 10 * std::cos(p + q) - 10) > 0.001f ||
        std::abs(10 * std::sin(p) + 10 * std::sin(p + q) - 5) > 0.001f) {
        return 41;
    }
    auto shared = constrained.clips[0];
    shared.name = "other";
    shared.animation.boneKeys[0][0]->x = 5;
    mag::bakeTrack(shared.animation, {true, 0}, shared.animation.boneKeys[0]);
    constrained.clips.push_back(shared);
    constrained.clips[0].animation.bones[0].name = "upper_renamed";
    mag::syncSharedRig(constrained, 0);
    if (constrained.clips[1].animation.bones[0].name != "upper_renamed" ||
        constrained.clips[1].animation.boneKeys[0].at(0)->x != 5) {
        return 42;
    }
    auto moved = mag::moveKeys(targets, 0, 0, 2, 11);
    if (moved.contains(0) || !moved.contains(2) || !moved.contains(10)) {
        return 44;
    }
    auto collision = targets;
    collision.curves[0] = {mag::Ease::Hold};
    collision.curves[10] = {mag::Ease::SmoothBezier};
    auto replaced = mag::moveKeys(collision, 0, 0, 10, 11);
    if (replaced.size() != 1 || replaced.contains(0) || replaced.curves.contains(0) ||
        !replaced.contains(10) || !replaced.at(10) || replaced.at(10)->y != 0 ||
        replaced.curve(10).ease != mag::Ease::Hold || collision.at(10)->y != 10) {
        return 45;
    }
    try {
        mag::moveKeys(targets, 0, 0, 11, 11);
        return 45;
    } catch (const std::invalid_argument&) {
    }
    auto structural = constrained.clips[0];
    mag::reparentBone(structural, 1, mag::noBone);
    if (structural.animation.bones[1].parent != mag::noBone || !structural.ik.empty()) {
        return 46;
    }
    try {
        mag::reparentBone(structural, 1, 2);
        return 47;
    } catch (const std::invalid_argument&) {
    }
    mag::deleteBoneSubtree(structural, 1);
    if (structural.animation.bones.size() != 1 ||
        structural.animation.frames[0].bones.size() != 1) {
        return 48;
    }
    // Deleting a subtree retains artwork and inherited motion.
    {
        mag::Clip c;
        auto& anim = c.animation;
        anim.atlases.push_back({"gfx/test.png", 10, 10});
        anim.bones = {{"root", mag::noBone}, {"child", 0}, {"survivor", mag::noBone}};
        anim.sprites = {{"attached", 0, 1, {0, 0, 10, 10}, 3, 4},
                        {"unaffected", 0, 2, {0, 0, 10, 10}, 0, 0}};
        anim.frames.resize(3);
        for (std::size_t i = 0; i < anim.frames.size(); ++i) {
            auto& frame = anim.frames[i];
            frame.bones = {{float(i * 10), 2, 0, 1, 1, 0.5f}, {3, 4}, {}};
            frame.sprites = {{1, {20, 30}}, {0, {5, 6, 0, 1, 1, 0.8f}}};
        }
        anim.frames[1].sprites.pop_back();
        mag::deleteBoneSubtree(c, 0);
        if (anim.bones.size() != 1 || anim.sprites.size() != 2 ||
            anim.sprites[0].bone != mag::noBone || anim.sprites[1].bone != 0 ||
            anim.sprites[0].pivotX != 3 || anim.frames[1].sprites.size() != 1 ||
            anim.frames[0].sprites[0].sprite != 1 || anim.frames[0].sprites[1].sprite != 0 ||
            std::abs(anim.frames[0].sprites[1].pose.x - 8) > 0.001f ||
            std::abs(anim.frames[2].sprites[1].pose.x - 28) > 0.001f ||
            std::abs(anim.frames[2].sprites[1].pose.y - 12) > 0.001f ||
            std::abs(anim.frames[2].sprites[1].pose.opacity - 0.4f) > 0.001f ||
            anim.spriteKeys.size() != 2 || anim.spriteKeys[0].at(1).has_value()) {
            return 170;
        }
        mag::bakeTrack(anim, {false, 0}, anim.spriteKeys[0]);
        if (anim.frames[1].sprites.size() != 1 ||
            std::abs(anim.frames[2].sprites[1].pose.x - 28) > 0.001f) {
            return 171;
        }
    }
    auto spriteClip = combined.clips[1];
    mag::deleteSprite(spriteClip, 0);
    if (spriteClip.animation.sprites.size() != 1 || spriteClip.animation.spriteKeys.size() != 1 ||
        spriteClip.animation.frames[0].sprites[0].sprite != 0) {
        return 49;
    }
    auto cropped = rig;
    auto oldPivot = cropped.sprites[0].pivotX;
    mag::replaceCrop(cropped, 0, {1, 0, 9, 10});
    if (cropped.sprites[0].crop.x != 1 || cropped.sprites[0].pivotX != oldPivot - 1) {
        return 52;
    }
    try {
        mag::replaceCrop(cropped, 0, {9, 0, 2, 10});
        return 53;
    } catch (const std::invalid_argument&) {
    }
    auto limited = boneKeys;
    limited.curves[0] = {mag::Ease::Back, mag::Direction::Out};
    auto bounded = mag::limitRotation(rig, 0, limited, 0, 1);
    auto limitRig = rig;
    mag::bakeTrack(limitRig, {true, 0}, bounded);
    for (const auto& frame : limitRig.frames) {
        if (frame.bones[0].rotation < 0 || frame.bones[0].rotation > 1.00001f) {
            return 54;
        }
    }
    if (bounded.at(0)->rotation != 0 || bounded.at(10)->rotation != 1 ||
        bounded.curve(0).ease != mag::Ease::Back) {
        return 55;
    }
    auto trimmed = rig;
    auto trimKeys = boneKeys;
    trimKeys.curves[0] = {mag::Ease::Elastic, mag::Direction::Out};
    mag::bakeTrack(trimmed, {true, 0}, trimKeys);
    auto beforeTrim = trimmed.frames;
    mag::trimTrack(trimmed, {true, 0}, trimKeys, 6);
    trimmed.frames.resize(6);
    mag::bakeTrack(trimmed, {true, 0}, trimKeys);
    for (std::size_t i = 0; i < trimmed.frames.size(); ++i) {
        if (std::abs(trimmed.frames[i].bones[0].x - beforeTrim[i].bones[0].x) > 1e-5f ||
            std::abs(trimmed.frames[i].bones[0].rotation - beforeTrim[i].bones[0].rotation) >
                1e-5f) {
            return 69;
        }
    }
    if (trimKeys.curve(0).ease != mag::Ease::Elastic) {
        return 70;
    }
    auto trimTargets = targets;
    trimTargets.curves[0] = {mag::Ease::Quad, mag::Direction::In};
    auto originalTarget = mag::constrainedFrame(arm, 5, {{2, trimTargets}});
    mag::trimIKTrack(trimTargets, 6);
    auto trimmedTarget = mag::constrainedFrame(arm, 5, {{2, trimTargets}});
    if (std::abs(originalTarget.bones[0].rotation - trimmedTarget.bones[0].rotation) > 1e-5f ||
        std::abs(originalTarget.bones[1].rotation - trimmedTarget.bones[1].rotation) > 1e-5f) {
        return 78;
    }
    auto mesh = mag::bindMesh(a, 0, 0, 0, 1, true, 8);
    auto vertices = mag::meshVertices(a, a.frames[0], a.frames[0].sprites[0], mesh);
    if (vertices.size() != 18 || !mag::validMesh(a, mesh)) {
        return 56;
    }
    auto sprite = a.sprites[0];
    auto pose = a.frames[0].sprites[0].pose;
    if (std::abs(vertices.front().x - (pose.x - sprite.pivotX)) > 0.001f ||
        std::abs(vertices.back().y - (pose.y + sprite.crop.height - sprite.pivotY)) > 0.001f) {
        return 57;
    }
    auto bent = a.frames[0];
    bent.bones[1].rotation += 0.5f;
    auto deformed = mag::meshVertices(a, bent, bent.sprites[0], mesh);
    if (std::abs(deformed.front().x - vertices.front().x) > 0.001f ||
        std::hypot(deformed.back().x - vertices.back().x, deformed.back().y - vertices.back().y) <
            0.001f) {
        return 58;
    }
    mesh.vertices[0].weight = 0.25f;
    mag::moveMeshVertex(a, a.frames[0], a.frames[0].sprites[0], mesh, 0, vertices[0].x + 0.25f,
                        vertices[0].y + 0.2f);
    auto edited = mag::meshVertices(a, a.frames[0], a.frames[0].sprites[0], mesh);
    if (std::abs(edited[0].x - vertices[0].x - 0.25f) > 0.001f ||
        std::abs(edited[0].y - vertices[0].y - 0.2f) > 0.001f) {
        return 63;
    }
    auto animatedMesh = mesh;
    animatedMesh.deformationKeys[0] = mesh.vertices;
    animatedMesh.deformationKeys[8] = mesh.vertices;
    animatedMesh.deformationKeys[8][0].offsetX += 0.5f;
    auto halfway = mag::sampleMesh(animatedMesh, 4);
    if (std::abs(halfway.vertices[0].offsetX - mesh.vertices[0].offsetX - 0.25f) > 1e-6f ||
        halfway.vertices[0].weight != mesh.vertices[0].weight ||
        mag::sampleMesh(animatedMesh, 99).vertices[0].offsetX !=
            animatedMesh.deformationKeys[8][0].offsetX) {
        return 130;
    }
    auto invalidMesh = mesh;
    invalidMesh.vertices[0].weight = 1.1f;
    if (mag::validMesh(a, invalidMesh)) {
        return 64;
    }
    mag::Clip mirrored{"mirror", a};
    mag::mirrorClip(mirrored);
    if (mirrored.animation.frames[0].bones[0].scaleX != -a.frames[0].bones[0].scaleX ||
        mirrored.animation.frames[0].bones[0].x != a.width - a.frames[0].bones[0].x) {
        return 59;
    }
    auto transferred = mag::retargetClip(mag::Clip{"source", a}, mag::Clip{"target", a});
    if (transferred.animation.frames.size() != a.frames.size() ||
        transferred.animation.bones.size() != a.bones.size()) {
        return 60;
    }
    if (argc > 1) {
        auto fixture = std::filesystem::path(argv[1]);
        mag::exportProject(fixture.string() + ".rigid.bin", rigidProject);
        auto shadow = a;
        shadow.sprites[0].bone = mag::noBone;
        shadow.frames[1].sprites.push_back(shadow.frames[0].sprites[0]);
        shadow.spriteKeys[0] = mag::captureTrack(shadow, {false, 0});
        shadow.boneKeys[0][1] = mag::Pose{12, 30, 0.8f, 2, 2, 0.5f};
        mag::bakeTrack(shadow, {true, 0}, shadow.boneKeys[0]);
        auto originalShadow = mag::poseAt(shadow, {false, 0}, 1).value();
        auto follow = mag::bindFollow(shadow, shadow.frames[0], 0, 0, true);
        auto followed = shadow.frames[1];
        mag::applyFollows(shadow, followed, {follow});
        auto getShadow = [](const mag::Frame& f) {
            for (const auto& p : f.sprites) {
                if (p.sprite == 0) {
                    return p.pose;
                }
            }
            throw std::runtime_error("missing shadow");
        };
        auto pose = getShadow(followed);
        if (pose.x != originalShadow.x + 12 || pose.y != originalShadow.y ||
            pose.rotation != originalShadow.rotation || pose.scaleX != originalShadow.scaleX ||
            pose.opacity != originalShadow.opacity) {
            return 123;
        }
        auto xy = follow;
        xy.horizontalOnly = false;
        auto both = shadow.frames[1];
        mag::applyFollows(shadow, both, {xy});
        if (getShadow(both).y != originalShadow.y + 30) {
            return 124;
        }
        mag::Clip followClip{"shadow", shadow};
        followClip.follows = {follow};
        mag::Project followProject{{followClip}, 0};
        auto followPath = fixture.string() + ".follow.bin";
        mag::exportProject(followPath, followProject);
        auto readFollow = mag::importProject(followPath);
        if (readFollow.clips[0].follows.size() != 1 ||
            getShadow(readFollow.clips[0].animation.frames[1]).x != pose.x) {
            return 125;
        }
        mag::exportProject(followPath, readFollow);
        if (getShadow(mag::importProject(followPath).clips[0].animation.frames[1]).x != pose.x) {
            return 126;
        }
        mag::Project runtime{{{"idle", a, 120, {}}, {"singing", a, 96, {}}}, 0};
        runtime.clips[1].animation.fps = 48;
        runtime.clips[1].animation.loop = true;
        auto& flipped = runtime.clips[1].animation;
        flipped.frames[1].sprites[0].pose.scaleX = 2;
        flipped.frames[1].sprites[0].pose.scaleY = -1;
        flipped.spriteKeys[1][1] = flipped.frames[1].sprites[0].pose;
        runtime.clips[1].meshes.push_back(mag::bindMesh(a, 1, 1, 0, 1, false, 8));
        runtime.clips[1].meshes[0].vertices[0] = {0.15f, -0.1f, 0.35f};
        auto& keyedMesh = runtime.clips[1].meshes[0];
        keyedMesh.deformationKeys[0] = keyedMesh.vertices;
        keyedMesh.deformationKeys[1] = keyedMesh.vertices;
        keyedMesh.deformationKeys[1][0].offsetX = 0.6f;
        runtime.textureSources["gfx/monsters/1_sheet.png"] =
            "C:/not-installed/example/monsters/1_sheet.png";
        auto projectBytes = mag::encodeProject(runtime);
        auto loaded = mag::decodeProject(projectBytes);
        if (loaded.textureSources != runtime.textureSources) {
            return 110;
        }
        auto withoutSources = runtime;
        withoutSources.textureSources.clear();
        if (!mag::decodeProject(mag::encodeProject(withoutSources)).textureSources.empty()) {
            return 111;
        }
        auto invalidSource = runtime;
        invalidSource.textureSources.begin()->second = std::string("bad\0path", 8);
        try {
            mag::encodeProject(invalidSource);
            return 112;
        } catch (const std::invalid_argument&) {
        }
        if (loaded.clips[1].meshes.size() != 1 || loaded.clips[1].meshes[0].divisions != 8 ||
            loaded.clips[1].meshes[0].vertical) {
            return 61;
        }
        if (loaded.clips[1].meshes[0].vertices[0].weight != 0.35f ||
            loaded.clips[1].meshes[0].vertices[0].offsetX != 0.15f ||
            mag::encodeProject(loaded) != projectBytes) {
            return 65;
        }
        if (loaded.clips[1].meshes[0].deformationKeys.size() != 2 ||
            mag::sampleMesh(loaded.clips[1].meshes[0], 1).vertices[0].offsetX != 0.6f) {
            return 131;
        }
        auto corrupt = runtime;
        corrupt.clips[1].meshes[0].vertices[0].weight = -1;
        try {
            mag::encodeProject(corrupt);
            return 68;
        } catch (const std::invalid_argument&) {
        }
        auto gifPath = fixture.string() + ".gif";
        {
            mag::GifWriter gif(gifPath, 2, 1, 24, true);
            std::vector<std::uint8_t> px{0, 0, 255, 255, 0, 0, 0, 0};
            gif.add(px);
            gif.add(px);
            gif.finish();
        }
        // Large transparent canvas, moving artwork, exact non-RGB332 colors, and
        // enough random colors to exercise 12-bit LZW and dictionary resets.
        {
            constexpr unsigned w = 512, h = 512;
            mag::GifWriter gif(fixture.string() + ".quality.gif", w, h, 24, true);
            std::vector<std::uint8_t> px(w * h * 4);
            auto put = [&](unsigned x, unsigned y, unsigned r, unsigned g, unsigned b) {
                auto i = (y * w + x) * 4;
                px[i] = static_cast<std::uint8_t>(b);
                px[i + 1] = static_cast<std::uint8_t>(g);
                px[i + 2] = static_cast<std::uint8_t>(r);
                px[i + 3] = 255;
            };
            for (unsigned y = 20; y < 150; ++y) {
                for (unsigned x = 20; x < 180; ++x) {
                    put(x, y, 109, 167, 81);
                }
            }
            gif.add(px);
            std::fill(px.begin(), px.end(), 0);
            for (unsigned y = 200; y < 330; ++y) {
                for (unsigned x = 210; x < 370; ++x) {
                    put(x, y, 203, 187, 43);
                }
            }
            gif.add(px);
            std::fill(px.begin(), px.end(), 0);
            unsigned rng = 123456;
            for (unsigned y = 60; y < 260; ++y) {
                for (unsigned x = 60; x < 260; ++x) {
                    rng = rng * 1664525u + 1013904223u;
                    unsigned v = (rng >> 16) & 255;
                    put(x, y, v, v, v);
                }
            }
            gif.add(px);
            std::fill(px.begin(), px.end(), 0);
            gif.add(px);
            gif.finish();
        }
        std::ifstream gifFile(gifPath, std::ios::binary);
        std::string gifData((std::istreambuf_iterator<char>(gifFile)), {});
        if (!gifData.starts_with("GIF89a") || gifData.back() != ';') {
            return 62;
        }
        // Two clips with identical rig definitions must use exactly one rig block.
        if (projectBytes.size() < 20 || projectBytes[16] != 1 || projectBytes[17] != 0 ||
            projectBytes[18] != 0 || projectBytes[19] != 0) {
            return 50;
        }
        if (mag::decodeProject(projectBytes).clips[1].animation.fps != 48) {
            return 51;
        }
        std::ofstream projectFile(fixture.string() + ".magx.bin", std::ios::binary);
        projectFile.write(reinterpret_cast<const char*>(projectBytes.data()),
                          static_cast<std::streamsize>(projectBytes.size()));
        projectFile.close();
        if (!projectFile) {
            return 37;
        }
        // Four unsigned PCM8 samples; 8 kHz mono.
        const unsigned char wav[] = {'R',  'I',  'F', 'F', 40,   0,    0, 0, 'W', 'A', 'V', 'E',
                                     'f',  'm',  't', ' ', 16,   0,    0, 0, 1,   0,   1,   0,
                                     0x40, 0x1f, 0,   0,   0x40, 0x1f, 0, 0, 1,   0,   8,   0,
                                     'd',  'a',  't', 'a', 4,    0,    0, 0, 128, 0,   255, 128};
        auto wavPath = fixture.string() + ".wav";
        std::ofstream wavFile(wavPath, std::ios::binary);
        wavFile.write(reinterpret_cast<const char*>(wav), sizeof(wav));
        wavFile.close();
        auto wave = mag::readWaveform(wavPath);
        if (wave.peaks.size() != 4 || wave.peaks[1] != 1 ||
            std::abs(wave.duration - 0.0005) > 0.0000001) {
            return 38;
        }
        // IEEE float WAV, matching DAW exports, with a trailing metadata chunk.
        const unsigned char floatWav[] = {
            'R', 'I', 'F',  'F',  56,  0,   0,   0,   'W',  'A',  'V', 'E', 'f', 'm',  't', ' ',
            16,  0,   0,    0,    3,   0,   1,   0,   0x40, 0x1f, 0,   0,   0,   0x7d, 0,   0,
            4,   0,   32,   0,    'd', 'a', 't', 'a', 12,   0,    0,   0,   0,   0,    0,   0x3f,
            0,   0,   0x80, 0xbf, 0,   0,   0,   0,   'L',  'I',  'S', 'T', 0,   0,    0,   0};
        auto floatPath = fixture.string() + ".float.wav";
        auto convertedPath = fixture.string() + ".pcm.wav";
        {
            std::ofstream f(floatPath, std::ios::binary);
            f.write(reinterpret_cast<const char*>(floatWav), sizeof(floatWav));
        }
        auto floatWave = mag::readWaveform(floatPath, convertedPath);
        auto convertedWave = mag::readWaveform(convertedPath);
        if (floatWave.peaks.size() != 3 || floatWave.peaks[0] != 0.5f ||
            floatWave.peaks[1] != 1.0f || floatWave.peaks != convertedWave.peaks ||
            floatWave.duration != convertedWave.duration) {
            return 199;
        }
        std::filesystem::remove(floatPath);
        std::filesystem::remove(convertedPath);
        auto fx = a;
        fx.emitters[a.bones[0].name] = {a.sprites[0].name};
        fx.tints[a.sprites[0].name][1] = 0xff0080;
        mag::exportProject(std::string(argv[1]) + ".fx.bin", mag::Project{{{"steam", fx}}, 0});
        auto single = mag::encodeProject(mag::Project{{{"idle", a}}, 0});
        std::ofstream file(argv[1], std::ios::binary);
        file.write(reinterpret_cast<const char*>(single.data()),
                   static_cast<std::streamsize>(single.size()));
        if (!file) {
            return 6;
        }
    }
    return 0;
}
