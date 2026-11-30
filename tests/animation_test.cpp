#include "mag/animation.hpp"
#include "mag/editor.hpp"
#include <cmath>
#include <fstream>
#include <stdexcept>

int main(int argc, char** argv) {
    auto a = mag::spriteSheet({"gfx/monsters/1_sheet.png", 2, 1}, 1, 1, 24, 0, false);
    a.builddate = 1700000001;
    a.creationdate = 1700000000;
    a.bones.push_back({"child", 0});
    for (auto& frame : a.frames) {
        frame.bones.push_back({2, 3, 0.1f, 1, 1, 0.5f});
    }
    a.sprites[1].bone = 1;
    a.frames[1].sprites[0].pose = {4, 5, 0.2f, 2, 1, 0.75f};
    const auto data = mag::encode(a);
    const auto b = mag::decode(data);
    if (b.builddate != a.builddate || b.creationdate != a.creationdate || b.loop ||
        b.frames.size() != 2 || b.bones[1].parent != 0 || b.sprites[1].crop.x != 1 ||
        b.frames[1].sprites[0].pose.x != 4 || b.atlases[0].path != "gfx/monsters/1_sheet.png" ||
        mag::encode(b) != data) {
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
    if (argc > 1) {
        std::ofstream file(argv[1], std::ios::binary);
        file.write(reinterpret_cast<const char*>(data.data()),
                   static_cast<std::streamsize>(data.size()));
        if (!file) {
            return 6;
        }
    }
    return 0;
}
