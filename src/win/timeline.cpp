#include "editor_internal.hpp"
#include <set>

namespace magwin {
namespace {
int pendingSingleRow = -1, pendingSingleFrame = -1;
using Cell = std::pair<int, int>; // row, frame
using Cells = std::set<Cell>;
Cells explicitKeys, gestureBase;
bool explicitSelection = false, addingKeys = false;
int gestureRow = -1, gestureFrame = -1;
bool gestureDragged = false, gestureToggle = false;
std::array<int, 4> selectionBounds{};
bool hasExplicitSelection() {
    return explicitSelection &&
           selectionBounds ==
               std::array<int, 4>{dopeFirstRow, dopeLastRow, dopeFirstFrame, dopeLastFrame};
}
bool selectedCell(int row, int frame) {
    if (hasExplicitSelection()) {
        return explicitKeys.contains({row, frame});
    }
    return dopeFirstRow >= 0 && row >= std::min(dopeFirstRow, dopeLastRow) &&
           row <= std::max(dopeFirstRow, dopeLastRow) &&
           frame >= std::min(dopeFirstFrame, dopeLastFrame) &&
           frame <= std::max(dopeFirstFrame, dopeLastFrame);
}
void resetExplicitSelection() {
    explicitSelection = addingKeys = false;
    explicitKeys.clear();
    gestureBase.clear();
}
void syncExplicitBounds() {
    if (explicitKeys.empty()) {
        dopeFirstRow = dopeLastRow = -1;
        dopeFirstFrame = dopeLastFrame = frameIndex;
    } else {
        dopeFirstRow = explicitKeys.begin()->first;
        dopeLastRow = explicitKeys.rbegin()->first;
        dopeFirstFrame = static_cast<int>(model.frames.size()) - 1;
        dopeLastFrame = 0;
        for (const auto& [row, frame] : explicitKeys) {
            dopeFirstFrame = std::min(dopeFirstFrame, frame);
            dopeLastFrame = std::max(dopeLastFrame, frame);
        }
    }
    selectionBounds = {dopeFirstRow, dopeLastRow, dopeFirstFrame, dopeLastFrame};
    explicitSelection = true;
}
} // namespace
int transformRows() {
    return static_cast<int>(model.bones.size() + model.sprites.size());
}
int dopeRows() {
    return transformRows() + (project.clips.empty() ? 0 : static_cast<int>(smartControls().size()));
}
static bool dialRow(int row) {
    return row >= transformRows() && row < dopeRows();
}
static mag::SmartControl& rowDial(int row) {
    return smartControls().at(row - transformRows());
}
static void selectDialRow(int row) {
    clearSmartPreview();
    spriteIndex = boneIndex = -1;
    renameBone = false;
    set(NameField, L"");
    inspectorPage = 2;
    inspectorOffset = 0;
    refreshSmartUI();
    SendDlgItemMessageW(mainWindow, SmartSelect, CB_SETCURSEL, row - transformRows(), 0);
    refreshSmartUI();
    relayout();
    refreshLists();
}
static bool isDialKey(int row, int frame) {
    return dialRow(row) && rowDial(row).driverBone.empty() && rowDial(row).keys.contains(frame);
}
mag::Target rowTarget(int row) {
    if (row < static_cast<int>(model.bones.size())) {
        return {true, static_cast<std::uint32_t>(row)};
    }
    return {false, static_cast<std::uint32_t>(row - model.bones.size())};
}
namespace {
Cells keysIn(int firstRow, int lastRow, int firstFrame, int lastFrame) {
    Cells result;
    auto add = [&](const auto& keys, int row) {
        for (auto it = keys.lower_bound(std::max(0, firstFrame));
             it != keys.end() && it->first <= static_cast<std::size_t>(std::max(0, lastFrame));
             ++it) {
            result.emplace(row, static_cast<int>(it->first));
        }
    };
    for (int row = std::max(0, firstRow); row <= lastRow && row < dopeRows(); ++row) {
        if (dialRow(row)) {
            if (rowDial(row).driverBone.empty()) {
                add(rowDial(row).keys, row);
            }
        } else {
            auto t = rowTarget(row);
            add(track(t), row);
            if (t.bone) {
                if (auto it = ikTracks.find(t.index); it != ikTracks.end()) {
                    add(it->second, row);
                }
            } else {
                for (const auto& m : meshes) {
                    if (m.sprite == model.sprites[t.index].name) {
                        add(m.deformationKeys, row);
                    }
                }
            }
        }
    }
    return result;
}
void updateKeyGesture(int row, int frame, bool dragged) {
    explicitKeys = gestureBase;
    auto cells = keysIn(gestureRow == -2 ? 0 : std::min(gestureRow, row),
                        gestureRow == -2 ? dopeRows() - 1 : std::max(gestureRow, row),
                        std::min(gestureFrame, frame), std::max(gestureFrame, frame));
    for (const auto& cell : cells) {
        if (!dragged && gestureToggle && explicitKeys.contains(cell)) {
            explicitKeys.erase(cell);
        } else {
            explicitKeys.insert(cell);
        }
    }
    syncExplicitBounds();
}
bool selectedColumn(int f) {
    if (!hasExplicitSelection()) {
        return false;
    }
    return std::any_of(explicitKeys.begin(), explicitKeys.end(),
                       [&](const auto& c) { return c.second == f; });
}
template <class Map> void moveSelectedMap(Map& keys, int row, int delta) {
    auto original = keys;
    for (const auto& [frame, value] : original) {
        if (selectedCell(row, static_cast<int>(frame))) {
            keys.erase(frame);
        }
    }
    for (const auto& [frame, value] : original) {
        if (!selectedCell(row, static_cast<int>(frame))) {
            continue;
        }
        auto dest = static_cast<std::size_t>(static_cast<int>(frame) + delta);
        if (keys.contains(dest)) {
            throw std::runtime_error("Destination already contains a key");
        }
        keys[dest] = value;
    }
}
mag::KeyTrack moveSelectedTrack(const mag::KeyTrack& original, int row, int delta) {
    auto moved = original;
    for (const auto& [frame, pose] : original) {
        if (!selectedCell(row, static_cast<int>(frame))) {
            continue;
        }
        moved.erase(frame);
        moved.curves.erase(frame);
    }
    for (const auto& [frame, pose] : original) {
        if (!selectedCell(row, static_cast<int>(frame))) {
            continue;
        }
        auto dest = static_cast<std::size_t>(static_cast<int>(frame) + delta);
        if (moved.contains(dest)) {
            throw std::runtime_error("Destination already contains a key");
        }
        moved[dest] = pose;
        moved.curves[dest] = original.curve(frame);
    }
    return moved;
}
} // namespace
int dopeVisible() {
    return std::max(1L, (dopeView.bottom - dopeView.top - 47) / 21);
}
int dopeRow(POINT p) {
    return std::clamp(dopeScroll + static_cast<int>((p.y - dopeView.top - 47) / 21), 0,
                      std::max(0, dopeRows() - 1));
}
int visibleSpan() {
    const int total = std::max(1, static_cast<int>(model.frames.size()));
    const int normal = std::max(2L, (dopeView.right - dopeView.left - 132) / 10 + 1);
    return std::clamp(dopeSpan < 0 ? total : dopeSpan ? dopeSpan : normal, 1, total);
}
void syncTimelineScroll(bool follow) {
    const int total = std::max(1, static_cast<int>(model.frames.size()));
    const int span = visibleSpan();
    if (follow && dopeMode) {
        if (frameIndex < dopeStart) {
            dopeStart = frameIndex;
        }
        if (frameIndex >= dopeStart + span) {
            dopeStart = frameIndex - span + 1;
        }
    }
    dopeStart = std::clamp(dopeStart, 0, total - span);
    SCROLLINFO info{sizeof(SCROLLINFO), SIF_RANGE | SIF_PAGE | SIF_POS};
    info.nMax = total - 1;
    info.nPage = static_cast<UINT>(span);
    info.nPos = dopeStart;
    if (auto bar = GetDlgItem(mainWindow, TimelineScroll)) {
        SetScrollInfo(bar, SB_CTL, &info, TRUE);
    }
}
int dopeFrame(POINT p) {
    return std::clamp(
        dopeStart + static_cast<int>(std::lround(
                        double(p.x - dopeView.left - 122) /
                        std::max(1L, dopeView.right - dopeView.left - 132) * (visibleSpan() - 1))),
        0, static_cast<int>(model.frames.size() - 1));
}
void clearTimelineSelection() {
    resetExplicitSelection();
    timelineContext = false;
    dopeFirstRow = dopeLastRow = -1;
}
void clearObjectSelection() {
    clearTimelineSelection();
    spriteIndex = boneIndex = -1;
    renameBone = false;
    set(NameField, L"");
    refreshLists();
    refreshTimeline();
    status(L"Selection cleared.");
}
void beginDope(POINT p, bool additive) {
    enterPoseMode();
    timelineContext = true;
    dopeAllDrag = false;
    pendingSingleRow = pendingSingleFrame = -1;
    addingKeys = false;
    const bool aggregateRow = p.y >= dopeView.top + 26 && p.y < dopeView.top + 47;
    const bool validRow =
        p.y >= dopeView.top + 47 && dopeScroll + (p.y - dopeView.top - 47) / 21 < dopeRows();
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    if (dopeRows() && p.x >= dopeView.left + 122 && (aggregateRow || validRow) &&
        (ctrl || shift || additive)) {
        // Modifier-click toggles individual diamonds (or an entire All column).
        // Modifier-drag adds a marquee without discarding earlier selections.
        gestureBase = hasExplicitSelection()
                          ? explicitKeys
                          : (dopeFirstRow >= 0 ? keysIn(std::min(dopeFirstRow, dopeLastRow),
                                                        std::max(dopeFirstRow, dopeLastRow),
                                                        std::min(dopeFirstFrame, dopeLastFrame),
                                                        std::max(dopeFirstFrame, dopeLastFrame))
                                               : Cells{});
        gestureRow = aggregateRow ? -2 : dopeRow(p);
        gestureFrame = dopeFrame(p);
        gestureDragged = false;
        gestureToggle = true;
        addingKeys = true;
        dopeDrag = true;
        dopeMoving = false;
        dopeDelta = 0;
        dragStart = p;
        frameIndex = gestureFrame;
        updateKeyGesture(gestureRow, gestureFrame, false);
        showFrame();
        SetCapture(mainWindow);
        return;
    }
    if (hasExplicitSelection()) {
        const bool inside = p.x >= dopeView.left + 122 &&
                            (aggregateRow ? selectedColumn(dopeFrame(p))
                                          : validRow && selectedCell(dopeRow(p), dopeFrame(p)));
        if (inside) {
            // Drag any selected diamond, including a diamond in the All row,
            // without expanding the selection to intervening unselected keys.
            frameIndex = dopeFrame(p);
            // A click on an already selected key is a new single selection;
            // preserve the group only when the gesture actually moves it.
            pendingSingleRow = aggregateRow ? -2 : dopeRow(p);
            pendingSingleFrame = frameIndex;
            showFrame();
            dopeMoving = dopeDrag = true;
            dopeAllDrag = aggregateRow;
            dopeDelta = 0;
            dragStart = p;
            SetCapture(mainWindow);
            return;
        }
        resetExplicitSelection();
        dopeFirstRow = dopeLastRow = -1;
    }
    if (p.y >= dopeView.top + 26 && p.y < dopeView.top + 47 && dopeRows()) {
        if (p.x >= dopeView.left + 122 && !(GetKeyState(VK_CONTROL) & 0x8000)) {
            int f = dopeFrame(p);
            bool range = dopeFirstRow == 0 && dopeLastRow == dopeRows() - 1 &&
                         (dopeFirstFrame != 0 ||
                          dopeLastFrame != static_cast<int>(model.frames.size()) - 1) &&
                         f >= std::min(dopeFirstFrame, dopeLastFrame) &&
                         f <= std::max(dopeFirstFrame, dopeLastFrame);
            bool onKey =
                std::any_of(boneKeys.begin(), boneKeys.end(),
                            [&](const auto& k) { return k.contains(f); }) ||
                std::any_of(spriteKeys.begin(), spriteKeys.end(),
                            [&](const auto& k) { return k.contains(f); }) ||
                std::any_of(ikTracks.begin(), ikTracks.end(),
                            [&](const auto& k) { return k.second.contains(f); }) ||
                std::any_of(meshes.begin(), meshes.end(),
                            [&](const auto& m) { return m.deformationKeys.contains(f); }) ||
                std::any_of(smartControls().begin(), smartControls().end(), [&](const auto& c) {
                    return c.driverBone.empty() && c.keys.contains(f);
                });
            if (onKey || range) {
                if (!range) {
                    dopeFirstRow = 0;
                    dopeLastRow = dopeRows() - 1;
                    dopeFirstFrame = dopeLastFrame = f;
                }
                if (range && !(GetKeyState(VK_SHIFT) & 0x8000)) {
                    pendingSingleRow = -2; // All-track column
                    pendingSingleFrame = f;
                }
                frameIndex = f;
                showFrame();
                dopeMoving = dopeDrag = dopeAllDrag = true;
                dopeDelta = 0;
                dragStart = p;
                SetCapture(mainWindow);
                return;
            }
        }
        dopeFirstRow = 0;
        dopeLastRow = dopeRows() - 1;
        if (p.x < dopeView.left + 122) {
            dopeFirstFrame = 0;
            dopeLastFrame = static_cast<int>(model.frames.size()) - 1;
            refreshInspector();
            status(L"All tracks and frames selected.");
        } else {
            dopeFirstFrame = dopeLastFrame = frameIndex = dopeFrame(p);
            dopeDrag = dopeAllDrag = true;
            dopeMoving = false;
            SetCapture(mainWindow);
            showFrame();
        }
        repaint();
        return;
    }
    if (p.y < dopeView.top + 26) {
        dopeFirstRow = dopeLastRow = -1;
        frameIndex = snapFrame(dopeFrame(p));
        showFrame();
        scrubbingTimeline = true;
        SetCapture(mainWindow);
        return;
    }
    if (!dopeRows() || dopeScroll + (p.y - dopeView.top - 47) / 21 >= dopeRows()) {
        dopeFirstRow = dopeLastRow = -1;
        repaint();
        return;
    }
    int row = dopeRow(p), frame = p.x < dopeView.left + 122 ? frameIndex : dopeFrame(p);
    bool inside = dopeFirstRow >= 0 && row >= std::min(dopeFirstRow, dopeLastRow) &&
                  row <= std::max(dopeFirstRow, dopeLastRow) &&
                  frame >= std::min(dopeFirstFrame, dopeLastFrame) &&
                  frame <= std::max(dopeFirstFrame, dopeLastFrame);
    if (dialRow(row)) {
        const bool selecting = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        dopeMoving = p.x >= dopeView.left + 122 && !selecting && (isDialKey(row, frame) || inside);
        dopeDelta = 0;
        if (!dopeMoving || !inside) {
            dopeFirstRow = dopeLastRow = row;
            dopeFirstFrame = dopeLastFrame = frame;
        } else if (!(GetKeyState(VK_SHIFT) & 0x8000)) {
            pendingSingleRow = row;
            pendingSingleFrame = frame;
        }
        frameIndex = frame;
        selectDialRow(row);
        refreshTimeline();
        dragStart = p;
        dopeDrag = p.x >= dopeView.left + 122;
        if (dopeDrag) {
            SetCapture(mainWindow);
        }
        return;
    }
    auto clicked = rowTarget(row);
    bool onKey =
        track(clicked).contains(frame) || (clicked.bone && ikTracks.contains(clicked.index) &&
                                           ikTracks.at(clicked.index).contains(frame));
    if (!clicked.bone) {
        for (const auto& m : meshes) {
            if (m.sprite == model.sprites[clicked.index].name &&
                m.deformationKeys.contains(frame)) {
                onKey = true;
            }
        }
    }
    bool selecting = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    dopeMoving = p.x >= dopeView.left + 122 && !selecting && (onKey || inside);
    dopeDelta = 0;
    if (dopeMoving) {
        if (!inside) {
            dopeFirstRow = dopeLastRow = row;
            dopeFirstFrame = dopeLastFrame = frame;
        } else if (!(GetKeyState(VK_SHIFT) & 0x8000)) {
            pendingSingleRow = row;
            pendingSingleFrame = frame;
        }
        frameIndex = frame;
        renameBone = clicked.bone;
        if (clicked.bone) {
            boneIndex = clicked.index;
            set(NameField, wide(model.bones[boneIndex].name));
        } else {
            spriteIndex = clicked.index;
            atlasIndex = model.sprites[spriteIndex].atlas;
            set(NameField, wide(model.sprites[spriteIndex].name));
        }
        refreshLists();
        showFrame();
        dragStart = p;
        dopeDrag = true;
        SetCapture(mainWindow);
        return;
    }
    dopeFirstRow = dopeLastRow = row;
    dopeFirstFrame = dopeLastFrame = frame;
    auto target = rowTarget(row);
    renameBone = target.bone;
    if (target.bone) {
        boneIndex = target.index;
        set(NameField, wide(model.bones[boneIndex].name));
    } else {
        spriteIndex = target.index;
        atlasIndex = model.sprites[spriteIndex].atlas;
        set(NameField, wide(model.sprites[spriteIndex].name));
    }
    frameIndex = frame;
    if (inspectorPage != 0) {
        inspectorPage = 0;
        inspectorOffset = 0;
        relayout();
    }
    refreshLists();
    refreshTimeline();
    dopeDrag = p.x >= dopeView.left + 122;
    if (!dopeDrag) {
        return;
    }
    SetCapture(mainWindow);
}
void moveDope(POINT p) {
    if (addingKeys) {
        if (std::abs(p.x - dragStart.x) >= 3 || std::abs(p.y - dragStart.y) >= 3) {
            gestureDragged = true;
        }
        if (gestureDragged) {
            updateKeyGesture(gestureRow == -2 ? -2 : dopeRow(p), dopeFrame(p), true);
        }
        repaint();
        return;
    }
    if (dopeMoving) {
        dopeDelta = std::clamp(
            dopeFrame(p) - dopeFrame(dragStart), -std::min(dopeFirstFrame, dopeLastFrame),
            static_cast<int>(model.frames.size()) - 1 - std::max(dopeFirstFrame, dopeLastFrame));
    } else {
        if (!dopeAllDrag) {
            dopeLastRow = dopeRow(p);
        }
        dopeLastFrame = dopeFrame(p);
    }
    repaint();
}
void finishDope() {
    if (addingKeys) {
        addingKeys = false;
        gestureBase.clear();
        dopeDrag = dopeAllDrag = dopeMoving = false;
        refreshInspector();
        repaint();
        return;
    }
    dopeDrag = false;
    dopeAllDrag = false;
    bool moving = dopeMoving;
    dopeMoving = false;
    int delta = dopeDelta;
    dopeDelta = 0;
    if (!moving || !delta) {
        if (moving && pendingSingleFrame >= 0) {
            resetExplicitSelection();
            dopeFirstRow = pendingSingleRow == -2 ? 0 : pendingSingleRow;
            dopeLastRow = pendingSingleRow == -2 ? dopeRows() - 1 : pendingSingleRow;
            dopeFirstFrame = dopeLastFrame = pendingSingleFrame;
            refreshInspector();
        }
        pendingSingleRow = pendingSingleFrame = -1;
        repaint();
        return;
    }
    pendingSingleRow = pendingSingleFrame = -1;
    auto newBones = boneKeys, newSprites = spriteKeys;
    auto newIK = ikTracks;
    auto newMeshes = meshes;
    auto newSmart = smartControls();
    auto first = std::min(dopeFirstFrame, dopeLastFrame),
         last = std::max(dopeFirstFrame, dopeLastFrame);
    for (int row = std::max(0, std::min(dopeFirstRow, dopeLastRow));
         row <= std::max(dopeFirstRow, dopeLastRow) && row < dopeRows(); ++row) {
        if (dialRow(row)) {
            auto& c = newSmart[row - transformRows()];
            if (!c.driverBone.empty()) {
                continue;
            }
            if (hasExplicitSelection()) {
                moveSelectedMap(c.keys, row, delta);
                continue;
            }
            const auto original = c.keys;
            auto from = original.lower_bound(first), end = original.upper_bound(last);
            for (auto it = from; it != end; ++it) {
                c.keys.erase(it->first);
            }
            for (auto it = from; it != end; ++it) {
                c.keys[static_cast<std::size_t>(static_cast<int>(it->first) + delta)] = it->second;
            }
            if (c.keys.empty()) {
                c.keys[0] = mag::smartNeutral(c);
            }
            continue;
        }
        auto t = rowTarget(row);
        auto& k = (t.bone ? newBones : newSprites)[t.index];
        k = hasExplicitSelection() ? moveSelectedTrack(k, row, delta)
                                   : mag::moveKeys(k, first, last, delta, model.frames.size());
        if (t.bone && newIK.contains(t.index)) {
            auto& ik = newIK[t.index];
            ik = hasExplicitSelection()
                     ? moveSelectedTrack(ik, row, delta)
                     : mag::moveKeys(ik, first, last, delta, model.frames.size());
        }
    }
    for (auto& m : newMeshes) {
        auto sprite = std::find_if(model.sprites.begin(), model.sprites.end(),
                                   [&](const auto& s) { return s.name == m.sprite; });
        if (sprite == model.sprites.end()) {
            continue;
        }
        int row = static_cast<int>(model.bones.size() + (sprite - model.sprites.begin()));
        if (row < std::min(dopeFirstRow, dopeLastRow) ||
            row > std::max(dopeFirstRow, dopeLastRow)) {
            continue;
        }
        if (hasExplicitSelection()) {
            moveSelectedMap(m.deformationKeys, row, delta);
            continue;
        }
        auto moved = m.deformationKeys;
        for (auto it = m.deformationKeys.lower_bound(first);
             it != m.deformationKeys.end() && it->first <= static_cast<std::size_t>(last); ++it) {
            moved.erase(it->first);
        }
        for (auto it = m.deformationKeys.lower_bound(first);
             it != m.deformationKeys.end() && it->first <= static_cast<std::size_t>(last); ++it) {
            moved[static_cast<std::size_t>(static_cast<int>(it->first) + delta)] = it->second;
        }
        m.deformationKeys = std::move(moved);
    }
    remember();
    clearSmartPreview();
    smartControls() = std::move(newSmart);
    meshes = std::move(newMeshes);
    boneKeys = std::move(newBones);
    spriteKeys = std::move(newSprites);
    ikTracks = std::move(newIK);
    for (std::uint32_t i = 0; i < boneKeys.size(); ++i) {
        mag::bakeTrack(model, {true, i}, boneKeys[i]);
    }
    for (std::uint32_t i = 0; i < spriteKeys.size(); ++i) {
        mag::bakeTrack(model, {false, i}, spriteKeys[i]);
    }
    if (hasExplicitSelection()) {
        Cells moved;
        for (const auto& [row, frame] : explicitKeys) {
            moved.emplace(row, frame + delta);
        }
        explicitKeys = std::move(moved);
        syncExplicitBounds();
    } else {
        dopeFirstFrame =
            std::clamp(dopeFirstFrame + delta, 0, static_cast<int>(model.frames.size()) - 1);
        dopeLastFrame =
            std::clamp(dopeLastFrame + delta, 0, static_cast<int>(model.frames.size()) - 1);
    }
    frameIndex = std::clamp(frameIndex + delta, 0, static_cast<int>(model.frames.size()) - 1);
    dirty = true;
    refreshTimeline();
    status(L"Selected keys moved, including IK target keys.");
}
// Delete keys on every selected row as one undoable operation. Retain a
// track's first authored pose when all its keys are selected.
void deleteTimelineKeys() {
    if (!timelineContext || dopeFirstRow < 0 || dopeLastRow < 0) {
        deleteKey();
        return;
    }
    int first = std::max(0, std::min(dopeFirstFrame, dopeLastFrame));
    int last = std::min(static_cast<int>(model.frames.size()) - 1,
                        std::max(dopeFirstFrame, dopeLastFrame));
    if (first > last) {
        return;
    }
    auto newBones = boneKeys, newSprites = spriteKeys;
    auto newIK = ikTracks;
    auto newMeshes = meshes;
    auto newSmart = smartControls();
    std::vector<mag::Target> changed;
    std::size_t removed = 0;
    bool retained = false;
    auto eraseRange = [&](mag::KeyTrack& keys, bool keepBase, int row) {
        if (hasExplicitSelection()) {
            std::vector<std::size_t> remove;
            for (const auto& [frame, pose] : keys) {
                if (selectedCell(row, static_cast<int>(frame))) {
                    remove.push_back(frame);
                }
            }
            if (keepBase && !remove.empty() && remove.size() == keys.size()) {
                remove.erase(remove.begin());
                retained = true;
            }
            for (auto f : remove) {
                keys.erase(f);
                keys.curves.erase(f);
            }
            return remove.size();
        }
        auto start = keys.lower_bound(first), end = keys.upper_bound(last);
        if (keepBase && start == keys.begin() && end == keys.end() && start != end) {
            ++start;
            retained = true;
        }
        std::size_t count = 0;
        while (start != end) {
            keys.curves.erase(start->first);
            start = keys.erase(start);
            ++count;
        }
        return count;
    };
    for (int row = std::max(0, std::min(dopeFirstRow, dopeLastRow));
         row <= std::max(dopeFirstRow, dopeLastRow) && row < dopeRows(); ++row) {
        if (dialRow(row)) {
            auto& c = newSmart[row - transformRows()];
            if (!c.driverBone.empty()) {
                continue;
            }
            if (hasExplicitSelection()) {
                for (auto it = c.keys.begin(); it != c.keys.end();) {
                    if (selectedCell(row, static_cast<int>(it->first))) {
                        it = c.keys.erase(it);
                        ++removed;
                    } else {
                        ++it;
                    }
                }
            } else {
                auto from = c.keys.lower_bound(first), end = c.keys.upper_bound(last);
                removed += std::distance(from, end);
                c.keys.erase(from, end);
            }
            if (c.keys.empty()) {
                c.keys[0] = mag::smartNeutral(c);
            }
            continue;
        }
        auto t = rowTarget(row);
        auto& keys = (t.bone ? newBones : newSprites)[t.index];
        auto n = eraseRange(keys, true, row);
        removed += n;
        if (n) {
            changed.push_back(t);
        }
        if (t.bone) {
            auto it = newIK.find(t.index);
            if (it != newIK.end()) {
                removed += eraseRange(it->second, false, row);
                if (it->second.empty()) {
                    newIK.erase(it);
                }
            }
        }
    }
    for (auto& m : newMeshes) {
        auto sprite = std::find_if(model.sprites.begin(), model.sprites.end(),
                                   [&](const auto& s) { return s.name == m.sprite; });
        if (sprite == model.sprites.end()) {
            continue;
        }
        int row = static_cast<int>(model.bones.size() + (sprite - model.sprites.begin()));
        if (row < std::min(dopeFirstRow, dopeLastRow) ||
            row > std::max(dopeFirstRow, dopeLastRow)) {
            continue;
        }
        if (hasExplicitSelection()) {
            for (auto it = m.deformationKeys.begin(); it != m.deformationKeys.end();) {
                if (selectedCell(row, static_cast<int>(it->first))) {
                    it = m.deformationKeys.erase(it);
                    ++removed;
                } else {
                    ++it;
                }
            }
            continue;
        }
        auto start = m.deformationKeys.lower_bound(first),
             end = m.deformationKeys.upper_bound(last);
        removed += std::distance(start, end);
        m.deformationKeys.erase(start, end);
    }
    if (!removed) {
        status(retained ? L"Each transform track needs one base key."
                        : L"No keys in the selected range.");
        return;
    }
    remember();
    clearSmartPreview();
    smartControls() = std::move(newSmart);
    meshes = std::move(newMeshes);
    boneKeys = std::move(newBones);
    spriteKeys = std::move(newSprites);
    ikTracks = std::move(newIK);
    for (auto t : changed) {
        mag::bakeTrack(model, t, track(t));
    }
    dirty = true;
    if (hasExplicitSelection()) {
        clearTimelineSelection();
    }
    refreshTimeline();
    status(L"Deleted " + std::to_wstring(removed) + L" selected key(s)." +
           (retained ? std::wstring(L" Base keys retained.") : std::wstring{}));
}
void copyDope(bool /*singleFrame*/) {
    if (!timelineContext || dopeFirstRow < 0 || dopeLastRow < 0) {
        clearTimelineSelection();
        copySelection(false);
        return;
    }
    std::vector<DopeEntry> copied;
    int first = std::min(dopeFirstFrame, dopeLastFrame),
        last = std::max(dopeFirstFrame, dopeLastFrame);
    // Ctrl+C and Copy Range share the same selection-aware clipboard.
    const bool sparse = hasExplicitSelection();
    // A stale single-cell highlight can follow a separately moved playhead.
    // Never collapse an actual multi-key selection to one time position.
    if (!sparse && first == last && dopeFirstRow == dopeLastRow &&
        (frameIndex < first || frameIndex > last)) {
        first = last = frameIndex;
    }
    // Sampling a pose is useful on an empty individual track cell, but
    // a multi-track/aggregate selection must copy authored keys only.
    const bool samplePose = !sparse && first == last && dopeFirstRow == dopeLastRow &&
                            keysIn(dopeFirstRow, dopeLastRow, first, last).empty();
    for (int row = std::max(0, std::min(dopeFirstRow, dopeLastRow));
         row <= std::max(dopeFirstRow, dopeLastRow) && row < dopeRows(); ++row) {
        if (dialRow(row)) {
            const auto& c = rowDial(row);
            if (!c.driverBone.empty()) {
                continue;
            }
            DopeEntry entry{};
            entry.name = c.name;
            for (auto it = c.keys.lower_bound(first);
                 it != c.keys.end() && it->first <= static_cast<std::size_t>(last); ++it) {
                if (!sparse || selectedCell(row, static_cast<int>(it->first))) {
                    entry.dialKeys[it->first - first] = it->second;
                }
            }
            if (samplePose && entry.dialKeys.empty()) {
                entry.dialKeys[0] = mag::smartValue(c, first);
            }
            if (!entry.dialKeys.empty()) {
                copied.push_back(std::move(entry));
            }
            continue;
        }
        auto t = rowTarget(row);
        auto keys = mag::copyKeys(track(t), first, last);
        auto filter = [&](mag::KeyTrack& k) {
            if (!sparse) {
                return;
            }
            for (auto it = k.begin(); it != k.end();) {
                if (!selectedCell(row, first + static_cast<int>(it->first))) {
                    k.curves.erase(it->first);
                    it = k.erase(it);
                } else {
                    ++it;
                }
            }
        };
        filter(keys);
        mag::KeyTrack ik;
        if (t.bone && ikTracks.contains(t.index)) {
            const auto& source = ikTracks.at(t.index);
            ik = mag::copyKeys(source, first, last);
            filter(ik);
            if (samplePose && ik.empty()) {
                ik[0] = sampledFoot(source, first);
                auto prev = source.upper_bound(first);
                ik.curves[0] = prev == source.begin() ? mag::Curve{mag::Ease::SmoothBezier}
                                                      : source.curve(std::prev(prev)->first);
            }
        }
        std::map<std::size_t, std::vector<mag::MeshVertex>> deform;
        if (!t.bone) {
            for (const auto& m : meshes) {
                if (m.sprite != model.sprites[t.index].name || m.deformationKeys.empty()) {
                    continue;
                }
                for (auto it = m.deformationKeys.lower_bound(first);
                     it != m.deformationKeys.end() && it->first <= static_cast<std::size_t>(last);
                     ++it) {
                    if (!sparse || selectedCell(row, static_cast<int>(it->first))) {
                        deform[it->first - first] = it->second;
                    }
                }
                if (samplePose && deform.empty()) {
                    deform[0] = mag::sampleMesh(m, first).vertices;
                }
            }
        }
        if (samplePose && keys.empty()) {
            keys[0] = mag::poseAt(model, t, first);
            auto prev = track(t).upper_bound(first);
            keys.curves[0] = prev == track(t).begin() ? mag::Curve{mag::Ease::SmoothBezier}
                                                      : track(t).curve(std::prev(prev)->first);
        }
        if (!keys.empty() || !ik.empty() || !deform.empty()) {
            const auto size = first == last && dopeFirstRow == dopeLastRow && keys.contains(0)
                                  ? spriteVisualSize(t, first, keys.at(0))
                                  : std::optional<PointF>{};
            copied.push_back({t, std::move(keys),
                              t.bone ? model.bones[t.index].name : model.sprites[t.index].name,
                              std::move(ik), std::move(deform), size});
        }
    }
    dopeClipboard.clear();
    keyClipboard.clear();
    clipboardSpriteSize.reset();
    clipboardSingleRow = false;
    if (copied.empty()) {
        refreshInspector();
        status(L"No keys in selection.");
        return;
    }
    clipboardSingleRow = dopeFirstRow == dopeLastRow;
    dopeClipboard = std::move(copied);
    keyClipboard.clear();
    clipboardSpriteSize.reset();
    refreshInspector();
    status(std::wstring(L"Copied selected keys across ") + std::to_wstring(dopeClipboard.size()) +
           L" tracks.");
}
void pasteDope() {
    if (dopeClipboard.empty()) {
        pasteSelection();
        return;
    }
    auto newBones = boneKeys, newSprites = spriteKeys;
    auto newIK = ikTracks;
    auto newMeshes = meshes;
    auto newSmart = smartControls();
    std::vector<mag::Target> changed;
    // Only an explicitly chosen destination timeline row can retarget a
    // single-track clipboard. Scrubbing the playhead must not use a stale
    // scene selection, and multi-track entries always keep their identities.
    std::optional<mag::Target> selected;
    if (timelineContext && dopeFirstRow >= 0 && dopeFirstRow == dopeLastRow &&
        dopeFirstRow < transformRows()) {
        selected = rowTarget(dopeFirstRow);
    }
    const auto remaining = model.frames.size() - static_cast<std::size_t>(frameIndex);
    for (const auto& e : dopeClipboard) {
        if (!e.dialKeys.empty()) {
            auto dest = std::find_if(newSmart.begin(), newSmart.end(),
                                     [&](const auto& c) { return c.name == e.name; });
            if (clipboardSingleRow && timelineContext && dopeFirstRow == dopeLastRow &&
                dialRow(dopeFirstRow)) {
                auto selected = newSmart.begin() + (dopeFirstRow - transformRows());
                if (mag::isGlobalSquash(*selected) == (e.name == mag::globalSquashName)) {
                    dest = selected;
                }
            }
            if (dest == newSmart.end() && e.name == mag::globalSquashName &&
                newSmart.size() < 128) {
                mag::SmartControl global;
                global.name = mag::globalSquashName;
                global.keys = {{0, mag::globalSquashNeutral}};
                newSmart.push_back(std::move(global));
                dest = std::prev(newSmart.end());
            }
            if (dest == newSmart.end() || !dest->driverBone.empty()) {
                throw std::runtime_error("Clipboard dial is missing or bone-driven.");
            }
            if (e.dialKeys.rbegin()->first >= remaining) {
                throw std::runtime_error(
                    "Copied dial keys extend past timeline. Add frames first.");
            }
            for (const auto& [offset, value] : e.dialKeys) {
                dest->keys[frameIndex + offset] = value;
            }
            continue;
        }
        auto t = e.target;
        if (clipboardSingleRow && dopeClipboard.size() == 1 && e.ik.empty() && e.deform.empty() &&
            selected && selected->bone == t.bone) {
            t = *selected;
        } else {
            bool found = false;
            const auto count = t.bone ? model.bones.size() : model.sprites.size();
            for (std::uint32_t i = 0; i < count; ++i) {
                if ((t.bone ? model.bones[i].name : model.sprites[i].name) == e.name) {
                    t.index = i;
                    found = true;
                    break;
                }
            }
            if (!found) {
                throw std::runtime_error("Clipboard track missing from current rig.");
            }
        }
        if ((!e.keys.empty() && e.keys.rbegin()->first >= remaining) ||
            (!e.ik.empty() && e.ik.rbegin()->first >= remaining) ||
            (!e.deform.empty() && e.deform.rbegin()->first >= remaining)) {
            throw std::runtime_error("Copied keys extend past timeline. Add frames first.");
        }
        auto merge = [&](mag::KeyTrack& into, const mag::KeyTrack& from) {
            for (const auto& [offset, pose] : from) {
                into[frameIndex + offset] = pose;
                into.curves[frameIndex + offset] = from.curve(offset);
            }
        };
        if (!e.keys.empty()) {
            auto keys = e.keys;
            preserveSpriteSize(t, frameIndex, keys, e.spriteSize);
            merge((t.bone ? newBones : newSprites)[t.index], keys);
            changed.push_back(t);
        }
        if (!e.ik.empty()) {
            if (!t.bone || model.bones[t.index].parent == mag::noBone ||
                model.bones[model.bones[t.index].parent].parent == mag::noBone) {
                throw std::runtime_error("IK keys require a valid foot chain.");
            }
            merge(newIK[t.index], e.ik);
        }
        if (!e.deform.empty()) {
            if (t.bone) {
                throw std::runtime_error("Mesh keys require a sprite.");
            }
            auto m = std::find_if(newMeshes.begin(), newMeshes.end(), [&](const auto& m) {
                return m.sprite == model.sprites[t.index].name;
            });
            if (m == newMeshes.end() || m->rigid ||
                e.deform.begin()->second.size() != (m->divisions + 1) * 2) {
                throw std::runtime_error("Mesh keys require a compatible smooth mesh.");
            }
            mag::initializeMeshVertices(*m);
            if (m->deformationKeys.empty() && frameIndex != 0) {
                m->deformationKeys[0] = m->vertices;
            }
            for (const auto& [offset, points] : e.deform) {
                m->deformationKeys[frameIndex + offset] = points;
            }
        }
    }
    remember();
    clearSmartPreview();
    smartControls() = std::move(newSmart);
    meshes = std::move(newMeshes);
    boneKeys = std::move(newBones);
    spriteKeys = std::move(newSprites);
    ikTracks = std::move(newIK);
    for (auto t : changed) {
        mag::bakeTrack(model, t, track(t));
    }
    dirty = true;
    clearTimelineSelection();
    refreshTimeline();
    status(L"Pasted selected tracks, timing, easing and IK targets at playhead.");
}
void drawDope(Graphics& g) {
    auto saved = g.Save();
    RectF r(float(dopeView.left), float(dopeView.top), float(dopeView.right - dopeView.left),
            float(dopeView.bottom - dopeView.top));
    g.SetClip(r);
    SolidBrush bg(Color(255, 28, 33, 42)), alt(Color(255, 39, 46, 57)),
        text(Color(255, 214, 221, 231)), bone(Color(255, 91, 210, 228)),
        sprite(Color(255, 244, 180, 83)), selection(Color(85, 90, 150, 230));
    Pen grid(Color(255, 63, 75, 89)), cursor(Color(255, 244, 180, 83), 1.5f);
    g.FillRectangle(&bg, r);
    FontFamily ff(L"Segoe UI");
    Font font(&ff, 13, FontStyleRegular, UnitPixel);
    g.DrawString(L"TRACKS", -1, &font, PointF(r.X + 6, r.Y + 5), &text);
    float left = r.X + 122, width = std::max(1.0f, r.Width - 132),
          denom = std::max(1.0f, float(visibleSpan() - 1));
    auto x = [&](int frame) { return left + (frame - dopeStart) / denom * width; };
    int step = std::max(1, (visibleSpan() + 9) / 10);
    for (int f = dopeStart; f < dopeStart + visibleSpan(); f += step) {
        float tick = x(f);
        g.DrawLine(&grid, tick, r.Y + 23, tick, r.GetBottom());
        auto number = std::to_wstring(f + 1);
        g.DrawString(number.c_str(), -1, &font, PointF(tick - 5, r.Y + 4), &text);
    }
    if (visibleSpan() == 1) {
        g.DrawString(L"One-frame clip: +1 sec to animate", -1, &font, PointF(left + 35, r.Y + 4),
                     &sprite);
    }
    if (!dopeRows()) {
        g.DrawString(L"Create a sprite or bone to begin animating.", -1, &font,
                     PointF(left + 12, r.Y + 42), &text);
    }
    // Pinned aggregate row: click name to select every key, or a time cell to select all tracks
    // there.
    SolidBrush allBg(Color(255, 48, 65, 77));
    g.FillRectangle(&allBg, r.X, r.Y + 26, r.Width, 21.0f);
    g.DrawString(L"All", -1, &font, PointF(r.X + 5, r.Y + 29), &text);
    bool allSelected = dopeRows() && std::min(dopeFirstRow, dopeLastRow) == 0 &&
                       std::max(dopeFirstRow, dopeLastRow) == dopeRows() - 1;
    const bool sparse = hasExplicitSelection();
    if (allSelected && !sparse) {
        float a = x(std::min(dopeFirstFrame, dopeLastFrame)),
              b = x(std::max(dopeFirstFrame, dopeLastFrame));
        g.FillRectangle(&selection, a - 4, r.Y + 26, std::max(8.0f, b - a + 8), 21.0f);
    }
    std::vector<bool> aggregate(visibleSpan());
    auto collect = [&](const auto& keys, int row) {
        for (const auto& [frame, value] : keys) {
            int f = static_cast<int>(frame);
            if (dopeMoving && selectedCell(row, f)) {
                f += dopeDelta;
            }
            if (f >= dopeStart && f < dopeStart + visibleSpan()) {
                aggregate[f - dopeStart] = true;
            }
        }
    };
    for (int i = 0; i < static_cast<int>(boneKeys.size()); ++i) {
        collect(boneKeys[i], i);
    }
    for (int i = 0; i < static_cast<int>(spriteKeys.size()); ++i) {
        collect(spriteKeys[i], static_cast<int>(model.bones.size()) + i);
    }
    for (int row = transformRows(); row < dopeRows(); ++row) {
        if (rowDial(row).driverBone.empty()) {
            collect(rowDial(row).keys, row);
        }
    }
    for (const auto& [tip, keys] : ikTracks) {
        collect(keys, static_cast<int>(tip));
    }
    for (const auto& m : meshes) {
        auto it = std::find_if(model.sprites.begin(), model.sprites.end(),
                               [&](const auto& s) { return s.name == m.sprite; });
        if (it != model.sprites.end()) {
            collect(m.deformationKeys,
                    static_cast<int>(model.bones.size() + (it - model.sprites.begin())));
        }
    }
    if (sparse) {
        std::set<int> columns;
        for (const auto& [row, frame] : explicitKeys) {
            columns.insert(frame + (dopeMoving ? dopeDelta : 0));
        }
        for (int f : columns) {
            if (f >= dopeStart && f < dopeStart + visibleSpan()) {
                g.FillRectangle(&selection, x(f) - 5, r.Y + 26, 10.0f, 21.0f);
            }
        }
    }
    int previousPixel = -100;
    for (int i = 0; i < visibleSpan(); ++i) {
        if (aggregate[i]) {
            float px = x(dopeStart + i);
            if (int(px) - previousPixel < 3) {
                continue;
            }
            previousPixel = int(px);
            PointF diamond[] = {
                {px, r.Y + 29}, {px + 4, r.Y + 36}, {px, r.Y + 43}, {px - 4, r.Y + 36}};
            g.FillPolygon(&sprite, diamond, 4);
        }
    }
    for (int row = dopeScroll; row < dopeRows() && row < dopeScroll + dopeVisible(); ++row) {
        float y = r.Y + 47 + (row - dopeScroll) * 21;
        if (row % 2 == 0) {
            g.FillRectangle(&alt, r.X, y, r.Width, 21.0f);
        }
        if (sparse) {
            auto it = explicitKeys.lower_bound({row, std::numeric_limits<int>::min()});
            for (; it != explicitKeys.end() && it->first == row; ++it) {
                int f = it->second + (dopeMoving ? dopeDelta : 0);
                if (f >= dopeStart && f < dopeStart + visibleSpan()) {
                    g.FillRectangle(&selection, x(f) - 5, y, 10.0f, 21.0f);
                }
            }
        }
        if (dialRow(row)) {
            const auto& c = rowDial(row);
            SolidBrush dial(Color(255, 192, 143, 255));
            auto name = mag::isGlobalSquash(c) ? L"Squash/Stretch" : L"Dial: " + wide(c.name);
            if (!c.driverBone.empty()) {
                name += L" [driver]";
            }
            g.DrawString(name.c_str(), -1, &font, RectF(r.X + 4, y + 3, 114, 19), nullptr, &dial);
            if (!sparse && dopeFirstRow >= 0 && row >= std::min(dopeFirstRow, dopeLastRow) &&
                row <= std::max(dopeFirstRow, dopeLastRow)) {
                float a = x(std::min(dopeFirstFrame, dopeLastFrame)),
                      b = x(std::max(dopeFirstFrame, dopeLastFrame));
                g.FillRectangle(&selection, a - 4, y, std::max(8.0f, b - a + 8), 21.0f);
            }
            if (c.driverBone.empty()) {
                for (const auto& [frame, value] : c.keys) {
                    int f = static_cast<int>(frame);
                    if (dopeMoving && selectedCell(row, f)) {
                        f += dopeDelta;
                    }
                    if (f >= dopeStart && f < dopeStart + visibleSpan()) {
                        float px = x(f), py = y + 10;
                        PointF diamond[] = {{px, py - 4}, {px + 4, py}, {px, py + 4}, {px - 4, py}};
                        g.FillPolygon(&dial, diamond, 4);
                    }
                }
            }
            continue;
        }
        auto target = rowTarget(row);
        if (auto selected = selectedTarget();
            selected && selected->bone == target.bone && selected->index == target.index) {
            SolidBrush highlight(Color(255, 45, 78, 88));
            g.FillRectangle(&highlight, r.X, y, 118.0f, 21.0f);
        }
        auto name =
            wide(target.bone ? model.bones[target.index].name : model.sprites[target.index].name);
        g.DrawString(name.c_str(), -1, &font, RectF(r.X + 4, y + 3, 114, 19), nullptr, &text);
        if (!sparse && dopeFirstRow >= 0 && row >= std::min(dopeFirstRow, dopeLastRow) &&
            row <= std::max(dopeFirstRow, dopeLastRow)) {
            float a = x(std::min(dopeFirstFrame, dopeLastFrame)),
                  b = x(std::max(dopeFirstFrame, dopeLastFrame));
            g.FillRectangle(&selection, a - 4, y, std::max(8.0f, b - a + 8), 21.0f);
        }
        auto& keys = track(target);
        auto firstKey = dopeMoving ? keys.begin() : keys.lower_bound(dopeStart);
        for (auto it = firstKey; it != keys.end(); ++it) {
            auto frame = it->first;
            if (!dopeMoving && frame >= static_cast<std::size_t>(dopeStart + visibleSpan())) {
                break;
            }
            int f = static_cast<int>(frame);
            if (dopeMoving && selectedCell(row, f)) {
                f += dopeDelta;
            }
            if (f < dopeStart || f >= dopeStart + visibleSpan()) {
                continue;
            }
            float px = x(f), py = y + 10;
            PointF diamond[] = {{px, py - 4}, {px + 4, py}, {px, py + 4}, {px - 4, py}};
            g.FillPolygon(target.bone ? &bone : &sprite, diamond, 4);
        }
        if (!target.bone) {
            // Color is an independent track. Keep its swatches below the pose diamonds.
            if (auto tint = model.tints.find(model.sprites[target.index].name);
                tint != model.tints.end()) {
                Pen edge(Color(255, 156, 170, 184));
                for (auto key = tint->second.lower_bound(dopeStart);
                     key != tint->second.end() &&
                     key->first < std::size_t(dopeStart + visibleSpan());
                     ++key) {
                    float px = x(int(key->first));
                    SolidBrush swatch(Color(0xff000000u | key->second));
                    g.FillRectangle(&swatch, px - 4.f, y + 15.f, 8.f, 4.f);
                    g.DrawRectangle(&edge, px - 4.f, y + 15.f, 8.f, 4.f);
                }
            }
            for (const auto& m : meshes) {
                if (m.sprite != model.sprites[target.index].name) {
                    continue;
                }
                for (const auto& [frame, points] : m.deformationKeys) {
                    int f = static_cast<int>(frame);
                    if (dopeMoving && selectedCell(row, f)) {
                        f += dopeDelta;
                    }
                    if (f >= dopeStart && f < dopeStart + visibleSpan()) {
                        SolidBrush meshKey(Color(255, 188, 116, 245));
                        g.FillEllipse(&meshKey, x(f) - 3, y + 2, 6.0f, 6.0f);
                    }
                }
            }
        }
        if (target.bone) {
            if (auto it = ikTracks.find(target.index); it != ikTracks.end()) {
                for (const auto& [frame, p] : it->second) {
                    int f = static_cast<int>(frame);
                    if (dopeMoving && selectedCell(row, f)) {
                        f += dopeDelta;
                    }
                    if (f >= dopeStart && f < dopeStart + visibleSpan()) {
                        g.FillEllipse(&sprite, x(f) - 3, y + 2, 6.0f, 6.0f);
                    }
                }
            }
        }
    }
    if (frameIndex >= dopeStart && frameIndex < dopeStart + visibleSpan()) {
        g.DrawLine(&cursor, x(frameIndex), r.Y + 16, x(frameIndex), r.GetBottom());
        PointF head[] = {{x(frameIndex) - 5, r.Y + 14},
                         {x(frameIndex) + 5, r.Y + 14},
                         {x(frameIndex), r.Y + 22}};
        g.FillPolygon(&sprite, head, 3);
    }
    g.Restore(saved);
}

} // namespace magwin
