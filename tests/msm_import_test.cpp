#include "mag/msm_import.hpp"
#include "mag/editor.hpp"
#include <bit>
#include <cmath>
#include <fstream>
#include <iostream>
#include <numbers>

namespace {
using Bytes = std::vector<std::uint8_t>;
void put(Bytes& b, unsigned n) {
    for (unsigned i = 0; i < 4; ++i) {
        b.push_back(static_cast<std::uint8_t>(n >> (8 * i)));
    }
}
void real(Bytes& b, float f) {
    put(b, std::bit_cast<unsigned>(f));
}
void str(Bytes& b, const std::string& s) {
    put(b, static_cast<unsigned>(s.size() + 1));
    b.insert(b.end(), s.begin(), s.end());
    b.push_back(0);
    while (b.size() % 4) {
        b.push_back(0);
    }
}
void check(bool ok, const char* reason) {
    if (!ok) {
        throw std::runtime_error(reason);
    }
}
void layer(Bytes& b, const std::string& name, unsigned id, unsigned parent, float px, float py,
           float x, float y, const std::string& artwork, bool animated) {
    str(b, name);
    put(b, 1);
    put(b, 0);
    put(b, (id << 16) | parent);
    put(b, 0);
    put(b, 0);
    real(b, px);
    real(b, py);
    str(b, "");
    put(b, animated ? 2 : 1);
    put(b, 0);
    real(b, 0);
    real(b, x);
    real(b, y);
    put(b, 0);
    real(b, 100);
    real(b, 100);
    put(b, 0);
    real(b, 0);
    put(b, 0);
    real(b, 100);
    put(b, animated ? 0 : 1);
    str(b, artwork);
    if (animated) {
        put(b, 0xffffffffu);
        real(b, 1);
        put(b, 0);
        real(b, x + 12);
        real(b, y);
        put(b, 255);
        real(b, 0);
        real(b, 0);
        put(b, 0);
        real(b, 90);
        put(b, 0);
        real(b, 50);
        put(b, 1);
        str(b, "face03");
    }
    put(b, 0xffffffffu);
}
// Encode frame-by-frame native samples, intentionally using Hold to mimic a bake.
void sampledLayer(Bytes& b, const std::string& name, unsigned id, unsigned parent,
                  const std::vector<mag::Pose>& poses, const std::string& artwork) {
    str(b, name);
    put(b, 1);
    put(b, 0);
    put(b, (id << 16) | parent);
    put(b, 0);
    put(b, 0);
    real(b, 0);
    real(b, 0);
    str(b, "");
    put(b, static_cast<unsigned>(poses.size()));
    for (unsigned f = 0; f < poses.size(); ++f) {
        const auto& p = poses[f];
        put(b, f ? 0xffffffffu : 0);
        real(b, float(f) / 60);
        if (f) {
            put(b, 1);
        }
        real(b, p.x);
        real(b, p.y);
        put(b, 1);
        real(b, 100 * p.scaleX);
        real(b, 100 * p.scaleY);
        put(b, 1);
        real(b, p.rotation * 180 / std::numbers::pi_v<float>);
        put(b, 1);
        real(b, 100 * p.opacity);
        put(b, 1);
        str(b, artwork);
    }
    put(b, 0xffffffffu);
}
void write(const std::filesystem::path& p, const Bytes& bytes) {
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
}
} // namespace
int testMsmImport(const std::filesystem::path& fixture) {
    namespace fs = std::filesystem;
    try {
        auto root = fixture;
        root += ".msm_fixture";
        fs::create_directories(root / "xml_bin");
        fs::create_directories(root / "xml_resources");
        fs::create_directories(root / "gfx" / "monsters");
        auto bin = root / "xml_bin" / "fixture.bin";
        auto xml = root / "xml_resources" / "fixture.xml";
        auto png = root / "gfx" / "monsters" / "fixture.png";
        std::ofstream(png).put('x');
        std::ofstream(xml) << R"XML(<?xml version="1.0"?>
<!-- comment with <sprite n="Not a sprite" /> -->
<TextureAtlas imagePath="gfx/monsters/fixture.png" width="128" height="128" hires="true">
<sprite n="base" x="0" y="0" w="40" h="48"/>
<sprite n="face01.png" x="40" y="0" w="12" h="20" oX="2" oY="3" r="y"/>
<sprite n="face02" x="55" y="0" w="20" h="12"/>
<sprite n="face03" x="80" y="0" w="20" h="12"/>
</TextureAtlas>)XML";
        Bytes bytes;
        put(bytes, 1);
        str(bytes, "fixture.xml");
        put(bytes, 0);
        put(bytes, 0);
        put(bytes, 2);
        str(bytes, "Idle");
        put(bytes, (100u << 16) | 100u);
        real(bytes, 0);
        put(bytes, 1);
        put(bytes, 2);
        // Children precede parents in draw order, IDs need not equal list indices.
        layer(bytes, "Face", 7, 42, 5, 4, 14, 17, "face01", true);
        layer(bytes, "Base", 42, 65535, 10, 12, 50, 60, "base", false);
        str(bytes, "Empty");
        put(bytes, (100u << 16) | 100u);
        real(bytes, -1);
        put(bytes, 1);
        put(bytes, 0);
        write(bin, bytes);
        check(mag::isMsmBin(bin), "MSM detection");
        auto probe = [&](const fs::path& path) {
            check(fs::equivalent(path, png), "automatic XML/PNG discovery");
            return std::pair<unsigned, unsigned>{128, 128};
        };
        auto result = mag::importMsm(bin, {}, probe);
        check(result.clips == 2 && result.project.clips.size() == 3, "all clips and default pose");
        auto& a = result.project.clips[0].animation;
        check(a.bones.size() == 2 && a.bones[0].name == "Base" && a.bones[1].parent == 0,
              "parent ID hierarchy");
        check(a.frames.size() == 61 && a.fps == 60 && a.sprites.size() == 4, "timing and variants");
        check(a.frames[0].bones[1].x == 4 && a.frames[0].bones[1].y == 5, "parent anchor offset");
        check(std::abs(a.frames[30].bones[1].x - 10) < 0.001f &&
                  std::abs(a.frames[30].bones[1].rotation - std::numbers::pi_v<float> / 4) < 0.001f,
              "independent channel interpolation");
        auto& importedClip = result.project.clips[0];
        auto evaluated = [&](std::size_t f) {
            return mag::constrainedFrame(a, f, importedClip.ik, importedClip.smart);
        };
        auto f0 = evaluated(0), f30 = evaluated(30), last = evaluated(60);
        check(f0.sprites.size() == 2 && f0.sprites[0].sprite == 0, "back-to-front order");
        check(importedClip.smart.size() == 1 && result.project.clips.back().smart.size() == 1,
              "animated and default pose variant dials");
        check(a.boneKeys[1].size() < 6 && result.editableKeys < result.sampledKeys,
              "smooth native motion simplified");
        const auto& first = f0.sprites[1];
        check(a.sprites[first.sprite].pivotX == 7 && a.sprites[first.sprite].pivotY == 8 &&
                  first.pose.scaleX == 0.5f &&
                  std::abs(first.pose.rotation + std::numbers::pi_v<float> / 2) < 0.001f,
              "rotated high-resolution trim pivot");
        check(a.sprites[f30.sprites.back().sprite].name.find("face02") != std::string::npos,
              "numbered artwork transition");
        check(a.sprites[last.sprites.back().sprite].name.find("face03") != std::string::npos &&
                  std::abs(last.sprites.back().pose.opacity - 0.5f) < 0.001f,
              "final opacity/sprite switch");
        check(result.project.clips[1].animation.frames.size() == 1 &&
                  result.project.clips[1].animation.bones.empty(),
              "empty clip preservation");
        auto avif = png;
        avif.replace_extension(".avif");
        std::ofstream(avif).put('x');
        auto avifProbe = [&](const fs::path& path) {
            check(fs::equivalent(path, avif), "AVIF preferred over PNG");
            return std::pair<unsigned, unsigned>{128, 128};
        };
        auto fromAvif = mag::importMsm(bin, {}, avifProbe);
        check(fromAvif.project.textureSources.begin()->second.ends_with(".avif"),
              "AVIF source recorded");
        auto fallback = mag::importMsm(bin, {}, [&](const fs::path& path) {
            return path.extension() == ".avif" ? std::pair<unsigned, unsigned>{64, 64}
                                               : probe(path);
        });
        check(fallback.project.textureSources.begin()->second.ends_with(".png"),
              "Invalid AVIF falls back to PNG");
        fs::remove(avif);
        check(mag::exportMsm(bin, result.project, {}, probe) == bytes,
              "Unedited native export is byte-identical");
        auto edited = result.project;
        auto& track = edited.clips[0].animation.boneKeys[1];
        auto pose = edited.clips[0].animation.frames[30].bones[1];
        pose.x += 25;
        track[30] = pose;
        auto out = root / "xml_bin" / "edited.bin";
        write(out, mag::exportMsm(bin, edited, {}, probe));
        auto reopened = mag::importMsm(out, {}, probe);
        check(reopened.clips == 2 &&
                  std::abs(reopened.project.clips[0].animation.frames[30].bones[1].x - 35) < 0.001f,
              "Native edited export round trip");
        const auto& reclip = reopened.project.clips[0];
        auto reLast = mag::constrainedFrame(reclip.animation, reclip.animation.frames.size() - 1,
                                            reclip.ik, reclip.smart);
        check(std::abs(reLast.sprites.back().pose.opacity - 0.5f) < 0.001f,
              "Native edited export keeps opacity");
        edited.clips[0].animation.sprites[0].pivotX += 1;
        bool invalidEdit = false;
        try {
            (void)mag::exportMsm(bin, edited, {}, probe);
        } catch (const std::runtime_error&) {
            invalidEdit = true;
        }
        check(invalidEdit, "Reject incompatible rig edits");
        auto encoded = mag::encodeProject(result.project);
        auto decoded = mag::decodeProject(encoded);
        check(decoded.clips.size() == 3 && decoded.textureSources == result.project.textureSources,
              "MAGX round trip");
        auto rebaked = decoded.clips[0].animation;
        for (unsigned i = 0; i < rebaked.boneKeys.size(); ++i) {
            mag::bakeTrack(rebaked, {true, i}, rebaked.boneKeys[i]);
        }
        for (unsigned i = 0; i < rebaked.spriteKeys.size(); ++i) {
            mag::bakeTrack(rebaked, {false, i}, rebaked.spriteKeys[i]);
        }
        check(rebaked.frames[30].bones[1].x == a.frames[30].bones[1].x &&
                  rebaked.frames[30].sprites.back().sprite == a.frames[30].sprites.back().sprite,
              "editable key rebake");
        // A genuinely baked cubic and a planted, articulated two-link limb.
        // Both are intentionally sampled on all 61 frames.
        Bytes dense;
        put(dense, 1);
        str(dense, "fixture.xml");
        put(dense, 0);
        put(dense, 0);
        put(dense, 1);
        str(dense, "Idle");
        put(dense, (100u << 16) | 100u);
        real(dense, 0);
        put(dense, 1);
        put(dense, 4);
        std::vector<mag::Pose> cubic, upper, lower, foot;
        for (unsigned f = 0; f <= 60; ++f) {
            const float t = float(f) / 60, x = 3 * t;
            const float bend = std::acos((x * x + 15 * 15 - 200) / 200);
            mag::Pose p;
            p.x = 40 * t * t * (3 - 2 * t);
            cubic.push_back(p);
            p.x = x;
            p.rotation =
                std::atan2(15.0f, -x) - std::atan2(10 * std::sin(bend), 10 + 10 * std::cos(bend));
            upper.push_back(p);
            p.x = 10;
            p.rotation = bend;
            lower.push_back(p);
            p.rotation = 0;
            foot.push_back(p);
        }
        sampledLayer(dense, "body", 1, 65535, cubic, "base");
        sampledLayer(dense, "left upper leg", 2, 65535, upper, "base");
        sampledLayer(dense, "left lower leg", 3, 2, lower, "base");
        sampledLayer(dense, "left foot", 4, 3, foot, "base");
        auto denseBin = root / "xml_bin" / "baked.bin";
        write(denseBin, dense);
        auto fitted = mag::importMsm(denseBin, {}, probe);
        const auto& fittedClip = fitted.project.clips[0];
        const auto& fit = fittedClip.animation;
        auto boneId = [&](const std::string& name) {
            for (unsigned i = 0; i < fit.bones.size(); ++i) {
                if (fit.bones[i].name == name) {
                    return i;
                }
            }
            throw std::runtime_error("Missing fixture bone: " + name);
        };
        auto bodyId = boneId("body"), footId = boneId("left foot");
        check(fit.boneKeys[bodyId].size() == 2 &&
                  fit.boneKeys[bodyId].curve(0).ease == mag::Ease::Bezier,
              "Baked cubic reduced to two editable Bezier keys");
        check(fittedClip.ik.contains(footId) && fittedClip.ik.at(footId).contains(0) &&
                  fitted.project.clips.back().ik.contains(footId),
              "Planted foot reconstructed as a live IK pin in clip and default pose");
        for (unsigned f = 0; f <= 60; ++f) {
            const auto evaluated = mag::constrainedFrame(fit, f, fittedClip.ik, fittedClip.smart);
            auto target = mag::footTarget(fit, evaluated, footId);
            check(std::hypot(target.x, target.y - 15) < 0.15f &&
                      std::abs(fit.frames[f].bones[bodyId].x - cubic[f].x) < 0.15f,
                  "Reconstructed cubic and live IK preserve sampled motion");
        }
        check(mag::exportMsm(denseBin, fitted.project, {}, probe) == dense,
              "Inferred Bezier and IK round trip without changing original bytes");
        const auto& restClip = result.project.clips.back();
        auto preview =
            mag::constrainedFrame(restClip.animation, 0, restClip.ik, restClip.smart, 0, 1);
        check(preview.sprites.size() == 2 &&
                  restClip.animation.sprites[preview.sprites.back().sprite].name.find("face03") !=
                      std::string::npos,
              "Default pose dial actually switches artwork in preview");
        // Different clips contribute different artwork. None of these static
        // clips has local sprite swaps, yet both dials must be available in all.
        Bytes shared;
        put(shared, 1);
        str(shared, "fixture.xml");
        put(shared, 0);
        put(shared, 0);
        put(shared, 4);
        for (unsigned ci = 0; ci < 4; ++ci) {
            const std::string names[] = {"Idle", "Sing", "Gesture", "Hidden"};
            const std::string faces[] = {"face01", "face02", "face03", ""};
            str(shared, names[ci]);
            put(shared, (100u << 16) | 100u);
            real(shared, 0);
            put(shared, 1);
            put(shared, 3);
            // Different pivots on the same named layer must use each clip's own
            // geometry rather than copying another clip's sprite definition.
            layer(shared, "Face", 7, 42, 5 + float(ci), 4, 14, 17, faces[ci], false);
            layer(shared, "Hand", 8, 42, 1, 2, 8, 9, ci == 2 ? "face03" : "face01", false);
            layer(shared, "Base", 42, 65535, 10, 12, 50, 60, "base", false);
        }
        auto sharedBin = root / "xml_bin" / "shared.bin";
        write(sharedBin, shared);
        auto accumulated = mag::importMsm(sharedBin, {}, probe);
        check(accumulated.clips == 4 && accumulated.project.clips.size() == 5,
              "Shared dial fixture has all clips and default pose");
        const auto& catalogClip = accumulated.project.clips[0];
        for (unsigned ci = 0; ci < accumulated.project.clips.size(); ++ci) {
            const auto& c = accumulated.project.clips[ci];
            check(c.smart.size() == 2 && c.smart[0].name == "Face variants" &&
                      c.smart[1].name == "Hand variants" && c.smart[0].effects.size() == 3 &&
                      c.smart[1].effects.size() == 2,
                  "Both accumulated dials are available in every compatible clip");
            for (unsigned d = 0; d < c.smart.size(); ++d) {
                for (unsigned e = 0; e < c.smart[d].effects.size(); ++e) {
                    const auto& actual = c.smart[d].effects[e];
                    const auto& expected = catalogClip.smart[d].effects[e];
                    check(actual.target == expected.target &&
                              actual.rangeStart == expected.rangeStart &&
                              actual.rangeEnd == expected.rangeEnd,
                          "Shared dial artwork order and intervals match across clips");
                }
            }
            auto faceValue = ci < 4 ? float(ci) / 3 : 0.0f;
            check(std::abs(mag::smartValue(c.smart[0], 0) - faceValue) < 0.0001f,
                  "Each clip retains its original state in the shared dial range");
            auto visible = mag::constrainedFrame(c.animation, 0, c.ik, c.smart);
            check(visible.sprites.size() == (ci == 3 ? 2 : 3),
                  "Shared dials preserve the imported visible artwork");
            auto alternate = mag::constrainedFrame(c.animation, 0, c.ik, c.smart, 0, 2.0f / 3);
            const auto& face = c.animation.sprites[alternate.sprites.back().sprite];
            check(face.name == "Face:face03" && face.pivotX == (5 + float(ci < 4 ? ci : 0)) / 0.5f,
                  "All clips can preview artwork from another clip using their own pivot");
        }
        check(mag::exportMsm(sharedBin, accumulated.project, {}, probe) == shared,
              "Shared dial import exports unchanged native source byte-for-byte");
        mag::MsmOptions beforeShared;
        beforeShared.inferControls = false;
        auto legacy = mag::importMsm(sharedBin, beforeShared, probe);
        check(mag::exportMsm(sharedBin, legacy.project, {}, probe) == shared,
              "Older local-only sprite tables still native-export correctly");
        auto dialEdited = accumulated.project;
        dialEdited.clips[0].smart[0].keys[0] = 2.0f / 3;
        auto switched = root / "xml_bin" / "shared_edited.bin";
        write(switched, mag::exportMsm(sharedBin, dialEdited, {}, probe));
        auto switchedImport = mag::importMsm(switched, {}, probe);
        const auto& switchedClip = switchedImport.project.clips[0];
        auto switchedFrame =
            mag::constrainedFrame(switchedClip.animation, 0, switchedClip.ik, switchedClip.smart);
        check(switchedClip.animation.sprites[switchedFrame.sprites.back().sprite].name ==
                  "Face:face03",
              "Native export supports switching to artwork originally used only by another clip");
        bool mismatch = false;
        try {
            mag::importMsm(bin, {},
                           [](const auto&) { return std::pair<unsigned, unsigned>{64, 64}; });
        } catch (const mag::MsmAssetError& e) {
            mismatch = e.kind == mag::MsmAssetKind::Texture &&
                       std::string(e.what()).find("128 x 128") != std::string::npos;
        }
        check(mismatch, "texture mismatch diagnostic");
        fs::remove(xml);
        bool missing = false;
        try {
            mag::importMsm(bin, {}, probe);
        } catch (const mag::MsmAssetError& e) {
            missing = e.kind == mag::MsmAssetKind::Xml && e.reference == "fixture.xml";
        }
        check(missing, "missing XML diagnostic");
        bytes.pop_back();
        write(bin, bytes);
        bool rejected = false;
        try {
            mag::importMsm(bin, {}, probe);
        } catch (const std::runtime_error& e) {
            rejected = std::string(e.what()).find("Truncated") != std::string::npos;
        }
        check(rejected, "truncated BIN rejected before assets");
        // Leave a clean synthetic fixture for the Windows editor smoke test.
        bytes.push_back(0);
        write(bin, bytes);
        std::ofstream(xml)
            << R"XML(<TextureAtlas imagePath="gfx/monsters/fixture.png" width="128" height="128" hires="true">
<sprite n="base" x="0" y="0" w="40" h="48"/>
<sprite n="face01" x="40" y="0" w="12" h="20" oX="2" oY="3" r="y"/>
<sprite n="face02" x="55" y="0" w="20" h="12"/>
<sprite n="face03" x="80" y="0" w="20" h="12"/>
</TextureAtlas>)XML";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "MSM importer: " << e.what() << '\n';
        return 1;
    }
}
