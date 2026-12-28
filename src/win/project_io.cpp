#include "editor_internal.hpp"
#include "mag/ma_export.hpp"
#include "mag/moho_import.hpp"
#include "mag/msm_import.hpp"
#include <sstream>

namespace magwin {
void activateClip(std::uint32_t index, bool keepWorkspace, bool promptMissing) {
    invalidateSpringPreview();
    pausePlayback();
    clearSmartPreview();
    // Reference audio is session-wide; switching clips must not decode it again.
    auto savedAtlasZoom = atlasZoom, savedRigZoom = rigZoom;
    auto savedFrame = frameIndex, savedScroll = dopeScroll, savedStart = dopeStart,
         savedSpan = dopeSpan;
    auto savedBoneMode = boneMode, savedPlaceMode = placeMode, savedIK = ikMode,
         savedRename = renameBone;
    const bool savedTimelineContext = timelineContext;
    auto selectedBone = boneIndex >= 0 && boneIndex < static_cast<int>(model.bones.size())
                            ? model.bones[boneIndex].name
                            : std::string{};
    // If undo removes the active chain tip, continue from its nearest surviving ancestor.
    std::vector<std::string> placementAncestors;
    if (keepWorkspace && savedBoneMode && !placementParent.empty()) {
        auto it = std::find_if(model.bones.begin(), model.bones.end(),
                               [&](const auto& b) { return b.name == placementParent; });
        if (it != model.bones.end()) {
            auto parent = static_cast<std::uint32_t>(it - model.bones.begin());
            while (parent != mag::noBone && parent < model.bones.size() &&
                   placementAncestors.size() < model.bones.size()) {
                placementAncestors.push_back(model.bones[parent].name);
                parent = model.bones[parent].parent;
            }
        }
    }
    auto selectedSprite = spriteIndex >= 0 && spriteIndex < static_cast<int>(model.sprites.size())
                              ? model.sprites[spriteIndex].name
                              : std::string{};
    auto selectedAtlas = atlasIndex >= 0 && atlasIndex < static_cast<int>(model.atlases.size())
                             ? model.atlases[atlasIndex].path
                             : std::string{};
    project.active = index;
    auto& clip = project.clips.at(index);
    bool reuseSheets = model.atlases.size() == clip.animation.atlases.size() &&
                       sheets.size() == model.atlases.size();
    if (reuseSheets) {
        for (std::size_t i = 0; i < model.atlases.size(); ++i) {
            const auto& a = model.atlases[i];
            const auto& b = clip.animation.atlases[i];
            if (a.path != b.path || a.width != b.width || a.height != b.height ||
                !sheets[i].bitmap) {
                reuseSheets = false;
                break;
            }
        }
    }
    model = clip.animation;
    bpm = clip.bpm;
    ikTracks = clip.ik;
    meshes = clip.meshes;
    follows = clip.follows;
    meshDrag = meshVertex = -1;
    captureKeys();
    auto normalize = [](mag::KeyTrack& keys) {
        for (const auto& [frame, pose] : keys) {
            // Only default missing metadata. Imported custom Bezier/linear
            // segments and IK holds are authored curves, not missing defaults.
            if (!keys.curves.contains(frame)) {
                keys.curves[frame] = {mag::Ease::SmoothBezier};
            }
        }
    };
    for (std::uint32_t i = 0; i < boneKeys.size(); ++i) {
        normalize(boneKeys[i]);
        mag::bakeTrack(model, {true, i}, boneKeys[i]);
    }
    for (std::uint32_t i = 0; i < spriteKeys.size(); ++i) {
        normalize(spriteKeys[i]);
        mag::bakeTrack(model, {false, i}, spriteKeys[i]);
    }
    for (auto& [tip, keys] : ikTracks) {
        normalize(keys);
    }
    for (const auto& f : follows) {
        for (std::uint32_t i = 0; i < model.sprites.size(); ++i) {
            if (model.sprites[i].name == f.sprite) {
                mag::bakeTrack(model, {false, i}, spriteKeys[i]);
            }
        }
    }
    if (!ikTracks.empty()) {
        for (std::uint32_t i = 0; i < boneKeys.size(); ++i) {
            mag::bakeTrack(model, {true, i}, boneKeys[i]);
        }
    }
    dopeScroll = 0;
    dopeStart = dopeSpan = 0;
    timelineContext = false;
    dopeFirstRow = dopeLastRow = -1;
    renameBone = false;
    ikMode = false;
    boneMode = false;
    placeMode = false;
    atlasIndex = model.atlases.empty() ? -1 : 0;
    spriteIndex = boneIndex = -1;
    frameIndex = 0;
    recropMode = false;
    atlasZoom = {};
    rigZoom = {};
    if (keepWorkspace) {
        timelineContext = savedTimelineContext;
        atlasZoom = savedAtlasZoom;
        rigZoom = savedRigZoom;
        frameIndex = std::clamp(savedFrame, 0, static_cast<int>(model.frames.size()) - 1);
        dopeScroll = savedScroll;
        dopeStart = savedStart;
        dopeSpan = savedSpan;
        boneMode = savedBoneMode;
        placeMode = savedPlaceMode;
        ikMode = savedIK;
        renameBone = savedRename;
        for (int i = 0; i < static_cast<int>(model.bones.size()); ++i) {
            if (model.bones[i].name == selectedBone) {
                boneIndex = i;
            }
        }
        if (savedBoneMode && !placementAncestors.empty()) {
            placementParent.clear();
            for (const auto& name : placementAncestors) {
                auto it = std::find_if(model.bones.begin(), model.bones.end(),
                                       [&](const auto& b) { return b.name == name; });
                if (it != model.bones.end()) {
                    placementParent = name;
                    if (boneIndex < 0) {
                        boneIndex = static_cast<int>(it - model.bones.begin());
                        renameBone = true;
                    }
                    break;
                }
            }
        }
        for (int i = 0; i < static_cast<int>(model.sprites.size()); ++i) {
            if (model.sprites[i].name == selectedSprite) {
                spriteIndex = i;
            }
        }
        for (int i = 0; i < static_cast<int>(model.atlases.size()); ++i) {
            if (model.atlases[i].path == selectedAtlas) {
                atlasIndex = i;
            }
        }
    } else {
        placementParent.clear();
    }
    refreshClips();
    refreshLists();
    refreshSettings();
    if (!reuseSheets) {
        reloadSheets(promptMissing);
    }
    set(NameField, renameBone && boneIndex >= 0      ? wide(model.bones[boneIndex].name)
                   : !renameBone && spriteIndex >= 0 ? wide(model.sprites[spriteIndex].name)
                                                     : L"");
}
void switchClip(std::uint32_t index, bool promptMissing) {
    if (index == project.active || index >= project.clips.size()) {
        return;
    }
    project = savedProject();
    mag::syncSharedRig(project, project.active);
    activateClip(index, false, promptMissing);
}
void toggleDefaultPose() {
    static std::string previous;
    if (project.clips.at(project.active).name == mag::defaultPoseName) {
        auto it = std::find_if(project.clips.begin(), project.clips.end(),
                               [&](const auto& c) { return c.name == previous; });
        if (it == project.clips.end() || it->name == mag::defaultPoseName) {
            it = std::find_if(project.clips.begin(), project.clips.end(),
                              [](const auto& c) { return c.name != mag::defaultPoseName; });
        }
        if (it != project.clips.end()) {
            switchClip(static_cast<std::uint32_t>(it - project.clips.begin()), true);
        }
        return;
    }
    previous = project.clips.at(project.active).name;
    project = savedProject();
    if (mag::defaultPoseSource(project) == project.active ||
        project.clips[mag::defaultPoseSource(project)].name != mag::defaultPoseName) {
        remember();
        auto index = mag::ensureDefaultPose(project);
        activateClip(index);
        dirty = true;
    } else {
        switchClip(mag::defaultPoseSource(project), true);
    }
    status(L"Default pose: edit this one key without changing animation timing.");
}
void addClip(bool duplicate) {
    if (project.clips.size() >= 128) {
        throw std::runtime_error("Clip limit reached.");
    }
    remember();
    project = savedProject();
    mag::syncSharedRig(project, project.active);
    project.clips[project.active].sharedRig = true;
    // Older projects may have no rest clip. Reserve the last slot for the requested clip.
    if (project.clips.size() < 127) {
        mag::ensureDefaultPose(project);
    }
    auto c = project.clips[project.active];
    c.name = mag::uniqueClipName(
        project, duplicate && c.name != mag::defaultPoseName ? c.name + "_copy" : "clip");
    if (!duplicate) {
        auto pose = c.animation.frames.at(frameIndex);
        auto frames = std::max(2u, c.animation.fps * 2);
        if (std::uint64_t(frames) *
                (4 + 24 * c.animation.bones.size() + 28 * c.animation.sprites.size()) >
            mag::maxPayload / 2) {
            frames = 1;
        }
        for (auto& [n, k] : c.animation.tints) {
            k = {{0, mag::tintAt(c.animation, n, frameIndex)}};
        }
        c.animation.frames.assign(frames, pose);
        c.animation.boneKeys.clear();
        c.animation.spriteKeys.clear();
        c.animation.creationdate = 0;
        mag::initialize(c.animation);
        // A new clip starts from the current pose, including active IK targets.
        // Do not inherit their timeline: sample each anchor at the source playhead.
        for (auto it = c.ik.begin(); it != c.ik.end();) {
            auto target = sampledFoot(it->second, frameIndex);
            if (!target) {
                it = c.ik.erase(it);
            } else {
                it->second = mag::KeyTrack{{0, *target}};
                it->second.curves[0] = {mag::Ease::SmoothBezier};
                ++it;
            }
        }
        // Keep the sampled mesh deformation, not out-of-range source keys.
        for (auto& mesh : c.meshes) {
            mesh = mag::sampleMesh(mesh, frameIndex);
            mesh.deformationKeys.clear();
        }
        for (auto& control : c.smart) {
            const float value = mag::smartValue(control, frameIndex);
            control.keys = {{0, value}};
        }
    }
    project.clips.push_back(std::move(c));
    activateClip(static_cast<std::uint32_t>(project.clips.size() - 1));
    dirty = true;
    status(duplicate ? L"Clip duplicated." : L"Clip created.");
}
void renameClip() {
    auto name = utf8(textOf(ClipName));
    if (name == mag::defaultPoseName ||
        project.clips[project.active].name == mag::defaultPoseName) {
        throw std::runtime_error("Default pose cannot be renamed.");
    }
    if (name.empty() || name.size() > 1024) {
        throw std::runtime_error("Enter a valid clip name.");
    }
    if (name == project.clips[project.active].name) {
        return;
    }
    for (const auto& c : project.clips) {
        if (c.name == name) {
            throw std::runtime_error("Clip name already exists.");
        }
    }
    for (unsigned char c : name) {
        if (c < 32 || c == 127) {
            throw std::runtime_error("Invalid clip name.");
        }
    }
    remember();
    project.clips[project.active].name = name;
    dirty = true;
    refreshClips();
    refreshHistory();
}
void removeClip() {
    if (project.clips.at(project.active).name == mag::defaultPoseName ||
        std::count_if(project.clips.begin(), project.clips.end(),
                      [](const auto& c) { return c.name != mag::defaultPoseName; }) < 2) {
        return;
    }
    if (MessageBoxW(mainWindow, L"Delete the selected clip?", L"Remove clip",
                    MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return;
    }
    remember();
    project = savedProject();
    auto index = project.active;
    project.clips.erase(project.clips.begin() + index);
    activateClip(std::min(index, static_cast<std::uint32_t>(project.clips.size() - 1)));
    dirty = true;
}
void appendClips() {
    wchar_t path[32768]{};
    if (!pick(path, L"MonsterAnimatorG (*.bin)\0*.bin\0\0", L"bin", false)) {
        return;
    }
    auto incoming = mag::importProject(path);
    std::erase_if(incoming.clips, [](const auto& c) { return c.name == mag::defaultPoseName; });
    if (incoming.clips.empty()) {
        return;
    }
    incoming.active = 0;
    const auto removed = repairImportedKeys(incoming);
    if (project.clips.size() + incoming.clips.size() > 128) {
        throw std::runtime_error("Too many clips.");
    }
    auto combined = savedProject();
    auto first = static_cast<std::uint32_t>(combined.clips.size());
    for (auto& clip : incoming.clips) {
        clip.name = mag::uniqueClipName(combined, clip.name);
        clip.sharedRig = false;
        combined.clips.push_back(std::move(clip));
    }
    combined.active = first;
    // Existing runtime paths keep their current source mapping.
    for (const auto& [name, source] : incoming.textureSources) {
        bool existing = false;
        for (std::size_t j = 0; j < first && !existing; ++j) {
            for (const auto& atlas : combined.clips[j].animation.atlases) {
                if (atlas.path == name) {
                    existing = true;
                    break;
                }
            }
        }
        if (!existing) {
            combined.textureSources.try_emplace(name, source);
        }
    }
    mag::encodeProject(combined);
    remember();
    auto folder = fs::absolute(fs::path(path)).parent_path();
    for (std::size_t i = first; i < combined.clips.size(); ++i) {
        for (const auto& atlas : combined.clips[i].animation.atlases) {
            bool already = false;
            for (std::size_t j = 0; j < first && !already; ++j) {
                for (const auto& existing : combined.clips[j].animation.atlases) {
                    if (existing.path == atlas.path) {
                        already = true;
                        break;
                    }
                }
            }
            if (!already) {
                fs::path local;
                if (auto it = combined.textureSources.find(atlas.path);
                    it != combined.textureSources.end()) {
                    local = embeddedTexture(it->second);
                }
                if (local.empty()) {
                    local = findTextureNear(folder, atlas.path);
                }
                if (!local.empty()) {
                    rememberTexture(atlas.path, local);
                }
            }
        }
    }
    project = std::move(combined);
    activateClip(first, false, true);
    dirty = true;
    status(L"Clips imported. Removed " + std::to_wstring(removed) + L" keys.");
}
void openProjectPath(const fs::path& path) {
    auto ext = path.extension().wstring();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](wchar_t c) { return wchar_t(std::towlower(c)); });
    if (ext == L".moho" || ext == L".mohoproj") {
        openMohoPath(path);
        return;
    }
    if (mag::isMsmBin(path)) {
        openMsmPath(path);
        return;
    }
    if (!discard()) {
        return;
    }
    auto next = mag::importProject(path);
    const auto removed = repairImportedKeys(next);
    const auto absolutePath = fs::absolute(path).lexically_normal();
    clearHistory();
    closeAudio();
    audioPath.clear();
    wave = {};
    localTextures.clear();
    projectDirectory = absolutePath.parent_path();
    sheets.clear();
    project = std::move(next);
    dirty = removed != 0;
    activateClip(project.active, false, true);
    currentBinPath = absolutePath;
    addRecent(currentBinPath);
    if (removed) {
        status(L"BIN repaired. Save to keep changes.");
    }
}
void importBin() {
    wchar_t path[32768]{};
    if (!pick(path,
              L"Animation projects "
              L"(*.bin;*.moho;*.mohoproj)\0*.bin;*.moho;*.mohoproj\0MAG / My Singing Monsters "
              L"(*.bin)\0*.bin\0Moho (*.moho;*.mohoproj)\0*.moho;*.mohoproj\0\0",
              L"bin", false)) {
        return;
    }
    openProjectPath(path);
}
namespace {
fs::path lastMsmTemplate;
mag::MsmOptions lastMsmOptions;
fs::path defaultMsmData() {
    return LR"(C:\Program Files (x86)\Steam\steamapps\common\My Singing Monsters\data)";
}
} // namespace
void importMsm() {
    wchar_t path[32768]{};
    auto folder = defaultMsmData() / L"xml_bin";
    std::error_code ec;
    if (fs::is_directory(folder, ec)) {
        auto suggested = (folder / L"*.bin").wstring();
        if (suggested.size() < 32768) {
            std::copy(suggested.begin(), suggested.end(), path);
        }
    }
    if (pick(path, L"My Singing Monsters BIN (*.bin)\0*.bin\0\0", L"bin", false)) {
        openMsmPath(path);
    }
}
void openMsmPath(const fs::path& path, bool interactive) {
    if (!discard()) {
        return;
    }
    mag::MsmOptions options;
    options.dataRoot = defaultMsmData();
    mag::MsmImport imported;
    std::map<fs::path, std::pair<unsigned, unsigned>> sizes;
    auto input = fs::absolute(path).lexically_normal();
    status(L"Reading MSM animation clips and locating atlas...");
    for (;;) {
        try {
            imported = mag::importMsm(input, options, [&](const fs::path& file) {
                auto it = sizes.find(file);
                if (it != sizes.end()) {
                    return it->second;
                }
                auto sheet = readSheet(file);
                auto size = std::pair<unsigned, unsigned>{sheet.bitmap->GetWidth(),
                                                          sheet.bitmap->GetHeight()};
                sizes.emplace(file, size);
                return size;
            });
            break;
        } catch (const mag::MsmAssetError& e) {
            if (!interactive) {
                throw;
            }
            auto message =
                wide(e.what()) + L"\n\nSelect the matching " +
                (e.kind == mag::MsmAssetKind::Xml ? L"XML resource" : L"AVIF or PNG spritesheet") +
                L" manually? The original project will remain unchanged if you cancel.";
            if (MessageBoxW(mainWindow, message.c_str(), L"Locate MSM asset",
                            MB_OKCANCEL | MB_ICONWARNING) != IDOK) {
                status(L"MSM import canceled.");
                return;
            }
            wchar_t selected[32768]{};
            const bool xml = e.kind == mag::MsmAssetKind::Xml;
            if (!pick(selected,
                      xml ? L"XML resource (*.xml)\0*.xml\0\0"
                          : L"Spritesheet (*.avif;*.png)\0*.avif;*.png\0\0",
                      xml ? L"xml" : L"png", false)) {
                status(L"MSM import canceled.");
                return;
            }
            (xml ? options.xmlOverrides : options.textureOverrides)[e.reference] =
                fs::path(selected);
        }
    }
    std::wstring report = L"Imported " + std::to_wstring(imported.clips) + L" named clips, " +
                          std::to_wstring(imported.layers) +
                          L" layer instances and an editable default pose.\n"
                          L"Recovered source parent links and pivots at 60 FPS.\n" +
                          std::to_wstring(imported.sampledKeys) + L" sampled transform keys → " +
                          std::to_wstring(imported.editableKeys) + L" editable transform keys.\n" +
                          std::to_wstring(imported.sharedDials) +
                          L" shared variant dial groups across clips (" +
                          std::to_wstring(imported.dials) + L" dial instances).\n" +
                          std::to_wstring(imported.ikTracks) +
                          L" inferred IK pin tracks (including Default pose).\n\n";
    for (const auto& warning : imported.warnings) {
        report += L"- " + wide(warning) + L"\n";
    }
    report += L"\nSave BIN creates an editable MAG project. Export My Singing Monsters BIN creates "
              L"a separate native BIN using the original as a template.\n\nContinue?";
    if (interactive && MessageBoxW(mainWindow, report.c_str(), L"MSM import report",
                                   MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) {
        status(L"MSM import canceled.");
        return;
    }
    clearHistory();
    closeAudio();
    audioPath.clear();
    wave = {};
    localTextures.clear();
    lastRecovery.clear();
    sheets.clear();
    projectDirectory = input.parent_path();
    currentBinPath.clear();
    project = std::move(imported.project);
    lastMsmTemplate = input;
    lastMsmOptions = options;
    // Remember only in this project; opening a game file must not rewrite the game directory.
    for (const auto& [runtime, file] : project.textureSources) {
        localTextures[runtime] = fs::path(wide(file));
    }
    activateClip(project.active, false, true);
    dirty = true;
    refreshHistory();
    repaint();
    status(L"MSM BIN imported. Save BIN as a new MAG project.");
}
void exportMsmBin() {
    wchar_t original[32768]{}, output[32768]{};
    if (!lastMsmTemplate.empty()) {
        const auto name = lastMsmTemplate.wstring();
        if (name.size() < 32768) {
            std::copy(name.begin(), name.end(), original);
        }
    }
    if (MessageBoxW(mainWindow,
                    L"Select the original MSM BIN as a template. Only existing clips and layer "
                    L"geometry are supported. "
                    L"The default pose is editor-only. Export writes a new BIN; test it on a "
                    L"backup before using it in-game.",
                    L"Export My Singing Monsters BIN", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK ||
        !pick(original, L"Original MSM BIN (*.bin)\0*.bin\0\0", L"bin", false)) {
        return;
    }
    auto input = fs::absolute(fs::path(original)).lexically_normal();
    auto options = lastMsmTemplate == input ? lastMsmOptions : mag::MsmOptions{};
    options.dataRoot = defaultMsmData();
    auto copy = savedProject();
    for (const auto& [path, file] : copy.textureSources) {
        options.textureOverrides[path] = fs::path(wide(file));
    }
    std::vector<std::uint8_t> bytes;
    std::map<fs::path, std::pair<unsigned, unsigned>> sizes;
    status(L"Preparing native MSM BIN...");
    for (;;) {
        try {
            bytes = mag::exportMsm(input, copy, options, [&](const fs::path& file) {
                if (auto it = sizes.find(file); it != sizes.end()) {
                    return it->second;
                }
                auto sheet = readSheet(file);
                return sizes[file] = {sheet.bitmap->GetWidth(), sheet.bitmap->GetHeight()};
            });
            break;
        } catch (const mag::MsmAssetError& e) {
            if (MessageBoxW(mainWindow,
                            (wide(e.what()) + L"\n\nLocate the original source asset?").c_str(),
                            L"Locate MSM asset", MB_OKCANCEL | MB_ICONWARNING) != IDOK) {
                status(L"MSM export canceled.");
                return;
            }
            wchar_t selected[32768]{};
            const bool xml = e.kind == mag::MsmAssetKind::Xml;
            if (!pick(selected,
                      xml ? L"XML resource (*.xml)\0*.xml\0\0"
                          : L"Spritesheet (*.avif;*.png)\0*.avif;*.png\0\0",
                      xml ? L"xml" : L"png", false)) {
                status(L"MSM export canceled.");
                return;
            }
            (xml ? options.xmlOverrides : options.textureOverrides)[e.reference] =
                fs::path(selected);
        }
    }
    auto suggested = (input.stem().wstring() + L"_edited.bin");
    if (suggested.size() < 32768) {
        std::copy(suggested.begin(), suggested.end(), output);
    }
    if (!pick(output, L"Native MSM BIN (*.bin)\0*.bin\0\0", L"bin", true)) {
        status(L"MSM export canceled.");
        return;
    }
    auto target = fs::absolute(fs::path(output)).lexically_normal();
    std::error_code ec;
    if (fs::equivalent(input, target, ec) || _wcsicmp(input.c_str(), target.c_str()) == 0) {
        throw std::runtime_error("Choose a different output file to protect the original MSM BIN.");
    }
    // CREATE_NEW avoids overwriting any original game files, including other BINs.
    auto handle = CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("Could not create output BIN. Choose a new filename.");
    }
    DWORD written = 0;
    const auto success =
        WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    CloseHandle(handle);
    if (!success || written != bytes.size()) {
        DeleteFileW(target.c_str());
        throw std::runtime_error("Could not finish writing native MSM BIN.");
    }
    status(L"Native MSM BIN exported. Original game files unchanged.");
}
void importMoho() {
    wchar_t path[32768]{};
    if (pick(path, L"Moho project (*.moho;*.mohoproj)\0*.moho;*.mohoproj\0\0", L"moho", false)) {
        openMohoPath(path);
    }
}
void openMohoPath(const fs::path& path, bool interactive) {
    if (!discard()) {
        return;
    }
    auto input = fs::absolute(path).lexically_normal();
    const auto stem = input.stem().wstring() + L"_MAG_atlas";
    auto atlas = input.parent_path() / (stem + L".png");
    for (unsigned i = 2; fs::exists(atlas); ++i) {
        if (i > 10000) {
            throw std::runtime_error("Too many imported atlas files in this folder.");
        }
        atlas = input.parent_path() / (stem + L"_" + std::to_wstring(i) + L".png");
    }
    const auto runtime = texturePath(atlas);
    status(L"Converting Moho project and packing sprites...");
    auto imported = mag::importMoho(input, runtime, [](const fs::path& source) {
        auto sheet = readSheet(source);
        return mag::MohoImage{sheet.bitmap->GetWidth(), sheet.bitmap->GetHeight(),
                              std::move(sheet.pixels)};
    });
    std::wstring report = L"Converted " + std::to_wstring(imported.images) +
                          L" unique PNGs into one " + std::to_wstring(imported.atlas.width) +
                          L" x " + std::to_wstring(imported.atlas.height) + L" atlas. Imported " +
                          std::to_wstring(imported.smartActions) + L" editable dials.";
    const auto& main = imported.project.clips.front();
    const auto empty = std::count_if(main.smart.begin(), main.smart.end(),
                                     [](const auto& dial) { return dial.effects.empty(); });
    report += L"\n" + std::to_wstring(empty) + L" dials have no supported effects. " +
              std::to_wstring(main.ik.size()) + L" IK pin tracks in Main.\n\n";
    for (const auto& warning : imported.warnings) {
        report += L"- " + wide(warning) + L"\n";
    }
    report += L"\nThe original Moho file and PNGs will not be changed. The packed atlas will be "
              L"saved beside the Moho file. Save BIN after opening.\n\nContinue?";
    if (interactive && MessageBoxW(mainWindow, report.c_str(), L"Moho import report",
                                   MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) {
        status(L"Moho import canceled.");
        return;
    }
    // Do not replace the active workspace until the conversion and PNG write have succeeded.
    mag::writeMohoAtlas(atlas, imported.atlas);
    auto packed = readSheet(atlas);
    imported.project.textureSources[runtime] = utf8(atlas.wstring());
    clearHistory();
    closeAudio();
    audioPath.clear();
    wave = {};
    localTextures.clear();
    lastRecovery.clear();
    sheets.clear();
    projectDirectory = input.parent_path();
    currentBinPath.clear();
    project = std::move(imported.project);
    rememberTexture(runtime, atlas);
    // Preload the generated PNG so activation does not need to prompt for its source.
    model = project.clips[project.active].animation;
    sheets.push_back(std::move(packed));
    activateClip(project.active);
    dirty = true;
    refreshHistory();
    repaint();
    status(L"Moho project imported. Save BIN to keep the converted rig.");
}
std::uint32_t number(int id, std::uint32_t limit) {
    BOOL ok = FALSE;
    const auto n = GetDlgItemInt(mainWindow, id, &ok, FALSE);
    if (!ok || n < 1 || n > limit) {
        throw std::runtime_error("Invalid frame count, FPS, or canvas size.");
    }
    return n;
}
void applyStageSize() {
    auto w = number(CanvasW, 8192), h = number(CanvasH, 8192);
    if (w == model.width && h == model.height) {
        return;
    }
    remember();
    model.width = w;
    model.height = h;
    rigZoom = {};
    dirty = true;
    set(CanvasW, std::to_wstring(w));
    set(CanvasH, std::to_wstring(h));
    repaint();
    status(L"Stage: " + std::to_wstring(w) + L" x " + std::to_wstring(h));
}
void applySettings() {
    const auto count = number(FrameCount, 100000), fps = number(FPS, 240);
    if (project.clips.at(project.active).name == mag::defaultPoseName && count != 1) {
        refreshSettings();
        throw std::runtime_error("Default pose has exactly one frame.");
    }
    if (std::uint64_t(count) * (4 + 24 * model.bones.size() + 28 * model.sprites.size()) >
        mag::maxPayload / 2) {
        throw std::runtime_error("Timeline is too large.");
    }
    if (count < model.frames.size() &&
        MessageBoxW(mainWindow, L"Remove frames at the end of the timeline?", L"Timeline",
                    MB_YESNO | MB_ICONQUESTION) != IDYES) {
        refreshSettings();
        return;
    }
    remember();
    if (count < model.frames.size()) {
        auto truncate = [&](mag::Target target) {
            mag::trimTrack(model, target, track(target), count);
        };
        for (std::uint32_t i = 0; i < model.bones.size(); ++i) {
            truncate({true, i});
        }
        for (std::uint32_t i = 0; i < model.sprites.size(); ++i) {
            truncate({false, i});
        }
    }
    for (auto it = ikTracks.begin(); it != ikTracks.end();) {
        auto& keys = it->second;
        mag::trimIKTrack(keys, count);
        if (keys.empty()) {
            it = ikTracks.erase(it);
        } else {
            ++it;
        }
    }
    for (auto& mesh : meshes) {
        mesh.deformationKeys.erase(mesh.deformationKeys.lower_bound(count),
                                   mesh.deformationKeys.end());
    }
    for (auto& control : smartControls()) {
        control.keys.erase(control.keys.lower_bound(count), control.keys.end());
        if (control.keys.empty()) {
            control.keys[0] = mag::smartNeutral(control);
        }
    }
    clearSmartPreview();
    auto last = model.frames.back();
    model.frames.resize(count, last);
    mag::trimFX(model);
    if (dopeSpan > 0) {
        dopeSpan = std::min(dopeSpan, static_cast<int>(count));
    }
    syncTimelineScroll();
    dopeFirstRow = dopeLastRow = -1;
    model.fps = fps;
    model.loop = IsDlgButtonChecked(mainWindow, Loop) == BST_CHECKED;
    dirty = true;
    refreshSettings();
    status(std::to_wstring(count) + L" frames at " + std::to_wstring(fps) + L" FPS.");
}
void extendTimeline() {
    if (project.clips.at(project.active).name == mag::defaultPoseName) {
        return;
    }
    const auto count = std::min<std::size_t>(100000, model.frames.size() + model.fps);
    if (count == model.frames.size()) {
        return;
    }
    if (std::uint64_t(count) * (4 + 24 * model.bones.size() + 28 * model.sprites.size()) >
        mag::maxPayload / 2) {
        throw std::runtime_error("Timeline is too large.");
    }
    remember();
    auto last = model.frames.back();
    model.frames.resize(count, last);
    mag::trimFX(model);
    if (dopeSpan < 0) {
        dopeSpan = 0;
    }
    frameIndex = static_cast<int>(count) - 1;
    dirty = true;
    enterPoseMode();
    refreshSettings();
    status(L"Added 1 second.");
}
void exportBin() {
    const auto count = number(FrameCount, 100000), fps = number(FPS, 240),
               w = number(CanvasW, 8192), h = number(CanvasH, 8192);
    if (count != model.frames.size() || fps != model.fps || w != model.width || h != model.height) {
        status(L"Apply settings first.");
        return;
    }
    model.loop = IsDlgButtonChecked(mainWindow, Loop) == BST_CHECKED;
    wchar_t path[32768]{};
    if (!pick(path, L"MonsterAnimatorG (*.bin)\0*.bin\0\0", L"bin", true)) {
        return;
    }
    auto saved = savedProject();
    mag::syncSharedRig(saved, saved.active);
    if (saved.clips[saved.active].name == mag::defaultPoseName) {
        auto it = std::find_if(saved.clips.begin(), saved.clips.end(),
                               [](const auto& c) { return c.name == "idle"; });
        if (it == saved.clips.end()) {
            it = std::find_if(saved.clips.begin(), saved.clips.end(),
                              [](const auto& c) { return c.name != mag::defaultPoseName; });
        }
        if (it != saved.clips.end()) {
            saved.active = static_cast<std::uint32_t>(it - saved.clips.begin());
        }
    }
    if (saved.clips.size() < 128) {
        mag::ensureDefaultPose(saved);
    }
    fs::path destination(path);
    auto temp = destination;
    temp += L".magtmp_" + std::to_wstring(GetCurrentProcessId());
    try {
        mag::exportProject(temp, saved);
        if (!MoveFileExW(temp.c_str(), destination.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw std::runtime_error(
                "Could not replace destination BIN. Existing file was retained.");
        }
    } catch (...) {
        std::error_code ec;
        fs::remove(temp, ec);
        throw;
    }
    currentBinPath = fs::absolute(destination).lexically_normal();
    projectDirectory = currentBinPath.parent_path();
    project.textureSources = saved.textureSources;
    if (project.clips.size() < saved.clips.size()) {
        project.clips.push_back(saved.clips.back());
    }
    refreshClips();
    addRecent(path);
    dirty = false;
    status(L"BIN exported.");
}

namespace {
struct MAOptions {
    std::vector<std::string> ids;
    bool bounds = true, scale = true;
    bool settingsOnly = false;
};
constexpr wchar_t maAssetKey[] = L"Software\\MonsterAnimatorG\\RobloxImageIds";

// Key by the actual PNG, not the atlas index or the clip name. Different projects
// can have identically named runtime atlases, so use their full source paths.
std::wstring maAssetName(const std::string& path) {
    fs::path source;
    try {
        source = resolveTexture(path);
    } catch (const std::exception&) {
        source = projectDirectory / fs::path(wide(path));
    }
    return fs::absolute(source).lexically_normal().wstring();
}
std::string rememberedMAId(const std::string& path) {
    const auto name = maAssetName(path);
    wchar_t value[128]{};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, maAssetKey, name.c_str(), RRF_RT_REG_SZ, nullptr, value,
                     &size) != ERROR_SUCCESS) {
        return {};
    }
    try {
        return mag::parseMAImageIds(utf8(value), 1).front();
    } catch (const std::exception&) {
        return {};
    }
}
std::wstring rememberedMAIds() {
    std::wstring result;
    for (std::size_t i = 0; i < model.atlases.size(); ++i) {
        if (i) {
            result += L", ";
        }
        result += wide(rememberedMAId(model.atlases[i].path));
    }
    return result;
}
bool rememberMAIds(const std::vector<std::string>& ids) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, maAssetKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key,
                        nullptr) != ERROR_SUCCESS) {
        return false;
    }
    bool ok = true;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto name = maAssetName(model.atlases[i].path);
        if (ids[i].empty()) {
            const auto result = RegDeleteValueW(key, name.c_str());
            ok = ok && (result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND);
        } else {
            const auto value = wide(ids[i]);
            const auto result = RegSetValueExW(
                key, name.c_str(), 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
            ok = ok && result == ERROR_SUCCESS;
        }
    }
    RegCloseKey(key);
    return ok;
}
std::vector<std::string> parseMASettings(const std::string& value) {
    std::vector<std::string> ids;
    std::string_view rest(value);
    while (true) {
        const auto comma = rest.find(',');
        const auto item = rest.substr(0, comma);
        if (item.find_first_not_of(" \t\r\n") == item.npos) {
            ids.emplace_back();
        } else {
            ids.push_back(mag::parseMAImageIds(item, 1).front());
        }
        if (comma == rest.npos) {
            break;
        }
        rest.remove_prefix(comma + 1);
    }
    if (ids.size() != model.atlases.size()) {
        throw std::invalid_argument("Enter one ID or blank slot per texture, separated by commas.");
    }
    return ids;
}
constexpr int MAIds = 401, MABounds = 402, MAScale = 403, MAAtlasList = 404;
INT_PTR CALLBACK maDialog(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(w, DWLP_USER, lp);
        const auto* options = reinterpret_cast<const MAOptions*>(lp);
        SetWindowTextW(w, options->settingsOnly ? L"Roblox texture IDs" : L"Export to MA");
        auto control = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y,
                           int width, int height, int id, DWORD ex = 0) {
            RECT r{x, y, x + width, y + height};
            MapDialogRect(w, &r);
            auto child = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, r.left,
                                         r.top, r.right - r.left, r.bottom - r.top, w,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                         GetModuleHandleW(nullptr), nullptr);
            SendMessageW(child, WM_SETFONT,
                         reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
            return child;
        };
        control(L"STATIC", L"Roblox sprite asset IDs (one per atlas, comma-separated):", 0, 8, 7,
                286, 12, -1);
        const auto remembered = rememberedMAIds();
        auto input = control(L"EDIT", remembered.c_str(), WS_TABSTOP | ES_AUTOHSCROLL, 8, 22, 286,
                             15, MAIds, WS_EX_CLIENTEDGE);
        SendMessageW(input, EM_SETLIMITTEXT, 32767, 0);
        std::wstring atlasNames;
        for (std::size_t i = 0; i < model.atlases.size(); ++i) {
            const auto& atlas = model.atlases[i];
            atlasNames += std::to_wstring(i + 1) + L". " + wide(atlas.path) + L" (" +
                          std::to_wstring(atlas.width) + L"x" + std::to_wstring(atlas.height) +
                          L")\r\n";
        }
        control(L"EDIT", atlasNames.c_str(),
                ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, 8, 42, 286, 46,
                MAAtlasList, WS_EX_CLIENTEDGE);
        if (options->settingsOnly) {
            control(L"STATIC", L"IDs are shared by every clip using the same PNG.", 0, 8, 94, 286,
                    13, -1);
            control(L"STATIC", L"Leave an ID blank to clear it. Keep commas between textures.", 0,
                    8, 110, 286, 13, -1);
        } else {
            control(L"BUTTON", L"Enable MA bounding box (all BIN clips)",
                    WS_TABSTOP | BS_AUTOCHECKBOX, 8, 94, 286, 13, MABounds);
            control(L"BUTTON", L"Scale atlas crop coordinates to Roblox's 1024px limit",
                    WS_TABSTOP | BS_AUTOCHECKBOX, 8, 110, 286, 13, MAScale);
            CheckDlgButton(w, MABounds, BST_CHECKED);
            CheckDlgButton(w, MAScale, BST_CHECKED);
        }
        control(L"STATIC", L"Roblox IDs are saved locally for each spritesheet.", 0, 8, 128, 286,
                12, -1);
        control(L"BUTTON", options->settingsOnly ? L"Save IDs" : L"Copy JSON",
                WS_TABSTOP | BS_DEFPUSHBUTTON, 166, 146, 66, 16, IDOK);
        control(L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, 238, 146, 56, 16, IDCANCEL);
        SetFocus(input);
        return FALSE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK) {
        auto* options = reinterpret_cast<MAOptions*>(GetWindowLongPtrW(w, DWLP_USER));
        auto input = GetDlgItem(w, MAIds);
        std::wstring value(GetWindowTextLengthW(input) + 1, L'\0');
        value.resize(GetWindowTextW(input, value.data(), static_cast<int>(value.size())));
        try {
            options->ids = options->settingsOnly
                               ? parseMASettings(utf8(value))
                               : mag::parseMAImageIds(utf8(value), model.atlases.size());
            if (!options->settingsOnly) {
                options->bounds = IsDlgButtonChecked(w, MABounds) == BST_CHECKED;
                options->scale = IsDlgButtonChecked(w, MAScale) == BST_CHECKED;
            }
            EndDialog(w, IDOK);
        } catch (const std::exception& e) {
            MessageBoxW(w, wide(e.what()).c_str(), L"Invalid Roblox image ID",
                        MB_OK | MB_ICONWARNING);
            SetFocus(input);
        }
        return TRUE;
    }
    if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
        EndDialog(w, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}
