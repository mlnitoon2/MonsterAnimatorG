#include "mag/moho_import.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using Bytes = std::vector<std::uint8_t>;
void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}
void le(Bytes& out, std::uint32_t n, unsigned count) {
    for (unsigned i = 0; i < count; ++i) {
        out.push_back(static_cast<std::uint8_t>(n >> (8 * i)));
    }
}
std::uint32_t crc(std::string_view s) {
    std::uint32_t v = 0xffffffff;
    for (unsigned char c : s) {
        v ^= c;
        for (int i = 0; i < 8; ++i) {
            v = (v >> 1) ^ ((v & 1) ? 0xedb88320 : 0);
        }
    }
    return ~v;
}
void zipProject(const std::filesystem::path& path, std::string_view json) {
    std::string name = "Project.mohoproj";
    const auto length = static_cast<std::uint32_t>(json.size());
    const auto names = static_cast<std::uint32_t>(name.size());
    Bytes out;
    le(out, 0x04034b50, 4);
    le(out, 20, 2);
    le(out, 0, 2);
    le(out, 0, 2);
    le(out, 0, 4);
    le(out, crc(json), 4);
    le(out, length, 4);
    le(out, length, 4);
    le(out, names, 2);
    le(out, 0, 2);
    out.insert(out.end(), name.begin(), name.end());
    out.insert(out.end(), json.begin(), json.end());
    auto directory = static_cast<std::uint32_t>(out.size());
    le(out, 0x02014b50, 4);
    le(out, 20, 2);
    le(out, 20, 2);
    le(out, 0, 2);
    le(out, 0, 2);
    le(out, 0, 4);
    le(out, crc(json), 4);
    le(out, length, 4);
    le(out, length, 4);
    le(out, names, 2);
    le(out, 0, 2);
    le(out, 0, 2);
    le(out, 0, 2);
    le(out, 0, 2);
    le(out, 0, 4);
    le(out, 0, 4);
    out.insert(out.end(), name.begin(), name.end());
    auto size = static_cast<std::uint32_t>(out.size()) - directory;
    le(out, 0x06054b50, 4);
    le(out, 0, 2);
    le(out, 0, 2);
    le(out, 1, 2);
    le(out, 1, 2);
    le(out, size, 4);
    le(out, directory, 4);
    le(out, 0, 2);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}
} // namespace

