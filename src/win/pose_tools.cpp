#include "editor_internal.hpp"

namespace magwin {
namespace {
struct BatchDrag {
    mag::Target target;
    mag::Pose original, preview;
    Affine parent;
    mag::Pose shown;
    bool wasHidden = false;
};
std::vector<BatchDrag> batchDrag;
PointF batchCenter, batchStart, batchHandle, batchAnchor;
PointF moveStart;
int moveLock = 0;
std::optional<mag::Target> pendingShiftToggle;
bool movedSinceDown = false;
mag::Pose dragShown;
bool dragWasHidden = false;

// A visibility dial may create a sprite absent from the authored frame. Use
// the same reference pose that applySmart uses, with zero base opacity so the
// sprite remains hidden when its reveal dial is neutral.
std::optional<mag::Pose> editablePose(mag::Target target, const mag::Pose& shown) {
    if (auto base = mag::poseAt(model, target, frameIndex)) {
        return base;
    }
    if (target.bone) {
        return {};
    }
    for (const auto& control : smartControls()) {
        for (const auto& effect : control.effects) {
            if (!effect.bone && effect.target == model.sprites[target.index].name &&
                (effect.visibility == 1 || effect.visibility == 3)) {
                auto base = effect.reference;
                base.opacity = 0;
                return base;
            }
        }
    }
    return {};
}
// Convert the manipulation of the evaluated pose back to authored channels.
// Smart actions add translation/rotation and multiply scale; do not bake them
// a second time into the key.
mag::Pose authoredPose(const mag::Pose& base, const mag::Pose& shown, const mag::Pose& desired) {
    auto p = base;
    p.x += desired.x - shown.x;
    p.y += desired.y - shown.y;
    p.rotation += desired.rotation - shown.rotation;
    if (std::abs(shown.scaleX) > 1e-6f) {
        p.scaleX *= desired.scaleX / shown.scaleX;
    }
    if (std::abs(shown.scaleY) > 1e-6f) {
        p.scaleY *= desired.scaleY / shown.scaleY;
    }
    return p;
}
void restoreDragPose(mag::Target target, const mag::Pose& base, bool wasHidden) {
    if (wasHidden && !target.bone) {
        std::erase_if(model.frames[frameIndex].sprites,
                      [&](const auto& e) { return e.sprite == target.index; });
    } else {
        setPreviewPose(target, base);
    }
}
void toggleArtwork(mag::Target picked) {
    auto list = GetDlgItem(mainWindow, SpriteList);
    const auto row = static_cast<int>(model.sprites.size()) - 1 - static_cast<int>(picked.index);
    if (renameBone) {
        SendMessageW(list, LB_SETSEL, FALSE, -1);
    }
    renameBone = false;
    const bool wasSelected = SendMessageW(list, LB_GETSEL, row, 0) > 0;
    SendMessageW(list, LB_SETSEL, !wasSelected, row);
    SendMessageW(list, LB_SETCARETINDEX, row, FALSE);
    const auto primary = selection(SpriteList);
    spriteIndex = primary < 0 ? -1 : static_cast<int>(model.sprites.size()) - 1 - primary;
    if (spriteIndex >= 0) {
        atlasIndex = model.sprites[spriteIndex].atlas;
        set(NameField, wide(model.sprites[spriteIndex].name));
    } else {
        set(NameField, L"");
    }
    if (scenePage != 1) {
        scenePage = 1;
        relayout();
    }
    refreshLists();
    refreshTimeline();
}

struct GroupBounds {
    float left, top, right, bottom;
    PointF center() const {
        return {(left + right) / 2, (top + bottom) / 2};
    }
};
std::optional<GroupBounds> groupBounds(const mag::Frame& frame,
                                       const std::vector<mag::Target>& targets) {
    auto joints = worldBones(frame);
    GroupBounds b{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                  -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    unsigned count = 0;
    for (const auto& entry : frame.sprites) {
        if (std::none_of(targets.begin(), targets.end(),
                         [&](auto t) { return !t.bone && t.index == entry.sprite; })) {
            continue;
        }
        const auto& s = model.sprites[entry.sprite];
        auto m = transform(entry.pose);
        if (s.bone != mag::noBone) {
            m = compose(joints[s.bone], m);
        }
        for (float x : {-s.pivotX, float(s.crop.width) - s.pivotX}) {
            for (float y : {-s.pivotY, float(s.crop.height) - s.pivotY}) {
                const auto v = m.apply(x, y);
                b.left = std::min(b.left, v.X);
                b.right = std::max(b.right, v.X);
                b.top = std::min(b.top, v.Y);
                b.bottom = std::max(b.bottom, v.Y);
            }
        }
        ++count;
    }
    if (count == 0) {
        return {};
    }
    return b;
}
std::vector<BatchDrag> groupEntries(const mag::Frame& frame,
                                    const std::vector<mag::Target>& targets) {
    auto joints = worldBones(frame);
    std::vector<BatchDrag> entries;
    for (auto target : targets) {
        const auto shown = std::find_if(frame.sprites.begin(), frame.sprites.end(),
                                        [&](const auto& e) { return e.sprite == target.index; });
        if (shown == frame.sprites.end()) {
            continue;
        }
        const bool hidden = !mag::poseAt(model, target, frameIndex);
        auto original = editablePose(target, shown->pose);
        if (!original) {
            continue;
        }
        const auto& sprite = model.sprites[target.index];
        Affine parent = sprite.bone == mag::noBone ? Affine{} : joints[sprite.bone];
        if (std::abs(parent.a * parent.d - parent.b * parent.c) > 1e-6f) {
            entries.push_back({target, *original, *original, parent, shown->pose, hidden});
        }
    }
    return entries;
}
mag::Pose groupPose(const BatchDrag& e, PointF pivot, float angle, float sx, float sy,
                    PointF translation) {
    if (angle == 0 && sx == 1 && sy == 1 && translation.X == 0 && translation.Y == 0) {
        return e.original;
    }
    const float co = std::cos(angle), si = std::sin(angle);
    const Affine g{co * sx, si * sx, -si * sy, co * sy, 0, 0};
    auto world = compose(e.parent, transform(e.shown));
    const auto offset = g.apply(world.x - pivot.X, world.y - pivot.Y);
    auto local =
        e.parent.inverse(pivot.X + offset.X + translation.X, pivot.Y + offset.Y + translation.Y);
    auto result = e.shown;
    result.x = local.X;
    result.y = local.Y;
    if (angle == 0 && sx == 1 && sy == 1) {
        return authoredPose(e.original, e.shown, result);
    }
    // Convert transformed world axes back into each sprite's parent coordinates.
    // Pose has no shear channel; preserve X orientation and signed area for a
    // non-uniform world scale under differently rotated or scaled parents.
    const auto x = g.apply(world.a, world.b), y = g.apply(world.c, world.d);
    const auto ox = e.parent.inverse(e.parent.x + x.X, e.parent.y + x.Y);
    const auto oy = e.parent.inverse(e.parent.x + y.X, e.parent.y + y.Y);
    const float length = std::hypot(ox.X, ox.Y);
    const float sign = std::copysign(1.0f, e.shown.scaleX);
    if (length > 1e-6f) {
        const float a = std::atan2(ox.Y * sign, ox.X * sign);
        result.rotation += std::remainder(a - result.rotation, 2 * pi);
        result.scaleX = sign * std::clamp(length, 0.001f, 1000.0f);
        const float signedY = (ox.X * oy.Y - ox.Y * oy.X) / (sign * length);
        result.scaleY =
            std::copysign(std::clamp(std::abs(signedY), 0.001f, 1000.0f), e.shown.scaleY);
    }
    return authoredPose(e.original, e.shown, result);
}
} // namespace

std::vector<std::pair<mag::Target, mag::Pose>> groupSpriteTransform(float angle, float sx,
                                                                    float sy) {
    const auto targets = selectedSpriteTargets();
    const auto frame = previewFrame(frameIndex);
    auto bounds = groupBounds(frame, targets);
    std::vector<std::pair<mag::Target, mag::Pose>> result;
    if (bounds) {
        for (const auto& entry : groupEntries(frame, targets)) {
            result.emplace_back(entry.target,
                                groupPose(entry, bounds->center(), angle, sx, sy, {}));
        }
    }
    return result;
}
PointF canvasPoint(POINT p) {
    auto r = rigRect();
    return {(p.x - r.X) * model.width / r.Width, (p.y - r.Y) * model.height / r.Height};
}
PointF localPoint(mag::Target target, POINT p) {
    auto v = canvasPoint(p);
    auto parent = target.bone ? model.bones[target.index].parent : model.sprites[target.index].bone;
    if (parent != mag::noBone) {
        return worldBones(model.frames[frameIndex])[parent].inverse(v.X, v.Y);
    }
    return v;
}
void setPreviewPose(mag::Target target, const mag::Pose& p) {
    auto& f = model.frames[frameIndex];
    if (target.bone) {
        f.bones[target.index] = p;
    } else {
        for (auto& entry : f.sprites) {
            if (entry.sprite == target.index) {
                entry.pose = p;
                return;
            }
        }
        auto where = std::find_if(f.sprites.begin(), f.sprites.end(),
                                  [&](const auto& e) { return e.sprite > target.index; });
        f.sprites.insert(where, {target.index, p});
    }
}
bool opaqueAt(const mag::Sprite& s, float u, float v) {
    if (!std::isfinite(u) || !std::isfinite(v) || u < 0 || u >= 1 || v < 0 || v >= 1) {
        return false;
    }
    if (s.atlas >= sheets.size() || !sheets[s.atlas].bitmap) {
        return false;
    }
    auto x = s.crop.x + std::min(s.crop.width - 1, static_cast<std::uint32_t>(u * s.crop.width));
    auto y = s.crop.y + std::min(s.crop.height - 1, static_cast<std::uint32_t>(v * s.crop.height));
    const auto& pixels = sheets[s.atlas].pixels;
    return pixels[(std::size_t(y) * model.atlases[s.atlas].width + x) * 4 + 3] >= 8;
}
bool hitMesh(const mag::Frame& frame, const mag::SpritePose& entry, const mag::MeshBinding& mesh,
             PointF p) {
    auto verts = mag::meshVertices(model, frame, entry, mag::sampleMesh(mesh, frameIndex));
    const auto& sprite = model.sprites[entry.sprite];
    auto hit = [&](unsigned i, unsigned j, unsigned k) {
        auto a = verts[i], b = verts[j], c = verts[k];
        float d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
        if (std::abs(d) < 1e-7f) {
            return false;
        }
        float w1 = ((b.y - c.y) * (p.X - c.x) + (c.x - b.x) * (p.Y - c.y)) / d,
              w2 = ((c.y - a.y) * (p.X - c.x) + (a.x - c.x) * (p.Y - c.y)) / d, w3 = 1 - w1 - w2;
        return w1 >= 0 && w2 >= 0 && w3 >= 0 &&
               opaqueAt(sprite, w1 * a.u + w2 * b.u + w3 * c.u, w1 * a.v + w2 * b.v + w3 * c.v);
    };
    for (unsigned i = 0; i < mesh.divisions; ++i) {
        unsigned k = i * (mesh.rigid ? 4 : 2);
        if (hit(k, k + 1, k + 2) || hit(k + 1, k + 3, k + 2)) {
            return true;
        }
    }
    return false;
}
// A single geometry function is used for both drawing and hit-testing.
std::optional<TransformBox> transformBox(const mag::Frame& frame, const RectF& r) {
    if (playing || boneMode || ikMode ||
        (inspectorPage == 3 && SendDlgItemMessageW(mainWindow, MeshEdit, CB_GETCURSEL, 0, 0) > 0)) {
        return {};
    }
    auto preview = SendDlgItemMessageW(mainWindow, PreviewMode, CB_GETCURSEL, 0, 0);
    auto target = selectedTarget();
    if (!target || preview == 1 || (preview == 2 && !target->bone) || r.Width <= 0) {
        return {};
    }
    auto world = worldBones(frame);
    const auto batch = selectedSpriteTargets();
    if (!target->bone && batch.size() > 1) {
        if (auto b = groupBounds(frame, batch)) {
            TransformBox box{};
            box.target = *target;
            const float scale = r.Width / model.width;
            const auto center = b->center();
            const float hw = std::max((b->right - b->left) / 2, 18.0f / scale);
            const float hh = std::max((b->bottom - b->top) / 2, 18.0f / scale);
            const float l = center.X - hw, rt = center.X + hw;
            const float t = center.Y - hh, bt = center.Y + hh;
            box.localHandles = {PointF(l, t),         PointF(center.X, t), PointF(rt, t),
                                PointF(rt, center.Y), PointF(rt, bt),      PointF(center.X, bt),
                                PointF(l, bt),        PointF(l, center.Y)};
            auto screen = [&](PointF q) { return PointF(r.X + q.X * scale, r.Y + q.Y * scale); };
            for (unsigned j = 0; j < 8; ++j) {
                box.handles[j] = screen(box.localHandles[j]);
            }
            box.center = box.pivot = screen(center);
            box.rotation = {box.handles[1].X, box.handles[1].Y - 24};
            return box;
        }
    }
    mag::Pose pose;
    std::uint32_t parent = mag::noBone;
    float left, top, right, bottom;
    if (target->bone) {
        if (!rigOffsets()) {
            auto it = ikTracks.find(target->index);
            if (it != ikTracks.end() && sampledFoot(it->second, frameIndex)) {
                return {};
            }
        }
        if (target->index >= model.bones.size()) {
            return {};
        }
        pose = frame.bones[target->index];
        parent = model.bones[target->index].parent;
        left = top = -1;
        right = bottom = 1;
    } else {
        if (target->index >= model.sprites.size()) {
            return {};
        }
        const mag::SpritePose* entry = nullptr;
        for (const auto& p : frame.sprites) {
            if (p.sprite == target->index) {
                entry = &p;
                break;
            }
        }
        if (!entry) {
            return {};
        }
        const auto& s = model.sprites[target->index];
        pose = entry->pose;
        parent = s.bone;
        left = -s.pivotX;
        top = -s.pivotY;
        right = left + s.crop.width;
        bottom = top + s.crop.height;
    }
    TransformBox box{};
    box.target = *target;
    box.parent = parent == mag::noBone ? Affine{} : world[parent];
    box.poseWorld = compose(box.parent, transform(pose));
    float scale = r.Width / model.width;
    float ax = std::hypot(box.poseWorld.a, box.poseWorld.b) * scale,
          ay = std::hypot(box.poseWorld.c, box.poseWorld.d) * scale;
    if (ax < 1e-5f || ay < 1e-5f) {
        return {};
    }
    float cx = (left + right) / 2, cy = (top + bottom) / 2;
    float hw = std::max((right - left) / 2, (target->bone ? 27.0f : 18.0f) / ax);
    float hh = std::max((bottom - top) / 2, (target->bone ? 27.0f : 18.0f) / ay);
    left = cx - hw;
    right = cx + hw;
    top = cy - hh;
    bottom = cy + hh;
    box.localHandles = {PointF(left, top),    PointF(cx, top),       PointF(right, top),
                        PointF(right, cy),    PointF(right, bottom), PointF(cx, bottom),
                        PointF(left, bottom), PointF(left, cy)};
    auto screen = [&](PointF p) {
        auto q = box.poseWorld.apply(p.X, p.Y);
        return PointF(r.X + q.X * scale, r.Y + q.Y * scale);
    };
    for (unsigned i = 0; i < 8; ++i) {
        box.handles[i] = screen(box.localHandles[i]);
    }
    box.center = screen({cx, cy});
    box.pivot = screen({0, 0});
    auto mid = box.handles[1];
    float dx = mid.X - box.center.X, dy = mid.Y - box.center.Y;
    float length = std::max(1.0f, std::hypot(dx, dy));
    box.rotation = {mid.X + dx / length * 24, mid.Y + dy / length * 24};
    return box;
}
int hitTransform(const TransformBox& box, POINT point) {
    auto distance = [&](PointF p) { return std::hypot(point.x - p.X, point.y - p.Y); };
    if (distance(box.rotation) <= 9) {
        return 9;
    }
    int best = -1;
    float nearest = 8;
    for (int i = 0; i < 8; ++i) {
        float d = distance(box.handles[i]);
        if (d < nearest) {
            nearest = d;
            best = i;
        }
    }
    if (best >= 0) {
        return best;
    }
    if (distance(box.center) <= 8) {
        return 8;
    }
    return -1;
}
mag::Pose resizePose(const mag::Pose& original, PointF handle, PointF anchor, int axisX, int axisY,
                     PointF delta, bool uniform) {
    auto out = original;
    float co = std::cos(original.rotation), si = std::sin(original.rotation);
    float dx = co * delta.X + si * delta.Y, dy = -si * delta.X + co * delta.Y;
    float spanX = handle.X - anchor.X, spanY = handle.Y - anchor.Y;
    float sx = original.scaleX, sy = original.scaleY;
    if (axisX && std::abs(spanX) > 1e-6f) {
        sx += dx / spanX;
    }
    if (axisY && std::abs(spanY) > 1e-6f) {
        sy += dy / spanY;
    }
    if (uniform) {
        float vx = axisX ? spanX * original.scaleX : 0, vy = axisY ? spanY * original.scaleY : 0;
        float f = std::clamp(1 + (dx * vx + dy * vy) / std::max(1e-8f, vx * vx + vy * vy), 0.001f,
                             100.0f);
        sx = original.scaleX * f;
        sy = original.scaleY * f;
    }
    auto limit = [](float value, float start) {
        return std::copysign(std::clamp(value * std::copysign(1.0f, start), 0.001f, 1000.0f),
                             start);
    };
    out.scaleX = axisX || uniform ? limit(sx, original.scaleX) : original.scaleX;
    out.scaleY = axisY || uniform ? limit(sy, original.scaleY) : original.scaleY;
    auto fixed = transform(original).apply(anchor.X, anchor.Y),
         after = transform(out).apply(anchor.X, anchor.Y);
    out.x += fixed.X - after.X;
    out.y += fixed.Y - after.Y;
    return out;
}
void drawTransformBox(Graphics& g, const TransformBox& box) {
    auto saved = g.Save();
    g.ResetTransform();
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    Pen outline(Color(255, 90, 218, 231), 1.5f), edge(Color(255, 17, 30, 39), 1.5f);
    SolidBrush fill(Color(255, 232, 246, 249)), accent(Color(255, 79, 206, 221)),
        dark(Color(255, 25, 42, 52));
    PointF corners[] = {box.handles[0], box.handles[2], box.handles[4], box.handles[6]};
    g.DrawPolygon(&outline, corners, 4);
    g.DrawLine(&outline, box.handles[1], box.rotation);
    for (unsigned i = 0; i < 8; ++i) {
        auto p = box.handles[i];
        g.FillRectangle(i % 2 ? &accent : &fill, p.X - 4.5f, p.Y - 4.5f, 9.0f, 9.0f);
        g.DrawRectangle(&edge, p.X - 4.5f, p.Y - 4.5f, 9.0f, 9.0f);
    }
    auto p = box.rotation;
    g.FillEllipse(&accent, p.X - 7, p.Y - 7, 14.0f, 14.0f);
    g.DrawEllipse(&edge, p.X - 7, p.Y - 7, 14.0f, 14.0f);
    Pen glyph(Color(255, 20, 45, 55), 1.7f);
    g.DrawArc(&glyph, p.X - 4, p.Y - 4, 8.0f, 8.0f, 35.0f, 285.0f);
    PointF arrow[] = {PointF(p.X + 4, p.Y - 3), PointF(p.X + 1, p.Y - 4), PointF(p.X + 3, p.Y)};
    g.FillPolygon(&dark, arrow, 3);
    p = box.center;
    g.FillRectangle(&accent, p.X - 6, p.Y - 6, 12.0f, 12.0f);
    g.DrawRectangle(&edge, p.X - 6, p.Y - 6, 12.0f, 12.0f);
    g.DrawLine(&glyph, p.X - 4, p.Y, p.X + 4, p.Y);
    g.DrawLine(&glyph, p.X, p.Y - 4, p.X, p.Y + 4);
    if (std::hypot(box.pivot.X - p.X, box.pivot.Y - p.Y) > 10) {
        p = box.pivot;
        Pen pivotPen(Color(255, 248, 190, 80), 1.5f);
        g.DrawEllipse(&pivotPen, p.X - 4, p.Y - 4, 8.0f, 8.0f);
        g.DrawLine(&pivotPen, p.X - 7, p.Y, p.X + 7, p.Y);
        g.DrawLine(&pivotPen, p.X, p.Y - 7, p.X, p.Y + 7);
    }
    g.Restore(saved);
}
// A central body endpoint (e.g. neck at the top of the torso) is a handle
// for the incoming body segment. Knee/foot joints remain independent.
bool independentLimbJoint(std::uint32_t joint) {
    const auto& name = model.bones.at(joint).name;
    if (std::any_of(meshes.begin(), meshes.end(),
                    [&](const auto& mesh) { return mesh.rigid && mesh.secondBone == name; })) {
        return true;
    }
    for (const auto& [tip, keys] : ikTracks) {
        if (tip >= model.bones.size()) {
            continue;
        }
        auto knee = model.bones[tip].parent;
        if (joint == tip || joint == knee) {
            return true;
        }
        if (knee != mag::noBone && model.bones[knee].parent == joint) {
            return true;
        }
    }
    return false;
}
bool bodyEndpoint(std::uint32_t joint) {
    auto parent = model.bones.at(joint).parent;
    if (parent == mag::noBone || independentLimbJoint(joint)) {
        return false;
    }
    // A joint ending a body segment and beginning the next segment is not a
    // terminal head/hand handle. Do not infer a body role from arbitrary names.
    return std::any_of(model.bones.begin(), model.bones.end(),
                       [&](const auto& b) { return b.parent == joint; }) &&
           std::any_of(model.sprites.begin(), model.sprites.end(),
                       [&](const auto& art) { return art.bone == parent; });
}
// A terminal artwork joint at the end of an otherwise empty connector is
// a lever for that connector (e.g. the head tip rotates about the neck).
// Do not redirect a joint attached directly to the master or an IK limb.
bool terminalArtworkEndpoint(std::uint32_t joint) {
    auto parent = model.bones.at(joint).parent;
    if (parent == mag::noBone || model.bones[parent].parent == mag::noBone ||
        independentLimbJoint(joint) || independentLimbJoint(parent)) {
        return false;
    }
    if (std::any_of(model.bones.begin(), model.bones.end(),
                    [&](const auto& b) { return b.parent == joint; })) {
        return false;
    }
    if (std::count_if(model.bones.begin(), model.bones.end(),
                      [&](const auto& b) { return b.parent == parent; }) != 1) {
        return false;
    }
    if (std::any_of(model.sprites.begin(), model.sprites.end(),
                    [&](const auto& art) { return art.bone == parent; })) {
        return false;
    }
    return std::any_of(model.sprites.begin(), model.sprites.end(),
                       [&](const auto& art) { return art.bone == joint; });
}
bool beginDrag(POINT point, bool manualBoneMove) {
    auto r = rigRect();
    if (!PtInRect(&rigView, point)) {
        return false;
    }
    auto v = canvasPoint(point);
    auto filter = SendDlgItemMessageW(mainWindow, SelectionFilter, CB_GETCURSEL, 0, 0);
    const auto frame = previewFrame(frameIndex);
    auto world = worldBones(frame);
    std::optional<mag::Target> target;
    int handleMode = 0;
    const bool editOffsets = rigOffsets();
    const auto mode = SendDlgItemMessageW(mainWindow, GizmoMode, CB_GETCURSEL, 0, 0);
    const bool moveBone = editOffsets || mode == 4;
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool spriteModifier = (ctrl || shift) && !renameBone && spriteIndex >= 0 && filter != 2;
    pendingShiftToggle.reset();
    movedSinceDown = false;
    moveStart = v;
    moveLock = 0;
    bool jointHit = false;
    auto box = transformBox(frame, r);
    int hit = -1;
    if (box && !(GetKeyState(VK_MENU) & 0x8000) && (box->target.bone ? filter != 1 : filter != 2)) {
        hit = hitTransform(*box, point);
        if (hit >= 0) {
            target = box->target;
            handleMode = hit == 9 ? 1 : hit == 8 ? 3 : 4;
            jointHit = target->bone && hit == 8;
        }
    }
    // A real joint must win over an unrelated overlapping transform handle.
    const bool groupHandle =
        hit >= 0 && box && !box->target.bone && selectedSpriteTargets().size() > 1;
    if (!groupHandle && filter != 1 && (!spriteModifier || manualBoneMove) &&
        !(GetKeyState(VK_MENU) & 0x8000)) {
        float best = 10;
        for (std::uint32_t i = 0; i < world.size(); ++i) {
            const float distance =
                std::hypot(point.x - (r.X + world[i].x * r.Width / model.width),
                           point.y - (r.Y + world[i].y * r.Height / model.height));
            // Ignore hidden coincident IK helper joints unless explicitly selected.
            auto parent = model.bones[i].parent;
            bool hidden =
                parent != mag::noBone &&
                std::hypot((world[i].x - world[parent].x) * r.Width / model.width,
                           (world[i].y - world[parent].y) * r.Height / model.height) <= 5 &&
                (!renameBone || boneIndex != static_cast<int>(i));
            if (!hidden && distance < best) {
                if (target && target->bone && target->index == i && hit >= 0 && hit != 8) {
                    best = distance;
                    continue;
                }
                best = distance;
                target = mag::Target{true, i};
                jointHit = true;
                handleMode = 0;
                hit = -1;
            }
        }
        // Clicking a visible limb segment also selects its rotating parent.
        if (!target && !moveBone) {
            float best = 7.0f;
            for (std::uint32_t i = 0; i < world.size(); ++i) {
                auto parent = model.bones[i].parent;
                if (parent == mag::noBone) {
                    continue;
                }
                float ax = r.X + world[parent].x * r.Width / model.width,
                      ay = r.Y + world[parent].y * r.Height / model.height;
                float bx = r.X + world[i].x * r.Width / model.width,
                      by = r.Y + world[i].y * r.Height / model.height;
                float dx = bx - ax, dy = by - ay, len = dx * dx + dy * dy;
                if (len < 1) {
                    continue;
                }
                float u = std::clamp(((point.x - ax) * dx + (point.y - ay) * dy) / len, 0.0f, 1.0f);
                float d = std::hypot(point.x - ax - u * dx, point.y - ay - u * dy);
                if (d < best) {
                    best = d;
                    // A segment is controlled by its proximal bone. Only a rigid knee
                    // directly under the master is isolated, so the head/neck segment
                    // no longer silently redirects to the head joint.
                    bool isolatedKnee =
                        model.bones[parent].parent == mag::noBone && independentLimbJoint(i);
                    target = mag::Target{true, isolatedKnee ? i : parent};
                    handleMode = 1;
                }
            }
        }
    }
    if (!target && filter != 2) {
        for (auto it = frame.sprites.rbegin(); it != frame.sprites.rend(); ++it) {
            const auto& s = model.sprites[it->sprite];
            float opacity = it->pose.opacity;
            for (auto b = s.bone; b != mag::noBone; b = model.bones[b].parent) {
                opacity *= frame.bones[b].opacity;
            }
            if (opacity <= 0.005f) {
                continue;
            }
            auto mesh = std::find_if(meshes.begin(), meshes.end(), [&](const auto& m) {
                return m.sprite == s.name && mag::validMesh(model, m);
            });
            if (mesh != meshes.end()) {
                if (hitMesh(frame, *it, *mesh, v)) {
                    target = mag::Target{false, it->sprite};
                    break;
                }
                continue;
            }
            auto t = transform(it->pose);
            if (s.bone != mag::noBone) {
                t = compose(world[s.bone], t);
            }
            PointF p;
            try {
                p = t.inverse(v.X, v.Y);
            } catch (...) {
                continue;
            }
            if (opaqueAt(s, (p.X + s.pivotX) / s.crop.width, (p.Y + s.pivotY) / s.crop.height)) {
                target = mag::Target{false, it->sprite};
                break;
            }
        }
    }
    if (!target) {
        return false;
    }
    // Q translates the picked bone directly, including connected joints and gizmo handles.
    // Latch the gesture on mouse-down so releasing Q cannot switch to a parent rotation.
    const bool translateBone = manualBoneMove && target->bone;
    if (translateBone) {
        handleMode = 0;
    }
    const auto picked = *target;
    // Ctrl-click and Shift-click toggle sprites. On an already-selected sprite,
    // defer Shift's toggle until mouse-up so Shift-drag can constrain movement.
    auto list = GetDlgItem(mainWindow, SpriteList);
    const bool artworkClick = !picked.bone && (handleMode == 0 || handleMode == 3);
    if (artworkClick && (ctrl || shift)) {
        const auto row =
            static_cast<int>(model.sprites.size()) - 1 - static_cast<int>(picked.index);
        const bool selected = !renameBone && SendMessageW(list, LB_GETSEL, row, 0) > 0;
        if (ctrl || !selected) {
            toggleArtwork(picked);
            return true;
        }
        pendingShiftToggle = picked;
    }
    const auto previousBatch = selectedSpriteTargets();
    const bool keepBatch =
        !picked.bone && std::any_of(previousBatch.begin(), previousBatch.end(),
                                    [&](auto t) { return t.index == picked.index; });
    if (!keepBatch) {
        SendMessageW(list, LB_SETSEL, FALSE, -1);
    } else {
        SendMessageW(list, LB_SETCARETINDEX,
                     static_cast<int>(model.sprites.size()) - 1 - static_cast<int>(picked.index),
                     FALSE);
    }
    const bool localRotation = (GetKeyState(VK_CONTROL) & 0x8000) ||
                               SendDlgItemMessageW(mainWindow, GizmoMode, CB_GETCURSEL, 0, 0) == 1;
    if (!moveBone && !translateBone) {
        // Keep selection on the actual joint. A torso endpoint is a lever for
        // its incoming body segment; knees and terminal joints rotate locally.
        // Ctrl explicitly requests local joint rotation even at a torso endpoint.
        if (jointHit && target->bone && smartTranslationDriver(target->index)) {
            handleMode = 0;
        } else if (jointHit && target->bone && smartPhysicalDriver(target->index)) {
            handleMode = 5;
        } else if (jointHit && target->bone && model.bones[target->index].parent != mag::noBone) {
            auto parent = model.bones[target->index].parent;
            if (!localRotation &&
                (bodyEndpoint(target->index) || terminalArtworkEndpoint(target->index))) {
                const auto& a = world[parent];
                const auto& b = world[target->index];
                if (std::hypot(a.x - b.x, a.y - b.y) > 0.001f) {
                    target = mag::Target{true, parent};
                    handleMode = 1;
                } else {
                    handleMode = 5;
                }
            } else {
                handleMode = 5;
            }
        }
        // Artwork retains its own animated local transform, even when bound to a bone.
        // The inverse parent transform below makes canvas movement parent-relative.
    }
    if (target->bone) {
        dragShown = frame.bones[target->index];
    } else {
        auto shown = std::find_if(frame.sprites.begin(), frame.sprites.end(),
                                  [&](const auto& e) { return e.sprite == target->index; });
        if (shown == frame.sprites.end()) {
            return false;
        }
        dragShown = shown->pose;
    }
    dragWasHidden = !mag::poseAt(model, *target, frameIndex);
    auto pose = editablePose(*target, dragShown);
    if (!pose) {
        return false;
    }
    auto parent =
        target->bone ? model.bones[target->index].parent : model.sprites[target->index].bone;
    dragParent = parent == mag::noBone ? Affine{} : world[parent];
    dragLocal = dragParent.inverse(v.X, v.Y);
    dragOriginal = dragPreview = *pose;
    dragAxisX = dragAxisY = 0;
    dragAngleSum = 0;
    dragLastAngle = std::atan2(dragLocal.Y - dragShown.y, dragLocal.X - dragShown.x);
    if (handleMode == 4) {
        dragHandleLocal = box->localHandles[hit];
        const auto opposite = box->localHandles[(hit + 4) % 8];
        dragCenterLocal = PointF((dragHandleLocal.X + opposite.X) * 0.5f,
                                 (dragHandleLocal.Y + opposite.Y) * 0.5f);
        dragAnchorLocal = target->bone && !moveBone ? PointF(0, 0) : opposite;
        dragAxisX = hit != 1 && hit != 5;
        dragAxisY = hit != 3 && hit != 7;
    }
    dragTransform = translateBone ? 0
                    : handleMode  ? handleMode
                    : moveBone    ? 0
                    : ctrl        ? 2
                                  : static_cast<int>(std::clamp<LRESULT>(mode, 0, 2));
    if (!moveBone && !translateBone && target->bone && !smartTranslationDriver(target->index) &&
        model.bones[target->index].parent != mag::noBone &&
        (dragTransform == 0 || dragTransform == 3)) {
        dragTransform = 1;
    }
    batchDrag.clear();
    if (keepBatch && previousBatch.size() > 1 && !target->bone) {
        if (auto bounds = groupBounds(frame, previousBatch)) {
            batchDrag = groupEntries(frame, previousBatch);
            batchCenter = bounds->center();
            batchStart = v;
            if (dragTransform == 4 && box && hit >= 0 && hit < 8) {
                batchHandle = box->localHandles[hit];
                batchAnchor = box->localHandles[(hit + 4) % 8];
            }
            dragLastAngle = std::atan2(v.Y - batchCenter.Y, v.X - batchCenter.X);
            dragAngleSum = 0;
        }
    }
    dragTarget = target;
    // Select the actual hit, even when a joint drag drives its incoming bone.
    const auto selectionTarget = picked;
    renameBone = selectionTarget.bone;
    if (renameBone) {
        boneIndex = selectionTarget.index;
        set(NameField, wide(model.bones[boneIndex].name));
    } else {
        spriteIndex = selectionTarget.index;
        atlasIndex = model.sprites[spriteIndex].atlas;
        if (model.sprites[spriteIndex].bone != mag::noBone) {
            boneIndex = static_cast<int>(model.sprites[spriteIndex].bone);
        }
        set(NameField, wide(model.sprites[spriteIndex].name));
    }
    if (scenePage != (selectionTarget.bone ? 2 : 1)) {
        scenePage = selectionTarget.bone ? 2 : 1;
        relayout();
    }
    refreshLists();
    refreshTimeline();
    SetCapture(mainWindow);
    return true;
}
void moveDrag(POINT point) {
    if (!dragTarget) {
        return;
    }
    auto v = canvasPoint(point);
    const auto zoom = rigRect().Width / model.width;
    const float dx = v.X - moveStart.X, dy = v.Y - moveStart.Y;
    if (std::hypot(dx, dy) * zoom >= 3.0f) {
        movedSinceDown = true;
    }
    if (pendingShiftToggle && !movedSinceDown) {
        return;
    }
    if (dragTransform == 0 || dragTransform == 3) {
        if (GetKeyState(VK_SHIFT) & 0x8000) {
            if (!moveLock && std::hypot(dx, dy) * zoom >= 3.0f) {
                moveLock = std::abs(dx) >= std::abs(dy) ? 1 : 2;
            }
            if (moveLock == 1) {
                v.Y = moveStart.Y;
            } else if (moveLock == 2) {
                v.X = moveStart.X;
            } else {
                v = moveStart;
            }
        } else {
            moveLock = 0;
        }
    }
    auto local = dragParent.inverse(v.X, v.Y);
    if (!batchDrag.empty()) {
        float angle = 0, sx = 1, sy = 1;
        PointF pivot = batchCenter, delta{};
        if (dragTransform == 1) {
            if (std::hypot(v.X - pivot.X, v.Y - pivot.Y) < 0.001f) {
                return;
            }
            const float a = std::atan2(v.Y - pivot.Y, v.X - pivot.X);
            dragAngleSum += std::remainder(a - dragLastAngle, 2 * pi);
            dragLastAngle = a;
            angle = dragAngleSum;
            if (GetKeyState(VK_SHIFT) & 0x8000) {
                angle = std::round(angle / (pi / 12)) * (pi / 12);
            }
        } else if (dragTransform == 2) {
            sx = sy = std::clamp(
                std::hypot(v.X - pivot.X, v.Y - pivot.Y) /
                    std::max(1.0f, std::hypot(batchStart.X - pivot.X, batchStart.Y - pivot.Y)),
                0.001f, 100.0f);
        } else if (dragTransform == 4) {
            pivot = (GetKeyState(VK_CONTROL) & 0x8000) ? batchCenter : batchAnchor;
            const float x = batchHandle.X - pivot.X, y = batchHandle.Y - pivot.Y;
            const float dx = v.X - batchStart.X, dy = v.Y - batchStart.Y;
            if (dragAxisX && std::abs(x) > 1e-6f) {
                sx = std::clamp(1 + dx / x, 0.001f, 100.0f);
            }
            if (dragAxisY && std::abs(y) > 1e-6f) {
                sy = std::clamp(1 + dy / y, 0.001f, 100.0f);
            }
            if (GetKeyState(VK_SHIFT) & 0x8000) {
                const float ax = dragAxisX ? x : 0, ay = dragAxisY ? y : 0;
                sx = sy = std::clamp(1 + (dx * ax + dy * ay) / std::max(1e-8f, ax * ax + ay * ay),
                                     0.001f, 100.0f);
            }
        } else {
            delta = {v.X - batchStart.X, v.Y - batchStart.Y};
        }
        for (auto& entry : batchDrag) {
            entry.preview = groupPose(entry, pivot, angle, sx, sy, delta);
            setPreviewPose(entry.target, entry.preview);
        }
        repaint();
        return;
    }
    auto desired = dragShown;
    if (dragTransform == 5) {
        const auto r = rigRect();
        const float pixels = (local.X - dragLocal.X) * r.Width / model.width;
        desired.rotation += pixels * 0.025f;
        if (GetKeyState(VK_SHIFT) & 0x8000) {
            desired.rotation = std::round(desired.rotation / (pi / 12)) * (pi / 12);
        }
    } else if (dragTransform == 1) {
        auto angle = std::atan2(local.Y - dragShown.y, local.X - dragShown.x);
        if (std::hypot(local.X - dragShown.x, local.Y - dragShown.y) < 0.001f) {
            return;
        }
        dragAngleSum += std::remainder(angle - dragLastAngle, 2 * pi);
        dragLastAngle = angle;
        desired.rotation += dragAngleSum;
        if (GetKeyState(VK_SHIFT) & 0x8000) {
            desired.rotation = std::round(desired.rotation / (pi / 12)) * (pi / 12);
        }
    } else if (dragTransform == 4) {
        // Ctrl anchors the resize at the box center, not the sprite's possibly
        // off-center pivot. Evaluate modifiers every move so they can change mid-drag.
        const auto anchor = (GetKeyState(VK_CONTROL) & 0x8000) ? dragCenterLocal : dragAnchorLocal;
        desired = resizePose(dragShown, dragHandleLocal, anchor, dragAxisX, dragAxisY,
                             {local.X - dragLocal.X, local.Y - dragLocal.Y},
                             (GetKeyState(VK_SHIFT) & 0x8000) != 0);
    } else if (dragTransform == 2) {
        auto a = std::hypot(dragLocal.X - dragShown.x, dragLocal.Y - dragShown.y);
        auto b = std::hypot(local.X - dragShown.x, local.Y - dragShown.y);
        auto factor = std::clamp(b / std::max(a, 1.0f), 0.01f, 100.0f);
        desired.scaleX *= factor;
        desired.scaleY *= factor;
    } else {
        desired.x += local.X - dragLocal.X;
        desired.y += local.Y - dragLocal.Y;
    }
    dragPreview = authoredPose(dragOriginal, dragShown, desired);
    setPreviewPose(*dragTarget, dragPreview);
    repaint();
}
void finishDrag(bool commit) {
    if (!dragTarget) {
        return;
    }
    auto target = *dragTarget;
    dragTarget.reset();
    if (pendingShiftToggle && !movedSinceDown) {
        auto picked = *pendingShiftToggle;
        pendingShiftToggle.reset();
        batchDrag.clear();
        if (commit) {
            toggleArtwork(picked);
        }
        repaint();
        return;
    }
    pendingShiftToggle.reset();
    if (!batchDrag.empty()) {
        std::vector<std::pair<mag::Target, mag::Pose>> poses;
        for (const auto& entry : batchDrag) {
            restoreDragPose(entry.target, entry.original, entry.wasHidden);
            if (commit &&
                (entry.preview.x != entry.original.x || entry.preview.y != entry.original.y ||
                 entry.preview.rotation != entry.original.rotation ||
                 entry.preview.scaleX != entry.original.scaleX ||
                 entry.preview.scaleY != entry.original.scaleY)) {
                poses.emplace_back(entry.target, entry.preview);
            }
        }
        batchDrag.clear();
        writeSpriteBatch(poses);
        repaint();
        return;
    }
    restoreDragPose(target, dragOriginal, dragWasHidden);
    if (commit &&
        (dragOriginal.x != dragPreview.x || dragOriginal.y != dragPreview.y ||
         dragOriginal.rotation != dragPreview.rotation ||
         dragOriginal.scaleX != dragPreview.scaleX || dragOriginal.scaleY != dragPreview.scaleY)) {
        writeKey(target, dragPreview);
        status(L"Key saved at frame " + std::to_wstring(frameIndex + 1) + L".");
        if (target.bone) {
            bool attached = false;
            for (const auto& sprite : model.sprites) {
                for (auto b = sprite.bone; b != mag::noBone; b = model.bones[b].parent) {
                    if (b == target.index) {
                        attached = true;
                        break;
                    }
                }
            }
            if (!attached && !smartPhysicalDriver(target.index)) {
                status(L"No sprites attached.");
            }
        }
    } else {
        repaint();
    }
}

} // namespace magwin