bool showMAOptions(MAOptions& options) {
    struct alignas(4) Template {
        DLGTEMPLATE dialog;
        WORD menu = 0, windowClass = 0, title = 0;
    } t{};
    t.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
    t.dialog.cx = 302;
    t.dialog.cy = 171;
    const auto choice = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &t.dialog, mainWindow,
                                                maDialog, reinterpret_cast<LPARAM>(&options));
    if (choice == -1) {
        throw std::runtime_error("Could not open MA export settings.");
    }
    return choice == IDOK;
}
} // namespace

void editMAAssetIds() {
    if (model.atlases.empty()) {
        status(L"Import a spritesheet first.");
        return;
    }
    MAOptions options;
    options.settingsOnly = true;
    if (showMAOptions(options)) {
        status(rememberMAIds(options.ids) ? L"Roblox texture IDs saved."
                                          : L"Could not save all Roblox texture IDs.");
    }
}

void exportMA() {
    if (project.clips.at(project.active).name == mag::defaultPoseName) {
        throw std::runtime_error("Select an animation to export to MA.");
    }
    if (model.atlases.empty() || model.sprites.empty()) {
        throw std::runtime_error("Import a spritesheet and create artwork before exporting to MA.");
    }
    const auto count = number(FrameCount, 100000), fps = number(FPS, 240),
               w = number(CanvasW, 8192), h = number(CanvasH, 8192);
    if (count != model.frames.size() || fps != model.fps || w != model.width || h != model.height) {
        status(L"Apply settings first.");
        return;
    }
    if (utf8(textOf(ClipName)) != project.clips.at(project.active).name) {
        status(L"Apply clip name first.");
        return;
    }
    MAOptions options;
    if (!showMAOptions(options)) {
        return;
    }
    // Include current unsaved edits and synchronize linked rigs exactly as BIN save does.
    auto saved = savedProject();
    saved.clips.at(saved.active).smart = smartControls();
    mag::syncSharedRig(saved, saved.active);
    std::ostringstream output;
    const auto result = mag::writeMA(output, saved, options.ids, options.bounds, options.scale);
    if (!output) {
        throw std::runtime_error("Could not generate MA JSON.");
    }
    const auto json = wide(output.str());
    if (json.empty()) {
        throw std::runtime_error("Could not encode MA JSON for the clipboard.");
    }
    // Allocate and populate before opening the clipboard. Windows takes ownership
    // of the movable block only after SetClipboardData succeeds.
    const auto bytes = (json.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) {
        throw std::runtime_error("Not enough memory to copy MA JSON.");
    }
    auto data = GlobalLock(memory);
    if (!data) {
        GlobalFree(memory);
        throw std::runtime_error("Could not prepare MA clipboard data.");
    }
    std::memcpy(data, json.c_str(), bytes);
    GlobalUnlock(memory);
    if (!OpenClipboard(mainWindow)) {
        GlobalFree(memory);
        throw std::runtime_error("Clipboard is busy. Try Export to MA again.");
    }
    const bool copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
    CloseClipboard();
    if (!copied) {
        GlobalFree(memory);
        throw std::runtime_error("Could not copy MA JSON to the clipboard.");
    }
    status(rememberMAIds(options.ids) ? L"MA copied to clipboard. Roblox IDs saved."
                                      : L"MA copied, but Roblox IDs could not be saved.");
    std::wstring warning;
    if (result.ignoredMeshes) {
        warning += L"Mesh and rigid-split deformation was ignored; sprites use their ordinary "
                   L"transforms.\n";
    }
    if (result.approximatedShear) {
        warning +=
            L"Sheared transforms were approximated as rotated rectangles (Roblox MA limitation).\n";
    }
    if (!warning.empty()) {
        MessageBoxW(mainWindow, warning.c_str(), L"MA export limitations",
                    MB_OK | MB_ICONINFORMATION);
    }
}

