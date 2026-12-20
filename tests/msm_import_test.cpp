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
        check(a.frames[0].sprites.size() == 2 && a.frames[0].sprites[0].sprite == 0,
              "back-to-front order");
        const auto& first = a.frames[0].sprites[1];
        check(a.sprites[first.sprite].pivotX == 7 && a.sprites[first.sprite].pivotY == 8 &&
                  first.pose.scaleX == 0.5f &&
                  std::abs(first.pose.rotation + std::numbers::pi_v<float> / 2) < 0.001f,
              "rotated high-resolution trim pivot");
        check(a.sprites[a.frames[30].sprites.back().sprite].name.find("face02") !=
                  std::string::npos,
              "numbered artwork transition");
        check(a.sprites[a.frames.back().sprites.back().sprite].name.find("face03") !=
                      std::string::npos &&
                  std::abs(a.frames.back().sprites.back().pose.opacity - 0.5f) < 0.001f,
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
        auto pose = *track.at(30);
        pose.x += 25;
        track[30] = pose;
        auto out = root / "xml_bin" / "edited.bin";
        write(out, mag::exportMsm(bin, edited, {}, probe));
        auto reopened = mag::importMsm(out, {}, probe);
        check(reopened.clips == 2 &&
                  std::abs(reopened.project.clips[0].animation.frames[30].bones[1].x - 35) < 0.001f,
              "Native edited export round trip");
        check(
            std::abs(reopened.project.clips[0].animation.frames.back().sprites.back().pose.opacity -
                     0.5f) < 0.001f,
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
