#include "mag/ma_export.hpp"
#include <cmath>
#include <numbers>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

int testMAExport() {
    mag::Clip clip{"sing", {}};
    auto& a = clip.animation;
    a.width = 100;
    a.height = 80;
    a.fps = 30;
    a.atlases = {{"sheet.png", 2048, 1024}};
    a.bones = {{"master", mag::noBone}, {"hip", 0}, {"knee", 1}, {"foot", 2}};
    a.sprites = {{"foot", 0, 3, {40, 20, 8, 4}, 4, 2},
                 {"shadow", 0, mag::noBone, {0, 0, 4, 4}, 2, 2}};
    a.frames = {{{mag::Pose{50, 0}, mag::Pose{}, mag::Pose{0, 10}, mag::Pose{0, 10}},
                 {{1, mag::Pose{30, 30}}, {0, mag::Pose{}}}}};
    a.frames.push_back(a.frames[0]);
    a.frames[1].bones[0].y = 5;
    clip.ik[3][0] = mag::footTarget(a, a.frames[0], 3);
    clip.follows.push_back(mag::bindFollow(a, a.frames[0], 1, 0, false));
    auto ids = mag::parseMAImageIds(" rbxassetid://123456789012345 ", 1);
    std::ostringstream out;
    auto result = mag::writeMA(out, clip, ids);
    auto json = out.str();
    auto has = [&](const std::string& s) { return json.find(s) != std::string::npos; };
    if (result.layers != 2 || !has("\"formatVersion\":3") || !has("\"loop\":false") ||
        !has("\"totalFrames\":2") || !has("\"bones\":[]") || !has("\"enabled\":true") ||
        !has("\"rectOffset\":[20.00000,10.00000]") || !has("\"rectSize\":[4.00000,2.00000]") ||
        !has("\"center\":[30.00000,35.00000]") || !has("\"center\":[50.00000,20.00000]") ||
        !has("\"imageId\":\"rbxassetid://123456789012345\"")) {
        return 1;
    }
    // The pinned foot must be present at both sampled frames, not at the unsolved y=25.
    const std::string planted = "\"center\":[50.00000,20.00000]";
    auto first = json.find(planted);
    auto second = json.find(planted, first + planted.size());
    auto third = second == std::string::npos ? second : json.find(planted, second + planted.size());
    if (third == std::string::npos || has("\"center\":[50.00000,25.00000]") ||
        a.frames[1].bones[0].y != 5) {
        return 2;
    }
    auto fx = clip;
    fx.follows.clear();
    fx.ik.clear();
    fx.animation.tints["foot"][1] = 0xff0080;
    fx.animation.emitters["hip"] = {"foot"};
    auto roundtrip = mag::decodeProject(mag::encodeProject(mag::Project{{fx}, 0}));
    const auto& saved = roundtrip.clips[0].animation;
    if (mag::particlesAt(saved, 0).size() != 16 || mag::tintAt(saved, "foot", 0) != 0xffffff ||
        mag::tintAt(saved, "foot", 1) != 0xff0080) {
        return 9;
    }
    std::ostringstream effects;
    mag::writeMA(effects, roundtrip, ids);
    if (effects.str().find("\"particle\":true") == std::string::npos ||
        effects.str().find("\"color\":[255,0,128]") == std::string::npos) {
        return 10;
    }
    fx.animation.tints["foot"] = {{0, 0}, {2, 0xffffff}};
    if (mag::tintAt(fx.animation, "foot", 1) != 0x808080) {
        return 11;
    }
    fx.animation.emitters["hip"].life = 100;
    if (mag::validEmitter(fx.animation.emitters["hip"])) {
        return 12;
    }
    // Reorder layers and hide a sprite. The fixed-z MA variants must be separate.
    a.frames[1].sprites = {{0, mag::Pose{0, 0, 0, -1, 1}}};
    clip.name = "Mute";
    std::ostringstream mute;
    auto variants = mag::writeMA(mute, clip, ids, false, false);
    auto m = mute.str();
    if (variants.layers != 3 || m.find("\"loop\":true") == std::string::npos ||
        m.find("\"enabled\":false") == std::string::npos ||
        m.find("\"rectSize\":[-8.00000,4.00000]") == std::string::npos ||
        m.find("\"transparency\":1.00000") == std::string::npos ||
        m.find("\"name\":\"foot [layer 1]\"") == std::string::npos) {
        return 3;
    }
    try {
        mag::parseMAImageIds("123, invalid", 2);
        return 4;
    } catch (const std::invalid_argument&) {
    }
    // Opposite extremes are in different clips; neither clip alone encloses the project.
    mag::Project project;
    mag::Clip idle{"idle", {}};
    auto& simple = idle.animation;
    simple.width = 200;
    simple.height = 200;
    simple.atlases = {{"sheet.png", 128, 128}};
    simple.sprites = {{"body", 0, mag::noBone, {0, 0, 20, 10}, 10, 5}};
    simple.frames = {{{}, {{0, mag::Pose{20, 40}}}}, {{}, {{0, mag::Pose{30, 50}}}}};
    auto singing = idle;
    singing.name = "sing";
    singing.animation.frames = {{{}, {{0, mag::Pose{110, 100}}}},
                                {{}, {{0, mag::Pose{150, 10}}}},
                                {{}, {{0, mag::Pose{900, 900, 0, 1, 1, 0}}}}};
    project.clips = {idle, singing};
    const std::string combined =
        "\"boundingBox\":{\"enabled\":true,\"rotation\":0,\"center\":[85.00000,55.00000],"
        "\"size\":[166.00000,116.00000]}";
    // x=[10,160], y=[5,105]; padding is eight pixels on each side.
    for (std::uint32_t index : {0u, 1u}) {
        project.active = index;
        std::ostringstream combinedOut;
        auto combinedResult = mag::writeMA(combinedOut, project, ids);
        auto data = combinedOut.str();
        if (combinedResult.layers != 1 || data.find(combined) == std::string::npos ||
            data.find(index == 0 ? "\"totalFrames\":2" : "\"totalFrames\":3") ==
                std::string::npos ||
            data.find(index == 0 ? "\"loop\":true" : "\"loop\":false") == std::string::npos) {
            return 5;
        }
    }
    // A legacy project derives its editable default from idle, not the active singing clip.
    project.active = 1;
    auto rest = mag::ensureDefaultPose(project);
    if (project.clips[rest].name != mag::defaultPoseName ||
        project.clips[rest].animation.frames.size() != 1 ||
        project.clips[rest].animation.frames[0].sprites[0].pose.x != 20 ||
        project.clips[1].animation.frames.size() != 3 || mag::ensureDefaultPose(project) != rest) {
        return 6;
    }
    // Custom bounds are pivot-local and survive MAGX serialization without changing crop.
    project.spriteBounds["body"] = {-2, -3, 4, 6};
    auto decoded = mag::decodeProject(mag::encodeProject(project));
    if (decoded.spriteBounds != project.spriteBounds ||
        decoded.clips[rest].animation.frames.size() != 1 ||
        decoded.clips[1].animation.sprites[0].crop.width != 20) {
        return 7;
    }
    std::ostringstream custom;
    mag::writeMA(custom, decoded, ids);
    auto data = custom.str();
    if (data.find("\"boundingBox\":{\"enabled\":true,\"rotation\":0,\"center\":[85.00000,55.00000],"
                  "\"size\":[150.00000,112.00000]}") == std::string::npos ||
        data.find("\"rest\":{\"scaleType\":\"Stretch\",\"imageId\":\"rbxassetid://"
                  "123456789012345\",\"center\":[20.00000,40.00000]") == std::string::npos ||
        data.find("\"totalFrames\":3") == std::string::npos) {
        return 8;
    }
    auto cut = clip;
    cut.ik.clear();
    cut.follows.clear();
    cut.animation.bones.push_back({"[Clip below] hip", mag::noBone});
    for (auto& f : cut.animation.frames) {
        f.bones.push_back(mag::Pose{0, 20});
    }
    auto checked = mag::decodeProject(mag::encodeProject(mag::Project{{cut}, 0}));
    std::ostringstream clipped;
    mag::writeMA(clipped, checked, ids);
    const auto dataCut = clipped.str();
    if (dataCut.find("\"center\":[50.00000,19.00000]") == std::string::npos ||
        dataCut.find("\"rectSize\":[4.00000,1.00000]") == std::string::npos ||
        dataCut.find("\"transparency\":1.00000") == std::string::npos ||
        dataCut.find("\"center\":[30.00000,30.00000]") == std::string::npos) {
        return 11;
    }
    // More than two scaled texels are needed to distinguish rotated strips.
    // Increase the crop resolution while holding the world-space footprint fixed.
    cut.animation.sprites[0].crop.width = 32;
    cut.animation.sprites[0].crop.height = 16;
    cut.animation.sprites[0].pivotX = 16;
    cut.animation.sprites[0].pivotY = 8;
    for (auto& f : cut.animation.frames) {
        for (auto& entry : f.sprites) {
            if (entry.sprite == 0) {
                entry.pose.scaleX *= .25f;
                entry.pose.scaleY *= .25f;
            }
        }
    }
    cut.animation.frames.front().bones[3].rotation = 0.6f;
    cut.animation.frames.front().bones[3].scaleX = -1;
    std::ostringstream rotated;
    if (mag::writeMA(rotated, cut, ids).layers < 3 ||
        rotated.str().find("\"rectSize\":[-") == std::string::npos) {
        return 12;
    }
    // A large stage sprite from a downscaled, odd-sized crop previously produced
    // subpixel ImageRectSize strips. Exercise straight, rotated, mirrored, fully
    // visible, fully clipped and less-than-one-texture-pixel visible samples.
    mag::Clip strips{"sing", {}};
    auto& art = strips.animation;
    art.width = 400;
    art.height = 400;
    art.atlases = {{"sheet.png", 4096, 2048}};
    art.bones = {{"body", mag::noBone}, {"[Clip below] body", mag::noBone}};
    art.sprites = {{"art", 0, 0, {5, 7, 15, 17}, 7.5f, 8.5f}};
    auto frame = [](float angle, float sx, float clipY) {
        return mag::Frame{{mag::Pose{}, mag::Pose{0, clipY}},
                          {{0, mag::Pose{80, 50, angle, sx, 6}}}};
    };
    art.frames = {frame(0, 12, 50),   frame(.65f, 12, 50), frame(1.4f, -12, 50), frame(0, 12, 200),
                  frame(0, 12, -100), frame(0, -12, 50),   frame(0, 12, 0)};
    std::ostringstream stripsOut;
    auto stripResult = mag::writeMA(stripsOut, strips, ids);
    const auto stripData = stripsOut.str();
    if (stripResult.layers < 4 || stripResult.layers > 10 ||
        stripData.find("\"rectOffset\":[1.00000,2.00000],\"rectSize\":[4.00000,2.00000]") ==
            std::string::npos ||
        stripData.find("\"rectOffset\":[5.00000,2.00000],\"rectSize\":[-4.00000,2.00000]") ==
            std::string::npos) {
        return 13;
    }
    const std::regex rect(
        R"re("rectOffset":\[(-?[0-9.]+),(-?[0-9.]+)\],"rectSize":\[(-?[0-9.]+),(-?[0-9.]+)\])re");
    std::size_t rectCount = 0;
    for (auto it = std::sregex_iterator(stripData.begin(), stripData.end(), rect);
         it != std::sregex_iterator(); ++it) {
        const auto x = std::stod((*it)[1]), y = std::stod((*it)[2]);
        const auto w = std::stod((*it)[3]), h = std::stod((*it)[4]);
        if (x != std::round(x) || y != std::round(y) || w != std::round(w) || h != std::round(h) ||
            w == 0 || h <= 0 || std::min(x, x + w) < 1 || std::max(x, x + w) > 5 || y < 2 ||
            y + h > 6) {
            return 14;
        }
        ++rectCount;
    }
    if (rectCount < stripResult.layers * 3) {
        return 15;
    }
    // The conservative strip rectangles must not extend below the guide at
    // any sampled frame, including a rotation/flip. No subpixel sliver is emitted.
    const std::regex visible(
        R"re("frame":([0-9]+),"scaleType":"Stretch","imageId":"[^"]+",)re"
        R"re("center":\[(-?[0-9.]+),(-?[0-9.]+)\],"size":\[([0-9.]+),([0-9.]+)\],)re"
        R"re("rotation":(-?[0-9.]+),"transparency":([0-9.]+))re");
    std::set<int> visibleFrames;
    for (auto it = std::sregex_iterator(stripData.begin(), stripData.end(), visible);
         it != std::sregex_iterator(); ++it) {
        if (std::stod((*it)[7]) == 1) {
            continue;
        }
        const auto i = std::stoi((*it)[1]);
        const auto y = std::stod((*it)[3]), w = std::stod((*it)[4]), h = std::stod((*it)[5]);
        const auto angle = std::stod((*it)[6]) * std::numbers::pi / 180;
        const auto bottom = y + (std::abs(std::sin(angle)) * w + std::abs(std::cos(angle)) * h) / 2;
        if (bottom > (i == 3 ? 200 : 50) + .001 || i == 4 || i >= 6) {
            return 16;
        }
        visibleFrames.insert(i);
    }
    if (visibleFrames != std::set<int>{0, 1, 2, 3, 5}) {
        return 17;
    }
    auto straight = strips;
    straight.animation.frames = {art.frames[0]};
    std::ostringstream straightOut;
    if (mag::writeMA(straightOut, straight, ids).layers != 1 ||
        straightOut.str().find("\"center\":[80.00000,24.50000],\"size\":[180.00000,51.00000]") ==
            std::string::npos ||
        straightOut.str().find("\"center\":[80.00000,24.50000],\"size\":[196.00000,67.00000]") ==
            std::string::npos) {
        return 18;
    }
    // The idle/default pose is intact, whereas singing needs the cut layers.
    // Both exports must have the same identities for clip-to-clip playback.
    auto solid = strips;
    solid.name = "Idle";
    solid.animation.frames = {art.frames[3]};
    auto covered = strips;
    covered.name = "Covered";
    covered.animation.frames = {art.frames[4]};
    mag::Project clippedProject{{solid, strips, covered}, 0};
    const std::regex name(R"re("name":"([^"]+)")re");
    std::set<std::string> names;
    for (std::uint32_t i : {0u, 1u, 2u}) {
        clippedProject.active = i;
        std::ostringstream selected;
        auto converted = mag::writeMA(selected, clippedProject, ids);
        const auto data = selected.str();
        std::set<std::string> current;
        for (auto it = std::sregex_iterator(data.begin(), data.end(), name);
             it != std::sregex_iterator(); ++it) {
            current.insert((*it)[1]);
        }
        if (converted.layers != stripResult.layers || current.size() != converted.layers ||
            (i != 0 && current != names)) {
            return 19;
        }
        names = current;
        if (i != 1) {
            for (auto it = std::sregex_iterator(data.begin(), data.end(), visible);
                 it != std::sregex_iterator(); ++it) {
                if (std::stod((*it)[7]) != 1 && (i == 2 || std::stod((*it)[4]) != 180)) {
                    return 20;
                }
            }
        }
    }
    return 0;
}