void restoreHistory(bool redo) {
    auto& from = redo ? redoStack : undoStack;
    auto& to = redo ? undoStack : redoStack;
    if (from.empty()) {
        return;
    }
    auto restored = mag::decodeProject(from.back());
    pushHistory(to, snapshot());
    from.pop_back();
    if (savedProject().textureSources != restored.textureSources) {
        localTextures.clear();
        sheets.clear();
    }
    bool sameClip = project.active == restored.active && project.active < project.clips.size() &&
                    restored.active < restored.clips.size() &&
                    project.clips[project.active].name == restored.clips[restored.active].name;
    project = std::move(restored);
    activateClip(project.active, sameClip);
    dirty = true;
    status(redo ? L"Redone." : L"Undone.");
}

std::optional<mag::Target> selectedTarget() {
    if (renameBone) {
        if (boneIndex >= 0) {
            return mag::Target{true, static_cast<std::uint32_t>(boneIndex)};
        }
    } else if (spriteIndex >= 0) {
        return mag::Target{false, static_cast<std::uint32_t>(spriteIndex)};
    }
    return std::nullopt;
}
mag::KeyTrack& track(mag::Target target) {
    return (target.bone ? boneKeys : spriteKeys).at(target.index);
}
void captureKeys() {
    if (model.boneKeys.size() == model.bones.size() &&
        model.spriteKeys.size() == model.sprites.size() &&
        (!model.boneKeys.empty() || !model.spriteKeys.empty())) {
        boneKeys = std::move(model.boneKeys);
        spriteKeys = std::move(model.spriteKeys);
        model.boneKeys.clear();
        model.spriteKeys.clear();
        return;
    }
    boneKeys.clear();
    spriteKeys.clear();
    for (std::uint32_t i = 0; i < model.bones.size(); ++i) {
        boneKeys.push_back(mag::captureTrack(model, {true, i}));
    }
    for (std::uint32_t i = 0; i < model.sprites.size(); ++i) {
        spriteKeys.push_back(mag::captureTrack(model, {false, i}));
    }
}
std::size_t repairImportedKeys(mag::Project& p) {
    std::size_t removed = 0;
    for (auto& clip : p.clips) {
        auto& a = clip.animation;
        if (a.boneKeys.size() != a.bones.size() || a.spriteKeys.size() != a.sprites.size()) {
            a.boneKeys.clear();
            a.spriteKeys.clear();
            for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
                a.boneKeys.push_back(mag::captureTrack(a, {true, i}));
            }
            for (std::uint32_t i = 0; i < a.sprites.size(); ++i) {
                a.spriteKeys.push_back(mag::captureTrack(a, {false, i}));
            }
        }
        auto repair = [&](mag::KeyTrack& k, mag::Target target) {
            // Validate against the same interpolation the editor uses after opening.
            // Keep authored curves; only implicit legacy keys receive the default.
            auto baseline = k;
            for (const auto& [frame, pose] : baseline) {
                if (!baseline.curves.contains(frame)) {
                    baseline.curves[frame] = {mag::Ease::SmoothBezier};
                }
            }
            auto reduced = mag::reduceBakedKeys(baseline);
            if (reduced.size() < k.size()) {
                removed += k.size() - reduced.size();
                mag::bakeTrack(a, target, reduced);
                k = std::move(reduced);
            }
        };
        for (std::uint32_t i = 0; i < a.boneKeys.size(); ++i) {
            repair(a.boneKeys[i], {true, i});
        }
        for (std::uint32_t i = 0; i < a.spriteKeys.size(); ++i) {
            repair(a.spriteKeys[i], {false, i});
        }
        // IK targets have discrete pin/release and bend-direction semantics. Do not reduce them.
    }
    return removed;
}
mag::Project savedProject() {
    auto copy = project;
    if (copy.clips.empty()) {
        copy.clips.push_back({"idle", {}});
    }
    auto& clip = copy.clips.at(copy.active);
    clip.animation = model;
    clip.animation.boneKeys = boneKeys;
    clip.animation.spriteKeys = spriteKeys;
    clip.bpm = bpm;
    clip.ik = ikTracks;
    clip.meshes = meshes;
    clip.follows = follows;
    mag::pruneMeshes(clip);
    std::map<std::string, std::string> sources;
    for (const auto& c : copy.clips) {
        for (const auto& a : c.animation.atlases) {
            if (auto it = localTextures.find(a.path); it != localTextures.end()) {
                sources[a.path] = utf8(it->second.wstring());
            } else if (auto it = copy.textureSources.find(a.path);
                       it != copy.textureSources.end()) {
                sources[a.path] = it->second;
            }
        }
    }
    copy.textureSources = std::move(sources);
    return copy;
}
std::vector<std::uint8_t> snapshot() {
    return mag::encodeProject(savedProject(), true);
}
void pushHistory(std::vector<std::vector<std::uint8_t>>& stack, std::vector<std::uint8_t> data) {
    constexpr std::size_t budget = 64 * 1024 * 1024;
    if (data.size() > budget) {
        throw std::runtime_error("Project too large for undo history.");
    }
    std::size_t total = data.size();
    for (const auto& item : stack) {
        total += item.size();
    }
    while (!stack.empty() && (stack.size() >= 24 || total > budget)) {
        total -= stack.front().size();
        stack.erase(stack.begin());
    }
    stack.push_back(std::move(data));
}
void remember() {
    pushHistory(undoStack, snapshot());
    redoStack.clear();
}
void clearHistory() {
    undoStack.clear();
    redoStack.clear();
}
void refreshHistory() {
    EnableWindow(GetDlgItem(mainWindow, Undo), !undoStack.empty());
    EnableWindow(GetDlgItem(mainWindow, Redo), !redoStack.empty());
}

} // namespace magwin
