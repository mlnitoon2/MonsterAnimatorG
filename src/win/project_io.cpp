#include "editor_internal.hpp"

namespace magwin {
void activateClip(std::uint32_t index, bool keepWorkspace) {
    pausePlayback();
    if (!keepWorkspace) {
        closeAudio();
    }
    auto savedAtlasZoom = atlasZoom, savedRigZoom = rigZoom;
    auto savedFrame = frameIndex, savedScroll = dopeScroll, savedStart = dopeStart,
         savedSpan = dopeSpan;
    auto savedBoneMode = boneMode, savedPlaceMode = placeMode, savedIK = ikMode,
         savedRename = renameBone;
    const bool savedTimelineContext = timelineContext;
    auto selectedBone = boneIndex >= 0 && boneIndex < static_cast<int>(model.bones.size())
                            ? model.bones[boneIndex].name
                            : std::string{};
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
    auto normalize = [](mag::KeyTrack& keys, bool preserveHold) {
        for (const auto& [frame, pose] : keys) {
            if (!preserveHold || keys.curve(frame).ease != mag::Ease::Hold) {
                keys.curves[frame] = {mag::Ease::SmoothBezier};
            }
        }
    };
    for (std::uint32_t i = 0; i < boneKeys.size(); ++i) {
        normalize(boneKeys[i], true);
        mag::bakeTrack(model, {true, i}, boneKeys[i]);
    }
    for (std::uint32_t i = 0; i < spriteKeys.size(); ++i) {
        normalize(spriteKeys[i], true);
        mag::bakeTrack(model, {false, i}, spriteKeys[i]);
    }
    for (auto& [tip, keys] : ikTracks) {
        normalize(keys, false);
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
        reloadSheets();
    }
    if (!keepWorkspace) {
        loadClipAudio();
    }
    set(NameField, renameBone && boneIndex >= 0      ? wide(model.bones[boneIndex].name)
                   : !renameBone && spriteIndex >= 0 ? wide(model.sprites[spriteIndex].name)
                                                     : L"");
}
void switchClip(std::uint32_t index) {
    if (index == project.active || index >= project.clips.size()) {
        return;
    }
    project = savedProject();
    mag::syncSharedRig(project, project.active);
    activateClip(index);
}
void addClip(bool duplicate) {
    if (project.clips.size() >= 128) {
        throw std::runtime_error("Clip limit reached.");
    }
    remember();
    project = savedProject();
    project.clips[project.active].sharedRig = true;
    auto c = project.clips[project.active];
    c.name = mag::uniqueClipName(project, duplicate ? c.name + "_copy" : "clip");
    if (!duplicate) {
        auto pose = c.animation.frames.at(frameIndex);
        auto frames = std::max(2u, c.animation.fps * 2);
        if (std::uint64_t(frames) *
                (4 + 24 * c.animation.bones.size() + 28 * c.animation.sprites.size()) >
            mag::maxPayload / 2) {
            frames = 1;
        }
        c.animation.frames.assign(frames, pose);
        c.animation.boneKeys.clear();
        c.animation.spriteKeys.clear();
        c.animation.creationdate = 0;
        mag::initialize(c.animation);
        c.ik.clear();
    }
    project.clips.push_back(std::move(c));
    activateClip(static_cast<std::uint32_t>(project.clips.size() - 1));
    dirty = true;
    status(duplicate ? L"Clip duplicated with all authored keys."
                     : L"New clip created from the current rig pose.");
}
void renameClip() {
    auto name = utf8(textOf(ClipName));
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
    if (project.clips.size() < 2) {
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
    activateClip(first);
    dirty = true;
    status(L"Imported animation clips. Removed " + std::to_wstring(removed) +
           L" redundant baked keys.");
}
void openProjectPath(const fs::path& path) {
    if (!discard()) {
        return;
    }
    auto next = mag::importProject(path);
    const auto removed = repairImportedKeys(next);
    addRecent(path);
    clearHistory();
    closeAudio();
    audioPath.clear();
    wave = {};
    localTextures.clear();
    projectDirectory = fs::absolute(path).parent_path();
    sheets.clear();
    project = std::move(next);
    activateClip(project.active);
    dirty = removed != 0;
    if (removed) {
        status(L"Imported BIN: removed " + std::to_wstring(removed) +
               L" redundant baked keys. Save BIN to keep the repair.");
    }
}
void importBin() {
    wchar_t path[32768]{};
    if (!pick(path, L"MonsterAnimatorG (*.bin)\0*.bin\0\0", L"bin", false)) {
        return;
    }
    openProjectPath(path);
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
    status(L"Stage resized to " + std::to_wstring(w) + L" x " + std::to_wstring(h) +
           L" pixels. Existing poses retained.");
}
void applySettings() {
    const auto count = number(FrameCount, 100000), fps = number(FPS, 240);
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
    auto last = model.frames.back();
    model.frames.resize(count, last);
    if (dopeSpan > 0) {
        dopeSpan = std::min(dopeSpan, static_cast<int>(count));
    }
    syncTimelineScroll();
    dopeFirstRow = dopeLastRow = -1;
    model.fps = fps;
    model.loop = IsDlgButtonChecked(mainWindow, Loop) == BST_CHECKED;
    dirty = true;
    refreshSettings();
    status(L"Timeline: " + std::to_wstring(count) + L" frames at " + std::to_wstring(fps) +
           L" FPS. Click a later frame and drag a joint or sprite to add a key.");
}
void extendTimeline() {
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
    if (dopeSpan < 0) {
        dopeSpan = 0;
    }
    frameIndex = static_cast<int>(count) - 1;
    dirty = true;
    enterPoseMode();
    refreshSettings();
    status(L"Added one second. Drag the selected object to create the next pose, then press Play.");
}
void exportBin() {
    const auto count = number(FrameCount, 100000), fps = number(FPS, 240),
               w = number(CanvasW, 8192), h = number(CanvasH, 8192);
    if (count != model.frames.size() || fps != model.fps || w != model.width || h != model.height) {
        status(L"Apply pending clip or stage settings before exporting.");
        return;
    }
    model.loop = IsDlgButtonChecked(mainWindow, Loop) == BST_CHECKED;
    wchar_t path[32768]{};
    if (!pick(path, L"MonsterAnimatorG (*.bin)\0*.bin\0\0", L"bin", true)) {
        return;
    }
    auto saved = savedProject();
    mag::syncSharedRig(saved, saved.active);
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
    projectDirectory = destination.parent_path();
    project.textureSources = saved.textureSources;
    addRecent(path);
    dirty = false;
    status(L"Exported MAGX: all clips and editor PNG source paths; no audio or texture bytes.");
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
            // Otherwise converting neighboring legacy curves later could change the
            // fitted tangents after the error check.
            auto baseline = k;
            for (const auto& [frame, pose] : baseline) {
                if (baseline.curve(frame).ease != mag::Ease::Hold) {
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
