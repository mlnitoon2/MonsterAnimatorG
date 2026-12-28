#include "editor_internal.hpp"

namespace magwin {
// Store a stable source name for direct key/range copies across animation clips.
static std::string singleClipboardName;
static void writeKeyWithoutHistory(mag::Target target, std::optional<mag::Pose> pose) {
    auto& keys = track(target);
    // Both adjacent segments must use the spline, not just the newly written key.
    auto prev = keys.lower_bound(frameIndex);
    if (prev != keys.begin()) {
        --prev;
        if (target.bone || keys.curve(prev->first).ease != mag::Ease::Hold) {
            keys.curves[prev->first] = {mag::Ease::SmoothBezier};
        }
    }
    keys.curves[frameIndex] = {mag::Ease::SmoothBezier};
    keys[frameIndex] = pose;
    mag::bakeTrack(model, target, keys);
    dirty = true;
}
void writeKey(mag::Target target, std::optional<mag::Pose> pose) {
    remember();
    writeKeyWithoutHistory(target, pose);
    refreshTimeline();
}
void writeSpriteBatch(const std::vector<std::pair<mag::Target, mag::Pose>>& poses) {
    if (poses.empty()) {
        return;
    }
    remember();
    for (const auto& [target, pose] : poses) {
        writeKeyWithoutHistory(target, pose);
    }
    refreshTimeline();
}
void hideSelectedSprites() {
    const auto targets = selectedSpriteTargets();
    if (targets.empty()) {
        return;
    }
    remember();
    for (auto target : targets) {
        writeKeyWithoutHistory(target, std::nullopt);
    }
    refreshTimeline();
    status(L"Hidden " + std::to_wstring(targets.size()) + L" sprites.");
}
void flipSelected(bool horizontal) {
    auto target = selectedTarget();
    if (!target || target->bone) {
        return;
    }
    auto pose = mag::poseAt(model, *target, frameIndex);
    if (!pose) {
        status(L"Show the sprite at this frame before flipping it.");
        return;
    }
    if (horizontal) {
        pose->scaleX = -pose->scaleX;
    } else {
        pose->scaleY = -pose->scaleY;
    }
    writeKey(*target, *pose);
    status(horizontal ? L"Flipped horizontally." : L"Flipped vertically.");
}
float fieldFloat(int id, float lower, float upper) {
    auto str = textOf(id);
    std::size_t parsed = 0;
    float value;
    try {
        value = std::stof(str, &parsed);
    } catch (...) {
        throw std::invalid_argument("Enter valid decimal transform values.");
    }
    if (parsed != str.size() || !std::isfinite(value) || value < lower || value > upper) {
        throw std::invalid_argument("Transform value outside the supported range.");
    }
    return value;
}
void applyRotationLimits() {
    auto target = selectedTarget();
    if (!target || !target->bone) {
        throw std::runtime_error("Select a bone to limit.");
    }
    float minimum = fieldFloat(RotationMin, -360000, 360000) * pi / 180,
          maximum = fieldFloat(RotationMax, -360000, 360000) * pi / 180;
    auto bounded = mag::limitRotation(model, target->index, track(*target), minimum, maximum);
    if (MessageBoxW(
            mainWindow,
            L"Clamp this bone's authored rotation keys and add corrective samples where easing "
            L"exceeds the range? This is an undoable bake, not a live IK constraint.",
            L"Bake rotation limits", MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return;
    }
    remember();
    track(*target) = std::move(bounded);
    mag::bakeTrack(model, *target, track(*target));
    dirty = true;
    refreshTimeline();
    status(L"Rotation limits baked into the selected bone track.");
}

// Measure the displayed lengths of the sprite's transformed local axes.
static PointF spriteAxisFactors(mag::Target target, std::size_t frame, float rotation) {
    const auto& sprite = model.sprites.at(target.index);
    Affine parent{};
    if (sprite.bone != mag::noBone) {
        parent = worldBones(previewFrame(frame)).at(sprite.bone);
    }
    auto axes = compose(parent, transform(mag::Pose{0, 0, rotation, 1, 1, 1}));
    return {std::hypot(axes.a, axes.b) * sprite.crop.width,
            std::hypot(axes.c, axes.d) * sprite.crop.height};
}
std::optional<PointF> spriteVisualSize(mag::Target target, std::size_t frame,
                                       const std::optional<mag::Pose>& pose) {
    if (target.bone || !pose) {
        return {};
    }
    const auto& sprite = model.sprites.at(target.index);
    if (std::any_of(meshes.begin(), meshes.end(),
                    [&](const auto& mesh) { return mesh.sprite == sprite.name; })) {
        // A mesh has multiple independent bone transforms, not one rigid size.
        return {};
    }
    auto factors = spriteAxisFactors(target, frame, pose->rotation);
    return PointF(factors.X * std::abs(pose->scaleX), factors.Y * std::abs(pose->scaleY));
}
void preserveSpriteSize(mag::Target target, std::size_t frame, mag::KeyTrack& copied,
                        const std::optional<PointF>& size) {
    if (target.bone || !size || copied.size() != 1 || !copied.contains(0) || !copied.at(0)) {
        return;
    }
    const auto current = spriteVisualSize(target, frame, copied.at(0));
    if (!current) {
        return;
    }
    auto& p = *copied.at(0);
    const auto factors = spriteAxisFactors(target, frame, p.rotation);
    if (factors.X > 1e-6f && factors.Y > 1e-6f) {
        const float x = std::copysign(size->X / factors.X, p.scaleX);
        const float y = std::copysign(size->Y / factors.Y, p.scaleY);
        if (std::isfinite(x) && std::isfinite(y) && std::abs(x) <= 1000 && std::abs(y) <= 1000) {
            p.scaleX = x;
            p.scaleY = y;
        }
    }
}
void copyRange() {
    auto target = selectedTarget();
    if (!target) {
        return;
    }
    BOOL ok1 = FALSE, ok2 = FALSE;
    auto first = GetDlgItemInt(mainWindow, RangeFirst, &ok1, FALSE),
         last = GetDlgItemInt(mainWindow, RangeLast, &ok2, FALSE);
    if (!ok1 || !ok2 || first < 1 || last < first || last > model.frames.size()) {
        throw std::runtime_error("Enter a valid inclusive frame range.");
    }
    auto copied = mag::copyKeys(track(*target), first - 1, last - 1);
    dopeClipboard.clear();
    keyClipboard.clear();
    clipboardSpriteSize.reset();
    clipboardSingleRow = false;
    if (copied.empty()) {
        refreshInspector();
        status(L"No authored keys in range.");
        return;
    }
    dopeClipboard.clear();
    clipboardSpriteSize.reset();
    if (first == last && copied.contains(0)) {
        clipboardSpriteSize = spriteVisualSize(*target, first - 1, copied.at(0));
    }
    keyClipboard = std::move(copied);
    clipboardBone = target->bone;
    singleClipboardName =
        target->bone ? model.bones[target->index].name : model.sprites[target->index].name;
    EnableWindow(GetDlgItem(mainWindow, PasteKeys), TRUE);
    status(L"Range copied.");
}
void swapSprite() {
    if (spriteIndex < 0) {
        throw std::runtime_error("Select the old sprite.");
    }
    BOOL ok = FALSE;
    auto target = GetDlgItemInt(mainWindow, RangeLast, &ok, FALSE);
    if (!ok || target < 1 || target > model.sprites.size() ||
        target - 1 == static_cast<unsigned>(spriteIndex)) {
        throw std::runtime_error(
            "Enter the replacement sprite's 1-based list index in the To field.");
    }
    auto old = mag::poseAt(model, {false, static_cast<std::uint32_t>(spriteIndex)}, frameIndex);
    if (!old) {
        throw std::runtime_error("Old sprite is hidden at this frame.");
    }
    const auto newId = target - 1;
    if (model.sprites[spriteIndex].bone != model.sprites[newId].bone) {
        throw std::runtime_error("Bind both expression sprites to the same bone first.");
    }
    remember();
    auto& from = spriteKeys[spriteIndex];
    auto& to = spriteKeys[newId];
    from[frameIndex] = std::nullopt;
    to[frameIndex] = *old;
    from.curves[frameIndex] = {mag::Ease::Hold};
    to.curves[frameIndex] = {mag::Ease::Hold};
    mag::bakeTrack(model, {false, static_cast<std::uint32_t>(spriteIndex)}, from);
    mag::bakeTrack(model, {false, newId}, to);
    spriteIndex = newId;
    renameBone = false;
    dirty = true;
    refreshLists();
    refreshTimeline();
    status(L"Expression swap keyed at current frame.");
}
void applyGroup() {
    auto index = SendDlgItemMessageW(mainWindow, GroupSelect, CB_GETCURSEL, 0, 0);
    if (index < 0 || static_cast<std::size_t>(index) >= groupVariants.size()) {
        return;
    }
    auto chosen = groupVariants[index];
    auto bone = model.sprites[chosen].bone;
    std::optional<mag::Pose> pose;
    for (auto i : groupVariants) {
        if (model.sprites[i].bone != bone) {
            throw std::runtime_error("Expression group sprites must share a bone.");
        }
        auto p = mag::poseAt(model, {false, i}, frameIndex);
        if (p && !pose) {
            pose = p;
        }
    }
    if (!pose) {
        pose = mag::Pose{};
    }
    remember();
    for (auto i : groupVariants) {
        auto& keys = spriteKeys[i];
        keys[frameIndex] = i == chosen ? pose : std::nullopt;
        keys.curves[frameIndex] = {mag::Ease::Hold};
        mag::bakeTrack(model, {false, i}, keys);
    }
    spriteIndex = chosen;
    renameBone = false;
    dirty = true;
    refreshLists();
    refreshTimeline();
    status(L"Expression switched.");
}
void copySelection(bool all) {
    if (!all && timelineContext && dopeFirstRow >= 0 && dopeLastRow >= 0) {
        copyDope();
        return;
    }
    // A new copy always replaces both clipboard representations, even when empty.
    dopeClipboard.clear();
    keyClipboard.clear();
    clipboardSpriteSize.reset();
    clipboardSingleRow = false;
    const auto batch = selectedSpriteTargets();
    if (batch.size() > 1) {
        std::size_t first = frameIndex, last = frameIndex;
        if (all) {
            first = model.frames.size() - 1;
            last = 0;
            for (auto t : batch) {
                const auto& keys = track(t);
                first = std::min(first, keys.begin()->first);
                last = std::max(last, keys.rbegin()->first);
            }
        }
        for (auto t : batch) {
            auto keys = mag::copyKeys(track(t), first, last);
            if (keys.empty() && !all) {
                keys[0] = mag::poseAt(model, t, frameIndex);
                auto prev = track(t).upper_bound(frameIndex);
                keys.curves[0] = prev == track(t).begin() ? mag::Curve{mag::Ease::SmoothBezier}
                                                          : track(t).curve(std::prev(prev)->first);
            }
            if (!keys.empty()) {
                dopeClipboard.push_back(
                    {t, std::move(keys), model.sprites[t.index].name, {}, {}, {}});
            }
        }
        refreshInspector();
        status(L"Copied " + std::to_wstring(dopeClipboard.size()) + L" sprite tracks.");
        return;
    }
    const auto target = selectedTarget();
    if (!target) {
        refreshInspector();
        return;
    }
    const auto& keys = track(*target);
    if (keys.empty()) {
        refreshInspector();
        return;
    }
    auto copied = all ? mag::copyKeys(keys, keys.begin()->first, keys.rbegin()->first)
                      : mag::copyKeys(keys, frameIndex, frameIndex);
    if (copied.empty()) {
        copied[0] = mag::poseAt(model, *target, frameIndex);
        auto previous = keys.upper_bound(frameIndex);
        copied.curves[0] = previous == keys.begin() ? mag::Curve{mag::Ease::SmoothBezier}
                                                    : keys.curve(std::prev(previous)->first);
    }
    dopeClipboard.clear();
    clipboardSpriteSize.reset();
    if (!all && copied.contains(0)) {
        clipboardSpriteSize = spriteVisualSize(*target, frameIndex, copied.at(0));
    }
    clipboardBone = target->bone;
    singleClipboardName =
        target->bone ? model.bones[target->index].name : model.sprites[target->index].name;
    keyClipboard = std::move(copied);
    EnableWindow(GetDlgItem(mainWindow, PasteKeys), TRUE);
    status(L"Copied " + std::to_wstring(keyClipboard.size()) + L" keys.");
}
void pasteSelection() {
    if (!dopeClipboard.empty()) {
        pasteDope();
        return;
    }
    auto target = selectedTarget();
    if (!keyClipboard.empty() && (!target || target->bone != clipboardBone)) {
        const auto count = clipboardBone ? model.bones.size() : model.sprites.size();
        for (std::uint32_t i = 0; i < count; ++i) {
            if ((clipboardBone ? model.bones[i].name : model.sprites[i].name) ==
                singleClipboardName) {
                target = mag::Target{clipboardBone, i};
                break;
            }
        }
    }
    if (!target || keyClipboard.empty() || clipboardBone != target->bone) {
        status(L"Select a compatible bone or sprite track to paste.");
        return;
    }
    if (keyClipboard.rbegin()->first >=
        model.frames.size() - static_cast<std::size_t>(frameIndex)) {
        status(L"Extend timeline first.");
        return;
    }
    // A single-track clipboard must never fan out to a scene multi-selection.
    remember();
    auto copied = keyClipboard;
    preserveSpriteSize(*target, frameIndex, copied, clipboardSpriteSize);
    mag::pasteKeys(model, *target, track(*target), copied, frameIndex);
    clearTimelineSelection();
    dirty = true;
    refreshTimeline();
    status(L"Pasted keys and easing at the playhead.");
}
void duplicateSelected() {
    const auto selected = selectedSpriteTargets();
    if (selected.empty()) {
        return;
    }
    // Snapshot source indices before appending sprites. The list is displayed in reverse
    // layer order, but all original indices remain stable as duplicates are appended.
    std::vector<std::uint32_t> sources;
    sources.reserve(selected.size());
    for (const auto& target : selected) {
        if (!target.bone && target.index < model.sprites.size() &&
            std::find(sources.begin(), sources.end(), target.index) == sources.end()) {
            sources.push_back(target.index);
        }
    }
    if (sources.empty()) {
        return;
    }
    remember();
    std::vector<std::uint32_t> copies;
    copies.reserve(sources.size());
    for (const auto source : sources) {
        const auto oldName = model.sprites[source].name;
        std::optional<mag::MeshBinding> meshCopy;
        std::optional<mag::FollowBinding> followCopy;
        for (const auto& f : follows) {
            if (f.sprite == oldName) {
                followCopy = f;
                break;
            }
        }
        for (const auto& m : meshes) {
            if (m.sprite == oldName && mag::validMesh(model, m)) {
                meshCopy = m;
                break;
            }
        }
        const auto duplicate = mag::duplicateSprite(model, spriteKeys, source);
        copies.push_back(duplicate);
        if (meshCopy) {
            meshCopy->sprite = model.sprites[duplicate].name;
            meshes.push_back(std::move(*meshCopy));
        }
        if (followCopy) {
            followCopy->sprite = model.sprites[duplicate].name;
            follows.push_back(*followCopy);
        }
    }
    spriteIndex = static_cast<int>(copies.back());
    renameBone = false;
    atlasIndex = model.sprites[spriteIndex].atlas;
    set(NameField, wide(model.sprites[spriteIndex].name));
    dirty = true;
    refreshLists();
    // refreshLists() resets the Win32 multi-select list; restore the whole new group.
    auto list = GetDlgItem(mainWindow, SpriteList);
    for (const auto index : copies) {
        const auto row = static_cast<int>(model.sprites.size() - 1 - index);
        SendMessageW(list, LB_SETSEL, TRUE, row);
    }
    refreshTimeline();
    scenePage = 1;
    relayout();
    status(copies.size() == 1 ? L"Sprite duplicated."
                              : std::to_wstring(copies.size()) + L" sprites duplicated.");
}
void reorderSelected(bool forward, bool extreme) {
    if (spriteIndex < 0 || renameBone) {
        return;
    }
    int destination = extreme ? (forward ? static_cast<int>(model.sprites.size()) - 1 : 0)
                              : spriteIndex + (forward ? 1 : -1);
    if (destination < 0 || destination >= static_cast<int>(model.sprites.size()) ||
        destination == spriteIndex) {
        return;
    }
    remember();
    spriteIndex = static_cast<int>(mag::moveSpriteToLayer(model, spriteKeys,
                                                          static_cast<std::uint32_t>(spriteIndex),
                                                          static_cast<std::uint32_t>(destination)));
    renameBone = false;
    atlasIndex = model.sprites[spriteIndex].atlas;
    set(NameField, wide(model.sprites[spriteIndex].name));
    // Row selections refer to old sprite indices. Clipboard entries use stable names.
    dopeFirstRow = dopeLastRow = -1;
    dirty = true;
    refreshLists();
    refreshTimeline();
    status(L"Layer " + std::to_wstring(model.sprites.size() - spriteIndex) + L" of " +
           std::to_wstring(model.sprites.size()));
}

void setPivot() {
    const auto target = selectedTarget();
    if (!target || target->bone) {
        return;
    }
    const float x = fieldFloat(PivotX, -100000, 100000), y = fieldFloat(PivotY, -100000, 100000);
    remember();
    mag::changePivot(model, target->index, x, y, track(*target));
    dirty = true;
    refreshTimeline();
    status(L"Pivot updated.");
}
void setKey() {
    const auto targets = selectedSpriteTargets();
    if (targets.size() > 1) {
        const float angle = fieldFloat(Angle, -360000, 360000) * pi / 180;
        const float sx = fieldFloat(ScaleX, 0.001f, 1000);
        const float sy = fieldFloat(ScaleY, 0.001f, 1000);
        if (angle != 0 || sx != 1 || sy != 1) {
            writeSpriteBatch(groupSpriteTransform(angle, sx, sy));
            status(L"Group transform keyed.");
            return;
        }
        const float opacity = fieldFloat(Opacity, 0, 1);
        const auto curve = readCurve();
        remember();
        for (auto target : targets) {
            auto pose = mag::poseAt(model, target, frameIndex);
            if (!pose) {
                // Recover a hidden sprite's own authored transform, never another sprite's.
                const auto& keys = track(target);
                auto next = keys.upper_bound(frameIndex);
                for (auto prev = next; prev != keys.begin() && !pose;) {
                    --prev;
                    pose = prev->second;
                }
                for (; next != keys.end() && !pose; ++next) {
                    pose = next->second;
                }
            }
            auto p = pose.value_or(mag::Pose{});
            p.opacity = opacity;
            writeKeyWithoutHistory(target, p);
            track(target).curves[frameIndex] = curve;
            mag::bakeTrack(model, target, track(target));
        }
        refreshTimeline();
        status(L"Opacity keyed for " + std::to_wstring(targets.size()) + L" sprites.");
        return;
    }
    const auto target = selectedTarget();
    if (!target) {
        throw std::runtime_error("Select a bone or sprite first.");
    }
    mag::Pose p{fieldFloat(PosX, -1000000, 1000000),
                fieldFloat(PosY, -1000000, 1000000),
                fieldFloat(Angle, -360000, 360000) * pi / 180,
                fieldFloat(ScaleX, -1000, 1000),
                fieldFloat(ScaleY, -1000, 1000),
                fieldFloat(Opacity, 0, 1)};
    const auto curve = readCurve();
    writeKey(*target, p);
    track(*target).curves[frameIndex] = curve;
    mag::bakeTrack(model, *target, track(*target));
    refreshTimeline();
    status(L"Key saved.");
}
void deleteKey() {
    const auto target = selectedTarget();
    if (!target) {
        return;
    }
    auto& keys = track(*target);
    if (keys.size() <= 1 || !keys.contains(frameIndex)) {
        status(L"Select a key. Keep one base key.");
        return;
    }
    remember();
    keys.erase(frameIndex);
    keys.curves.erase(frameIndex);
    mag::bakeTrack(model, *target, keys);
    dirty = true;
    refreshTimeline();
    status(L"Key removed; intervening frames rebuilt.");
}
void seekKey(bool forward) {
    const auto target = selectedTarget();
    if (!target) {
        return;
    }
    int destination = forward ? int(model.frames.size()) : -1;
    auto consider = [&](const auto& keys) {
        if (forward) {
            auto it = keys.upper_bound(frameIndex);
            if (it != keys.end()) {
                destination = std::min(destination, int(it->first));
            }
        } else {
            auto it = keys.lower_bound(frameIndex);
            if (it != keys.begin()) {
                destination = std::max(destination, int(std::prev(it)->first));
            }
        }
    };
    consider(track(*target));
    if (!target->bone) {
        auto it = model.tints.find(model.sprites[target->index].name);
        if (it != model.tints.end()) {
            consider(it->second);
        }
    }
    if (destination < 0 || destination >= int(model.frames.size())) {
        return;
    }
    frameIndex = destination;
    clearTimelineSelection();
    showFrame();
}

} // namespace magwin
