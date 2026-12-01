#include "editor_internal.hpp"

namespace magwin {
std::optional<mag::Pose> sampledFoot(const mag::KeyTrack& keys, std::size_t frame) {
    auto next = keys.upper_bound(frame);
    if (next == keys.begin()) {
        return {};
    }
    auto prev = std::prev(next);
    if (!prev->second) {
        return {};
    }
    auto p = *prev->second;
    if (next != keys.end() && next->second) {
        auto v = mag::sampleSegment(keys, prev, next, frame);
        p.x = v.x;
        p.y = v.y;
    }
    return p;
}
void pinSelectedFoot(std::optional<PointF> position) {
    if (boneIndex < 0 || !renameBone) {
        throw std::runtime_error("Select the foot end joint in the Bones list.");
    }
    auto next = savedProject();
    auto& c = next.clips[next.active];
    auto tipName = c.animation.bones[boneIndex].name;
    auto oldCount = c.animation.bones.size();
    auto tip = mag::prepareFootChain(c, static_cast<std::uint32_t>(boneIndex), frameIndex);
    if (c.sharedRig && c.animation.bones.size() != oldCount) {
        // Rebase each linked clip in its own reference pose instead of copying local offsets
        // blindly.
        for (std::size_t i = 0; i < next.clips.size(); ++i) {
            if (i != next.active && next.clips[i].sharedRig) {
                auto& other = next.clips[i];
                auto it = std::find_if(other.animation.bones.begin(), other.animation.bones.end(),
                                       [&](const auto& b) { return b.name == tipName; });
                if (it == other.animation.bones.end()) {
                    throw std::runtime_error("Linked clip is missing the foot joint.");
                }
                mag::prepareFootChain(
                    other, static_cast<std::uint32_t>(it - other.animation.bones.begin()),
                    std::min<std::size_t>(frameIndex, other.animation.frames.size() - 1));
                if (other.animation.bones.size() != c.animation.bones.size()) {
                    throw std::runtime_error("Linked clips need matching leg hierarchies. Unlink "
                                             "before changing this rig.");
                }
                for (std::size_t j = 0; j < c.animation.bones.size(); ++j) {
                    if (other.animation.bones[j].name != c.animation.bones[j].name ||
                        other.animation.bones[j].parent != c.animation.bones[j].parent) {
                        throw std::runtime_error(
                            "Linked leg hierarchy differs. Unlink before changing this rig.");
                    }
                }
            }
        }
    }
    auto sample = mag::constrainedFrame(c.animation, frameIndex, c.ik);
    auto p = mag::footTarget(c.animation, sample, tip);
    if (position) {
        p.x = position->X;
        p.y = position->Y;
    }
    // Pin from the current frame onwards, with independent world-space coordinates.
    c.ik[tip][frameIndex] = p;
    c.ik[tip].curves[frameIndex] = {mag::Ease::SmoothBezier};
    (void)mag::constrainedFrame(c.animation, frameIndex, c.ik);
    mag::syncSharedRig(next, next.active);
    remember();
    project = std::move(next);
    activateClip(project.active, true);
    for (int i = 0; i < static_cast<int>(model.bones.size()); ++i) {
        if (model.bones[i].name == tipName) {
            boneIndex = i;
        }
    }
    renameBone = true;
    enterPoseMode();
    refreshLists();
    refreshTimeline();
    dirty = true;
    status(L"Foot pinned in stage space. Drag its gold target; move master to bend the leg.");
}
void applyIK(POINT point) {
    auto r = rigRect();
    PointF pos{(point.x - r.X) * model.width / r.Width, (point.y - r.Y) * model.height / r.Height};
    pinSelectedFoot(pos);
}
bool beginFootDrag(POINT p) {
    if (boneMode || rigOffsets() ||
        (inspectorPage == 3 && SendDlgItemMessageW(mainWindow, MeshEdit, CB_GETCURSEL, 0, 0) > 0) ||
        SendDlgItemMessageW(mainWindow, PreviewMode, CB_GETCURSEL, 0, 0) != 0) {
        return false;
    }
    auto r = rigRect();
    int closest = -1;
    float distance = 12;
    for (const auto& [tip, keys] : ikTracks) {
        if (auto target = sampledFoot(keys, frameIndex)) {
            float d = std::hypot(p.x - r.X - target->x * r.Width / model.width,
                                 p.y - r.Y - target->y * r.Height / model.height);
            if (d < distance) {
                closest = static_cast<int>(tip);
                distance = d;
                footStart = *target;
            }
        }
    }
    if (closest < 0) {
        return false;
    }
    footDrag = closest;
    footBefore = ikTracks[closest];
    footPreview = footStart;
    footMouse = PointF((p.x - r.X) * model.width / r.Width, (p.y - r.Y) * model.height / r.Height);
    boneIndex = closest;
    renameBone = true;
    ikMode = false;
    refreshLists();
    refreshTimeline();
    SetCapture(mainWindow);
    return true;
}
void moveFootDrag(POINT point) {
    if (footDrag < 0) {
        return;
    }
    auto r = rigRect();
    footPreview = footStart;
    footPreview.x += (point.x - r.X) * model.width / r.Width - footMouse.X;
    footPreview.y += (point.y - r.Y) * model.height / r.Height - footMouse.Y;
    auto& k = ikTracks[footDrag];
    k[frameIndex] = footPreview;
    if (!footBefore.contains(frameIndex)) {
        auto it = footBefore.upper_bound(frameIndex);
        if (it != footBefore.begin()) {
            k.curves[frameIndex] = footBefore.curve(std::prev(it)->first);
        }
    }
    repaint();
}
void finishFootDrag(bool commit) {
    if (footDrag < 0) {
        return;
    }
    auto id = footDrag;
    footDrag = -1;
    ikTracks[id] = std::move(footBefore);
    if (commit && (footPreview.x != footStart.x || footPreview.y != footStart.y)) {
        auto keys = ikTracks[id];
        auto it = keys.upper_bound(frameIndex);
        if (!keys.contains(frameIndex) && it != keys.begin()) {
            keys.curves[frameIndex] = keys.curve(std::prev(it)->first);
        }
        keys[frameIndex] = footPreview;
        auto next = ikTracks;
        next[id] = keys;
        (void)mag::constrainedFrame(model, frameIndex, next);
        remember();
        ikTracks[id] = std::move(keys);
        dirty = true;
        refreshTimeline();
        status(L"Foot target key recorded.");
    } else {
        repaint();
    }
}
void flipFootBend() {
    if (boneIndex < 0) {
        return;
    }
    auto it = ikTracks.find(boneIndex);
    if (it == ikTracks.end()) {
        return;
    }
    auto p = sampledFoot(it->second, frameIndex);
    if (!p) {
        return;
    }
    remember();
    p->opacity = p->opacity > 0.5f ? 0 : 1;
    it->second[frameIndex] = *p;
    dirty = true;
    refreshTimeline();
    status(L"IK bend direction flipped.");
}
void releaseIK() {
    if (boneIndex < 0 || !ikTracks.contains(static_cast<std::uint32_t>(boneIndex))) {
        return;
    }
    remember();
    auto& keys = ikTracks[static_cast<std::uint32_t>(boneIndex)];
    keys[frameIndex] = std::nullopt;
    dirty = true;
    refreshTimeline();
    status(L"IK released from current frame until next target key.");
}
mag::Frame previewFrame(std::size_t frame) {
    try {
        auto f = mag::constrainedFrame(model, frame, ikTracks);
        mag::applyFollows(model, f, follows);
        return f;
    } catch (const std::exception&) {
        auto f = model.frames.at(frame);
        mag::applyFollows(model, f, follows);
        return f;
    }
}


} // namespace magwin