int testMohoImport(const std::filesystem::path& fixture) {
    namespace fs = std::filesystem;
    try {
        auto folder = fixture;
        folder += ".moho_fixture";
        fs::create_directories(folder / "Sprites");
        auto png = folder / "Sprites" / "part.png";
        std::ofstream(png, std::ios::binary)
            .put('x'); // Image loading is injected, no platform APIs.
        const std::string json = R"JSON({
 "mime_type":"application/x-vnd.lm_mohodoc",
 "project_data":{"width":200,"height":100,"start_frame":1,"end_frame":10,"fps":24},
 "actions_list":[{"name":"Blink","uuid":"blink","type":"smart_bone"},
                 {"name":"Blink 2","uuid":"blink2","type":"smart_bone"},
                 {"name":"Master","uuid":"master","type":"smart_bone"},
                 {"name":"Wave","uuid":"wave","type":"regular"}],
 "layers":[{"type":"BoneLayer","name":"Rig","skeleton":{"bones":[
   {"name":"Child","parent":1,"anim_pos":{"when":[0],"val":[{"x":0.2,"y":0}]},
    "anim_angle":{"when":[0],"val":[0],"actions":[{"uuid":"wave","pose":{"when":[0,10],"val":[0,1]}}]}},
   {"name":"Root","parent":-1,"anim_pos":{"when":[0],"val":[{"x":0,"y":0}]}},
   {"name":"Renamed controller","parent":-1,"bone_smartaction_uuid_c":"blink",
      "bone_smartaction_uuid_cc":"blink2","anim_angle":{"when":[0,1,10],"val":[0,0,1],
      "actions":[{"uuid":"blink","pose":{"when":[0,10],"val":[0,1]}},
                 {"uuid":"master","pose":{"when":[0,10],"val":[0,1]}}]}},
   {"name":"Master driver","parent":-1,"bone_smartaction_uuid_c":"master",
      "anim_angle":{"when":[0],"val":[0],"actions":[{"uuid":"master","pose":{"when":[0,10],"val":[0,1]}}]}}
 ]},"layers":[
    {"type":"GroupLayer","name":"Folder","transforms":{"translation":{"when":[0],"val":[{"x":0.1,"y":0}]}},
     "layers":[{"type":"ImageLayer","name":"Body","image_path":"old/path/part.png","parent_bone":0,
         "width":0.04,"height":0.04,
         "transforms":{"translation":{"when":[0],"val":[{"x":0.2,"y":0}],"actions":[
          {"uuid":"blink","pose":{"when":[0,10],"val":[{"x":0.2,"y":0},{"x":0.4,"y":0}]}}]}}}]},
    {"type":"SwitchLayer","name":"Eyes","switch_keys":{"when":[0],"val":["Open"],"actions":[
       {"uuid":"blink","pose":{"when":[0,5],"val":["Open","Closed"]}}]},
      "layers":[{"type":"ImageLayer","name":"Open","image_path":"Sprites/part.png","width":0.04,"height":0.04},
                {"type":"ImageLayer","name":"Closed","image_path":"Sprites/part.png","width":0.04,"height":0.04}]}
 ]}]
})JSON";
        auto project = folder / "test.moho";
        zipProject(project, json);
        unsigned loaded = 0;
        auto load = [&](const fs::path& path) {
            check(path.filename() == "part.png", "wrong PNG resolution");
            ++loaded;
            return mag::MohoImage{
                2, 2, {10, 20, 30, 255, 40, 50, 60, 0, 70, 80, 90, 128, 1, 2, 3, 255}};
        };
        auto imported = mag::importMoho(project, "gfx/test/atlas.png", load);
        check(loaded == 1 && imported.images == 1, "repeated PNG was not deduplicated");
        check(imported.project.clips.size() == 3, "main/action/default clip import failed");
        check(imported.smartActions == 3, "all declared smart actions must become dials");
        auto& clip = imported.project.clips.front();
        auto& a = clip.animation;
        check(a.bones.size() == 3 && a.bones[2].name == "Child" && a.bones[2].parent == 1,
              "forward bone parenting/topological order");
        check(a.sprites.size() == 3 && a.sprites[0].bone == 2 && a.sprites[0].name == "Body",
              "group flattening/binding");
        check(a.sprites[0].crop.x == a.sprites[1].crop.x &&
                  a.sprites[0].crop.y == a.sprites[1].crop.y,
              "duplicate crop");
        check(a.frames.size() == 10 && clip.smart[0].keys.at(9) > 0.99f,
              "driver keys were not converted");
        check(std::abs(a.frames[0].sprites[0].pose.x - 5.0f) < 0.01f, "folder/rest bone transform");
        auto posed = mag::constrainedFrame(a, 0, {}, clip.smart, 0, 1);
        check(posed.sprites.size() == 2 && posed.sprites[1].sprite == 2 &&
                  std::abs(posed.sprites[0].pose.x - 15.0f) < 0.01f,
              "dial transform and switch variant");
        check(clip.smart[1].name == "Blink 2" && clip.smart[1].effects.empty(),
              "empty counterclockwise action must remain editable");
        auto master = mag::constrainedFrame(a, 0, {}, clip.smart, 2, 1);
        check(master.sprites.size() == 2 && master.sprites[1].sprite == 2 &&
                  std::abs(master.sprites[0].pose.x - 15.0f) < 0.01f,
              "master must drive virtual child dials, including switches");
        mag::pruneSmart(clip);
        check(clip.smart.size() == 3, "empty dial lost while pruning");
        check(imported.project.clips[1].name == "Wave" &&
                  std::abs(imported.project.clips[1].animation.frames.back().bones[2].rotation +
                           1) < 0.01f,
              "regular action bone track");
        check(imported.project.clips.back().name == mag::defaultPoseName &&
                  imported.project.clips.back().animation.frames.size() == 1,
              "default pose");
        auto decoded = mag::decodeProject(mag::encodeProject(imported.project));
        check(decoded.clips[0].smart.size() == 3 && decoded.clips[0].smart[0].effects.size() == 3 &&
                  decoded.clips[0].smart[1].effects.empty(),
              "MAGX smart effect roundtrip");
        const auto c = a.sprites[0].crop;
        check(imported.atlas.pixels[(std::size_t(c.y) * imported.atlas.width + c.x) * 4 + 2] == 30,
              "atlas pixel copy");
        auto output = folder / "atlas.png";
        fs::remove(output);
        mag::writeMohoAtlas(output, imported.atlas);
        std::ifstream image(output, std::ios::binary);
        char signature[8]{};
        image.read(signature, 8);
        check(static_cast<unsigned char>(signature[0]) == 137 && signature[1] == 'P', "PNG output");
        image.close();
        bool rejected = false;
        try {
            mag::writeMohoAtlas(output, imported.atlas);
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "atlas overwrite was allowed");
        // Simple Moho end-of-bone target becomes an editable MAG foot pin.
        auto ikFile = folder / "ik.mohoproj";
        std::ofstream(ikFile) << R"JSON({"mime_type":"application/x-vnd.lm_mohodoc",
         "project_data":{"width":200,"height":100,"start_frame":1,"end_frame":2,"fps":24},
         "layers":[{"type":"BoneLayer","name":"Rig","skeleton":{"bones":[
           {"name":"Upper","parent":-1,"length":0.5},
           {"name":"Lower","parent":0,"length":0.5,"anim_pos":{"when":[0],"val":[{"x":0.5,"y":0}]},
             "target_bone":{"when":[0],"val":[3]}},
           {"name":"Foot","parent":1,"anim_pos":{"when":[0],"val":[{"x":0.5,"y":0}]}},
           {"name":"Target","parent":-1,"anim_pos":{"when":[0],"val":[{"x":0.5,"y":0.5}]}}
         ]},"layers":[{"type":"ImageLayer","name":"FootArt","parent_bone":2,
                       "image_path":"Sprites/part.png","width":0.04,"height":0.04}]}]})JSON";
        auto ik = mag::importMoho(ikFile, "gfx/test/atlas.png", load);
        auto& pinned = ik.project.clips.front();
        check(pinned.ik.size() == 1 && pinned.ik.contains(3), "Moho IK pin conversion");
        check(pinned.animation.bones.size() == 4 &&
                  std::none_of(pinned.animation.bones.begin(), pinned.animation.bones.end(),
                               [](auto& b) { return b.name == "Target"; }),
              "anchor must become pin, not physical bone");
        auto solved = mag::constrainedFrame(pinned.animation, 0, pinned.ik);
        auto target = mag::footTarget(pinned.animation, solved, 3);
        check(std::abs(target.x - 125) < 0.05f && std::abs(target.y - 25) < 0.05f,
              "Moho IK target geometry");
        auto tipFile = folder / "synthetic_tip.mohoproj";
        std::ofstream(tipFile) << R"JSON({"mime_type":"application/x-vnd.lm_mohodoc",
          "project_data":{"width":200,"height":100,"start_frame":1,"end_frame":3,"fps":24},
          "layers":[{"type":"BoneLayer","name":"Rig","skeleton":{"bones":[
           {"name":"Upper","parent":-1,"length":0.5},
           {"name":"Lower","parent":0,"length":0.5,
             "anim_pos":{"when":[0],"val":[{"x":0.5,"y":0}]},
             "target_bone":{"when":[0,2,3],"val":[2,2,-1]}},
           {"name":"Anchor","parent":-1,"length":0,
             "anim_pos":{"when":[0,1,2],"val":[{"x":0.5,"y":0.5},{"x":0.5,"y":0.5},{"x":0.6,"y":0.4}]}}
          ]},"layers":[{"type":"ImageLayer","name":"Art","parent_bone":1,
            "image_path":"Sprites/part.png","width":0.04,"height":0.04}]}]})JSON";
        auto synthesized = mag::importMoho(tipFile, "gfx/test/atlas.png", load);
        const auto& sc = synthesized.project.clips[0];
        check(sc.animation.bones.size() == 4 && sc.animation.bones.back().name == "Lower IK tip" &&
                  sc.ik.size() == 1 && sc.ik.at(3).at(0).has_value() &&
                  !sc.ik.at(3).at(2).has_value(),
              "synthesized tip or target release failed");
        for (unsigned f = 0; f < 2; ++f) {
            auto world = mag::constrainedFrame(sc.animation, f, sc.ik);
            auto p = mag::footTarget(sc.animation, world, 3);
            check(std::abs(p.x - (f ? 130 : 125)) < 0.05f && std::abs(p.y - (f ? 30 : 25)) < 0.05f,
                  "animated anchor coordinates were not preserved");
        }
        mag::SmartControl squash;
        squash.name = "Nonuniform squash";
        mag::SmartEffect stretch;
        stretch.bone = true;
        stretch.target = "Upper";
        stretch.delta.scaleX = 1.3f;
        stretch.delta.scaleY = 0.8f;
        squash.effects = {stretch};
        auto scaled = mag::constrainedFrame(sc.animation, 0, sc.ik, {squash}, 0, 1);
        auto scaledTip = mag::footTarget(sc.animation, scaled, 3);
        check(std::abs(scaledTip.x - 125) < 0.05f && std::abs(scaledTip.y - 25) < 0.05f,
              "nonuniform smart-bone scale broke an imported pin");
        auto singleFile = folder / "single.mohoproj";
        std::ofstream(singleFile) << R"JSON({"mime_type":"application/x-vnd.lm_mohodoc",
          "project_data":{"width":200,"height":100,"start_frame":1,"end_frame":2,"fps":24},
          "layers":[{"type":"BoneLayer","name":"Rig","skeleton":{"bones":[
           {"name":"Tail","parent":-1,"length":0.5,"target_bone":{"when":[0],"val":[1]}},
           {"name":"Anchor","parent":-1,"length":0,
             "anim_pos":{"when":[0],"val":[{"x":0,"y":0.5}]}}
          ]},"layers":[{"type":"ImageLayer","name":"Art","parent_bone":0,
            "image_path":"Sprites/part.png","width":0.04,"height":0.04}]}]})JSON";
        auto one = mag::importMoho(singleFile, "gfx/test/atlas.png", load);
        const auto& single = one.project.clips[0];
        check(single.animation.bones.size() == 3 && single.ik.contains(2) &&
                  single.animation.bones.back().name.ends_with(" [Single IK]"),
              "one-link root bone must receive independent IK");
        auto singlePose = mag::constrainedFrame(single.animation, 0, single.ik);
        auto singleTarget = mag::footTarget(single.animation, singlePose, 2);
        check(std::abs(singleTarget.x - 100) < 0.05f && std::abs(singleTarget.y - 25) < 0.05f &&
                  singlePose.bones[0].rotation == single.animation.frames[0].bones[0].rotation,
              "one-link IK changed rig root or missed anchor");
        auto oneReload = mag::decodeProject(mag::encodeProject(one.project));
        check(oneReload.clips[0].ik.contains(2), "single IK did not roundtrip");
        auto lockFile = folder / "lock.mohoproj";
        std::ofstream(lockFile) << R"JSON({"mime_type":"application/x-vnd.lm_mohodoc",
          "project_data":{"width":200,"height":100,"start_frame":1,"end_frame":3,"fps":24},
          "layers":[{"type":"BoneLayer","name":"Rig","skeleton":{"bones":[
           {"name":"Upper","parent":-1,"length":0.5,"anim_angle":{"when":[0,1,2],"val":[0,0,0.4]}},
           {"name":"Lower","parent":0,"length":0.5,
             "anim_pos":{"when":[0],"val":[{"x":0.5,"y":0}]},
             "ik_lock":{"when":[0,1,3],"val":[false,true,false]}}
          ]},"layers":[{"type":"ImageLayer","name":"Art","parent_bone":1,
            "image_path":"Sprites/part.png","width":0.04,"height":0.04}]}]})JSON";
        auto locked = mag::importMoho(lockFile, "gfx/test/atlas.png", load);
        auto& lc = locked.project.clips[0];
        check(lc.ik.contains(3) && lc.ik.at(3).at(0).has_value() && lc.ik.at(3).at(1).has_value() &&
                  !lc.ik.at(3).at(2).has_value(),
              "IK lock/release was lost");
        auto lockPose = mag::constrainedFrame(lc.animation, 1, lc.ik);
        auto lockPoint = mag::footTarget(lc.animation, lockPose, 3);
        check(std::abs(lockPoint.x - 150) < 0.05f && std::abs(lockPoint.y - 50) < 0.05f,
              "IK lock did not hold sampled endpoint");
        fs::remove(png);
        rejected = false;
        try {
            mag::importMoho(project, "gfx/test/atlas.png", load);
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "missing PNG was accepted");
        std::ofstream(png, std::ios::binary).put('x');
        // Corrupt the ZIP project body while leaving the central CRC unchanged.
        std::fstream broken(project, std::ios::in | std::ios::out | std::ios::binary);
        broken.seekp(50);
        broken.put('!');
        broken.close();
        rejected = false;
        try {
            mag::importMoho(project, "gfx/test/atlas.png", load);
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "corrupt Moho ZIP was accepted");
        fs::remove_all(folder);
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Moho import: " << ex.what() << "\n";
        return 1;
    }
}
