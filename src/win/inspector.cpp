#include "editor_internal.hpp"

namespace magwin {
std::wstring decimal(float v) {
    auto text = std::to_wstring(v);
    if (text.find(L'.') != std::wstring::npos) {
        while (!text.empty() && text.back() == L'0') {
            text.pop_back();
        }
        if (!text.empty() && text.back() == L'.') {
            text.pop_back();
        }
    }
    return text;
}

void refreshInspector() {
    if (inspectorPage == 2) {
        refreshSmartUI();
    }
    if (inspectorPage == 0 && poseLayoutBone != renameBone && !layoutBusy) {
        inspectorOffset = 0;
        relayout();
    }
    const auto target = selectedTarget();
    const auto batch = selectedSpriteTargets();
    const bool multi = batch.size() > 1;
    auto pose = target ? mag::poseAt(model, *target, frameIndex) : std::nullopt;
    float squash = mag::globalSquashNeutral;
    bool squashKey = false;
    if (!project.clips.empty()) {
        const auto& controls = smartControls();
        auto it = std::find_if(controls.begin(), controls.end(), mag::isGlobalSquash);
        if (it != controls.end()) {
            squash = mag::smartValue(*it, frameIndex);
            squashKey = it->keys.contains(frameIndex);
        }
    }
    const int percent = std::clamp(int(std::lround(mag::globalSquashPercent(squash))), 80, 125);
    SendDlgItemMessageW(mainWindow, SquashSlider, TBM_SETPOS, TRUE, percent);
    set(SquashLabel, L"Global squash/stretch: " + std::to_wstring(percent) + L"%" +
                         (squashKey ? L" | KEY" : L""));
    const auto p = pose.value_or(mag::Pose{});
    for (int id :
         {PosX, PosY, Angle, ScaleX, ScaleY, Opacity, SetKey, DeleteKey, PrevKey, NextKey}) {
        EnableWindow(GetDlgItem(mainWindow, id), target.has_value() && !playing);
    }
    EnableWindow(GetDlgItem(mainWindow, ParticleSettings), target && target->bone && !playing);
    EnableWindow(GetDlgItem(mainWindow, SpringPhysics), target && target->bone && !playing);
    EnableWindow(GetDlgItem(mainWindow, SpriteTint), target && !target->bone && !playing);
    bool canDeleteColor = false;
    for (auto t : batch) {
        auto it = model.tints.find(model.sprites[t.index].name);
        if (it != model.tints.end() && it->second.contains(frameIndex)) {
            canDeleteColor = true;
            break;
        }
    }
    EnableWindow(GetDlgItem(mainWindow, RemoveTint), !playing && canDeleteColor);
    if (!target || target->bone) {
        set(SpriteTint, L"Color...");
    }
    if (target && !target->bone) {
        auto& name = model.sprites[target->index].name;
        auto rgb = mag::tintAt(model, name, frameIndex);
        auto it = model.tints.find(name);
        wchar_t hex[32]{};
        swprintf_s(hex, L"%ls #%06X",
                   it != model.tints.end() && it->second.contains(frameIndex) ? L"Key" : L"Color",
                   unsigned(rgb));
        if (multi) {
            set(SpriteTint, L"Color group...");
        } else {
            set(SpriteTint, hex);
        }
    }
    if (target && target->bone) {
        set(ParticleSettings, model.emitters.contains(model.bones[target->index].name)
                                  ? L"Edit particles..."
                                  : L"Particles...");
    }
    EnableWindow(GetDlgItem(mainWindow, HideKey), target && !target->bone && !playing);
    for (int id : {FlipHorizontal, FlipVertical}) {
        EnableWindow(GetDlgItem(mainWindow, id),
                     target && !target->bone && pose.has_value() && !playing);
    }
    set(PosX, decimal(p.x));
    set(PosY, decimal(p.y));
    set(Angle, decimal(p.rotation * 180 / pi));
    set(ScaleX, decimal(p.scaleX));
    set(ScaleY, decimal(p.scaleY));
    set(Opacity, decimal(p.opacity));
    std::wstring title = L"Select a sprite or bone to animate";
    if (target) {
        title = (target->bone ? L"Bone: " + wide(model.bones[target->index].name)
                              : L"Sprite: " + wide(model.sprites[target->index].name));
        title += track(*target).contains(frameIndex) ? L"  |  KEY" : L"  |  Interpolated";
        if (!pose) {
            title += L"  |  Hidden";
        }
    }
    if (target && target->bone && model.bones[target->index].parent != mag::noBone) {
        title += L" | Parent-local";
    } else if (target && !target->bone && model.sprites[target->index].bone != mag::noBone) {
        title += L" | Bone-local";
    }
    if (multi) {
        title = std::to_wstring(batch.size()) + L" sprites | Relative rotate / scale";
        for (int id : {PosX, PosY}) {
            EnableWindow(GetDlgItem(mainWindow, id), FALSE);
        }
        set(Angle, L"0");
        set(ScaleX, L"1");
        set(ScaleY, L"1");
    }
    set(InspectorLabel, title);
    std::vector<std::wstring> bindChoices{L"<no bone>"};
    for (const auto& bone : model.bones) {
        bindChoices.push_back(wide(bone.name));
    }
    updateList(QuickBind, bindChoices,
               target && !target->bone
                   ? (model.sprites[target->index].bone == mag::noBone
                          ? 0
                          : static_cast<int>(model.sprites[target->index].bone) + 1)
                   : 0,
               true);
    EnableWindow(GetDlgItem(mainWindow, QuickBind), target && !target->bone && !playing);
    EnableWindow(GetDlgItem(mainWindow, UnbindSprite),
                 target && !target->bone && !playing &&
                     model.sprites[target->index].bone != mag::noBone);
    bool canPin = target && target->bone && model.bones[target->index].parent != mag::noBone;
    EnableWindow(GetDlgItem(mainWindow, PinFoot), canPin && !playing);
    set(FootHint, canPin ? L"Pin foot: drag the gold target to animate its position."
                         : L"Select a foot joint below the master.");
    EnableWindow(GetDlgItem(mainWindow, ConnectRoots),
                 target && target->bone && model.bones[target->index].parent == mag::noBone &&
                     !playing &&
                     std::count_if(model.bones.begin(), model.bones.end(),
                                   [](const auto& b) { return b.parent == mag::noBone; }) > 1);
    if (target && target->bone) {
        unsigned attached = 0;
        for (const auto& sprite : model.sprites) {
            for (auto b = sprite.bone; b != mag::noBone; b = model.bones[b].parent) {
                if (b == target->index) {
                    ++attached;
                    break;
                }
            }
        }
        set(QuickBindLabel,
            attached ? L"Attached sprites (including children): " + std::to_wstring(attached)
                     : L"No sprites attached. Select a sprite to bind it.");
    } else {
        set(QuickBindLabel, L"Bone attachment (keeps current pose)");
    }
    mag::Curve curve{mag::Ease::SmoothBezier};
    if (target) {
        auto& keys = track(*target);
        auto it = keys.upper_bound(frameIndex);
        if (it != keys.begin()) {
            curve = keys.curve(std::prev(it)->first);
        }
    }
    SendDlgItemMessageW(mainWindow, CurveType, CB_SETCURSEL, 0, 0);
    SendDlgItemMessageW(mainWindow, CurveDir, CB_SETCURSEL, static_cast<WPARAM>(curve.direction),
                        0);
    set(BezierX1, decimal(curve.x1));
    set(BezierY1, decimal(curve.y1));
    set(BezierX2, decimal(curve.x2));
    set(BezierY2, decimal(curve.y2));
    for (int id : {CurveType, CurveDir, BezierX1, BezierY1, BezierX2, BezierY2, ApplyCurve}) {
        bool enabled = target.has_value() && !playing;
        if (id == CurveDir &&
            (curve.ease == mag::Ease::SmoothBezier || curve.ease == mag::Ease::Bezier)) {
            enabled = false;
        }
        if (id == BezierX1 || id == BezierY1 || id == BezierX2 || id == BezierY2) {
            enabled = enabled && curve.ease == mag::Ease::Bezier;
        }
        EnableWindow(GetDlgItem(mainWindow, id), enabled);
    }
    EnableWindow(GetDlgItem(mainWindow, SmoothTrack), target.has_value() && !playing);
    EnableWindow(GetDlgItem(mainWindow, SmoothClip), !playing && !model.frames.empty());
    EnableWindow(GetDlgItem(mainWindow, SmoothChannel),
                 target.has_value() && !playing && curve.ease == mag::Ease::SmoothBezier);
    const bool sprite = target && !target->bone;
    for (int id : {PivotX, PivotY, ApplyPivot}) {
        EnableWindow(GetDlgItem(mainWindow, id), sprite && !playing);
    }
    set(PivotX, sprite ? decimal(model.sprites[target->index].pivotX) : L"0");
    set(PivotY, sprite ? decimal(model.sprites[target->index].pivotY) : L"0");
    for (int id : {Recrop, TrimExisting}) {
        EnableWindow(GetDlgItem(mainWindow, id), sprite && !playing);
    }
    for (int id : {BoundsX, BoundsY, BoundsW, BoundsH, BoundsApply, BoundsReset}) {
        EnableWindow(GetDlgItem(mainWindow, id), sprite && !playing);
    }
    mag::SpriteBounds rect{0, 0, 1, 1};
    if (sprite) {
        const auto& s = model.sprites[target->index];
        auto it = project.spriteBounds.find(s.name);
        rect = it == project.spriteBounds.end() ? mag::naturalBounds(s) : it->second;
    }
    set(BoundsX, decimal(rect[0]));
    set(BoundsY, decimal(rect[1]));
    set(BoundsW, decimal(rect[2]));
    set(BoundsH, decimal(rect[3]));
    EnableWindow(GetDlgItem(mainWindow, LimitApply), target && target->bone && !playing);
    refreshHistory();
    EnableWindow(GetDlgItem(mainWindow, CopyRange), target.has_value() && !playing);
    std::wstring binding = L"Select a sprite and bone, then Bind / unbind.";
    if (spriteIndex >= 0) {
        const auto& sprite = model.sprites[spriteIndex];
        binding = wide(sprite.name) + L"  ->  " +
                  (sprite.bone == mag::noBone ? L"(unbound)" : wide(model.bones[sprite.bone].name));
    }
    set(BindingLabel, binding);
    bool hasFollow = false;
    std::wstring followText = L"Shadow follow";
    std::vector<std::wstring> followChoices{L"Choose a source bone"};
    for (const auto& b : model.bones) {
        followChoices.push_back(wide(b.name));
    }
    const bool followSprite = target && !target->bone;
    int followChoice = 0;
    if (followSprite) {
        const auto& def = model.sprites[target->index];
        if (boneIndex >= 0 && boneIndex < static_cast<int>(model.bones.size())) {
            followChoice = boneIndex + 1;
        }
        for (const auto& f : follows) {
            if (f.sprite == def.name) {
                hasFollow = true;
                followText =
                    L"Following " + wide(f.bone) + (f.horizontalOnly ? L" (X only)" : L" (X/Y)");
                for (std::size_t j = 0; j < model.bones.size(); ++j) {
                    if (model.bones[j].name == f.bone) {
                        followChoice = static_cast<int>(j) + 1;
                        break;
                    }
                }
                SendDlgItemMessageW(mainWindow, FollowAxis, CB_SETCURSEL, f.horizontalOnly ? 0 : 1,
                                    0);
                break;
            }
        }
    }
    updateList(FollowSource, followChoices, followChoice, true);
    const bool canFollow =
        followSprite && !playing && model.sprites[target->index].bone == mag::noBone;
    set(FollowLabel, followText);
    EnableWindow(GetDlgItem(mainWindow, FollowSource), canFollow);
    EnableWindow(GetDlgItem(mainWindow, FollowAxis), canFollow);
    EnableWindow(GetDlgItem(mainWindow, FollowBind), canFollow && followChoice > 0);
    EnableWindow(GetDlgItem(mainWindow, FollowClear), hasFollow && !playing);
    auto priorVariant = SendDlgItemMessageW(mainWindow, GroupSelect, CB_GETCURSEL, 0, 0);
    auto priorIndex = priorVariant >= 0 && std::size_t(priorVariant) < groupVariants.size()
                          ? groupVariants[priorVariant]
                          : mag::noBone;
    groupVariants.clear();
    SendDlgItemMessageW(mainWindow, GroupSelect, CB_RESETCONTENT, 0, 0);
    if (spriteIndex >= 0) {
        const auto& name = model.sprites[spriteIndex].name;
        auto colon = name.find(':');
        if (colon != std::string::npos && colon > 0) {
            auto prefix = name.substr(0, colon + 1);
            for (std::uint32_t i = 0; i < model.sprites.size(); ++i) {
                if (model.sprites[i].name.starts_with(prefix)) {
                    groupVariants.push_back(i);
                    auto n = wide(model.sprites[i].name);
                    SendDlgItemMessageW(mainWindow, GroupSelect, CB_ADDSTRING, 0,
                                        reinterpret_cast<LPARAM>(n.c_str()));
                }
            }
        }
    }
    if (!groupVariants.empty()) {
        auto choice = std::find(groupVariants.begin(), groupVariants.end(), priorIndex);
        if (choice == groupVariants.end()) {
            choice =
                std::find(groupVariants.begin(), groupVariants.end(), std::uint32_t(spriteIndex));
        }
        SendDlgItemMessageW(mainWindow, GroupSelect, CB_SETCURSEL,
                            choice == groupVariants.end() ? 0 : choice - groupVariants.begin(), 0);
    }
    EnableWindow(GetDlgItem(mainWindow, GroupApply), groupVariants.size() > 1 && !playing);
    const bool range = timelineContext && dopeFirstRow >= 0 && dopeLastRow >= 0;
    EnableWindow(GetDlgItem(mainWindow, DeleteKey), !playing && (range || target.has_value()));
    EnableWindow(GetDlgItem(mainWindow, CopyKey), !playing && (target.has_value() || range));
    EnableWindow(GetDlgItem(mainWindow, CopyTrack), !playing && target.has_value());
    EnableWindow(GetDlgItem(mainWindow, PasteKeys),
                 !playing && (!dopeClipboard.empty() || !keyClipboard.empty()));
    EnableWindow(GetDlgItem(mainWindow, DopeCopy), !playing && (range || target.has_value()));
    EnableWindow(GetDlgItem(mainWindow, DopePaste),
                 !playing && (!dopeClipboard.empty() || !keyClipboard.empty()));
    EnableWindow(GetDlgItem(mainWindow, DeleteObjectTool),
                 !playing && (range || target.has_value()));
    for (int id :
         {DuplicateSprite, SceneDuplicate, LayerBack, LayerForward, LayerFront, LayerBottom}) {
        EnableWindow(GetDlgItem(mainWindow, id),
                     spriteIndex >= 0 && !renameBone && !playing &&
                         ((id != LayerBack && id != LayerBottom) || spriteIndex > 0) &&
                         ((id != LayerForward && id != LayerFront) ||
                          spriteIndex + 1 < static_cast<int>(model.sprites.size())));
    }
}
void refreshTicks() {
    SendDlgItemMessageW(mainWindow, Timeline, TBM_CLEARTICS, TRUE, 0);
    if (auto target = selectedTarget()) {
        auto mark = [&](const auto& keys) {
            for (const auto& [index, value] : keys) {
                if (index > 0 && index + 1 < model.frames.size()) {
                    SendDlgItemMessageW(mainWindow, Timeline, TBM_SETTIC, 0,
                                        static_cast<LPARAM>(index));
                }
            }
        };
        mark(track(*target));
        if (!target->bone) {
            auto it = model.tints.find(model.sprites[target->index].name);
            if (it != model.tints.end()) {
                mark(it->second);
            }
        }
    }
}
void enterPoseMode() {
    boneMode = ikMode = placeMode = recropMode = false;
    SendDlgItemMessageW(mainWindow, MeshEdit, CB_SETCURSEL, 0, 0);
    repaint();
}
void showFrame() {
    frameIndex = std::clamp(frameIndex, 0, static_cast<int>(model.frames.size()) - 1);
    SendDlgItemMessageW(mainWindow, Timeline, TBM_SETPOS, TRUE, frameIndex);
    static int lastShown = -1;
    syncTimelineScroll(frameIndex != lastShown);
    lastShown = frameIndex;
    if (GetFocus() != GetDlgItem(mainWindow, FrameJump)) {
        set(FrameJump, std::to_wstring(frameIndex + 1));
    }
    set(FrameLabel,
        !project.clips.empty() && project.clips[project.active].name == mag::defaultPoseName
            ? L"Rest pose"
            : L"/ " + std::to_wstring(model.frames.size()));
    if (!playing) {
        refreshInspector();
    }
    repaint();
}

void refreshTimeline() {
    invalidateSpringPreview();
    frameIndex = std::clamp(frameIndex, 0, static_cast<int>(model.frames.size()) - 1);
    SendDlgItemMessageW(mainWindow, Timeline, TBM_SETRANGEMIN, FALSE, 0);
    SendDlgItemMessageW(mainWindow, Timeline, TBM_SETRANGEMAX, TRUE,
                        static_cast<LPARAM>(model.frames.size() - 1));
    refreshTicks();
    showFrame();
}
void refreshSettings() {
    set(FrameCount, std::to_wstring(model.frames.size()));
    set(FPS, std::to_wstring(model.fps));
    set(CanvasW, std::to_wstring(model.width));
    set(CanvasH, std::to_wstring(model.height));
    CheckDlgButton(mainWindow, Loop, model.loop ? BST_CHECKED : BST_UNCHECKED);
    refreshTimeline();
}
bool discard() {
    return !dirty || MessageBoxW(mainWindow, L"Discard unsaved changes?", L"MonsterAnimatorG",
                                 MB_YESNO | MB_ICONQUESTION) == IDYES;
}

} // namespace magwin
