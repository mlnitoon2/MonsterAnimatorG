#include "editor_internal.hpp"
#include <sstream>

namespace magwin {
namespace {
int previewIndex = -1, previewAt = -1;
float previewAmount = 0;
int selectedDial() {
    const auto index =
        static_cast<int>(SendDlgItemMessageW(mainWindow, SmartSelect, CB_GETCURSEL, 0, 0));
    return index >= 0 && index < static_cast<int>(smartControls().size()) ? index : -1;
}
enum ActionMode {
    TransformOffsets,
    CapturePoses,
    ShowSprite,
    HideSprite,
    VisibleInterval,
    SpriteSequence
};
int presetIndex() {
    return static_cast<int>(SendDlgItemMessageW(mainWindow, SmartPreset, CB_GETCURSEL, 0, 0));
}
std::vector<mag::Target> actionTargets() {
    auto targets = selectedSpriteTargets();
    if (targets.empty()) {
        if (auto target = selectedTarget()) {
            targets.push_back(*target);
        }
    }
    return targets;
}
std::optional<mag::Pose> visibleReference(mag::Target t, std::size_t frame) {
    auto fallback = mag::poseAt(model, t, frame);
    auto visible = [&](const std::optional<mag::Pose>& pose) {
        return pose && (t.bone || pose->opacity > 0);
    };
    if (visible(fallback)) {
        return fallback;
    }
    const auto& keys = track(t);
    auto next = keys.upper_bound(frame);
    for (auto prev = next; prev != keys.begin();) {
        --prev;
        if (visible(prev->second)) {
            return prev->second;
        }
        if (!fallback && prev->second) {
            fallback = prev->second;
        }
    }
    for (; next != keys.end(); ++next) {
        if (visible(next->second)) {
            return next->second;
        }
        if (!fallback && next->second) {
            fallback = next->second;
        }
    }
    // A sprite can have valid authored geometry but be hidden using opacity zero.
    if (fallback && !t.bone) {
        fallback->opacity = 1;
    }
    return fallback;
}
std::vector<float> actionParams(std::size_t count) {
    auto params = textOf(SmartParams);
    std::replace(params.begin(), params.end(), L',', L' ');
    std::wistringstream in(params);
    std::vector<float> values(count);
    for (auto& v : values) {
        if (!(in >> v) || !std::isfinite(v)) {
            throw std::runtime_error("Enter the requested action values.");
        }
    }
    in >> std::ws;
    if (!in.eof()) {
        throw std::runtime_error("Too many action values.");
    }
    return values;
}
std::vector<mag::SmartEffect> selectedEffects() {
    const auto targets = actionTargets();
    if (targets.empty() || targets.size() > 1024) {
        throw std::runtime_error("Select one bone or up to 1024 sprites.");
    }
    const int mode = presetIndex();
    if (mode < TransformOffsets || mode > SpriteSequence) {
        throw std::runtime_error("Choose an action type.");
    }
    std::vector<float> params;
    if (mode == TransformOffsets) {
        params = actionParams(6);
        if (std::abs(params[0]) > 1000000 || std::abs(params[1]) > 1000000 ||
            std::abs(params[2]) > 3600 || params[3] < 0.001f || params[3] > 10 ||
            params[4] < 0.001f || params[4] > 10 || std::abs(params[5]) > 1) {
            throw std::runtime_error(
                "Invalid transform offsets (scale 0.001-10; opacity -1 to 1).");
        }
    } else if (mode == CapturePoses || mode == VisibleInterval) {
        params = actionParams(2);
        if (mode == CapturePoses &&
            (params[0] < 1 || params[1] < 1 || params[0] > model.frames.size() ||
             params[1] > model.frames.size() || std::floor(params[0]) != params[0] ||
             std::floor(params[1]) != params[1] || params[0] == params[1])) {
            throw std::runtime_error(
                "Enter two distinct existing frame numbers, neutral then action.");
        }
        if (mode == VisibleInterval &&
            (params[0] < 0 || params[1] > 100 || params[0] >= params[1])) {
            throw std::runtime_error("Enter a start and end percentage between 0 and 100.");
        }
    }
    if (mode == SpriteSequence && targets.size() < 2) {
        throw std::runtime_error(
            "Ctrl-click or Shift-click at least two sprites in the Sprites list.");
    }
    std::vector<mag::SmartEffect> result;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        auto t = targets[i];
        mag::SmartEffect effect;
        effect.bone = t.bone;
        effect.target = t.bone ? model.bones.at(t.index).name : model.sprites.at(t.index).name;
        if (mode >= ShowSprite && t.bone) {
            throw std::runtime_error("Visibility and sequence actions require sprites.");
        }
        if (mode == CapturePoses) {
            auto from = mag::poseAt(model, t, static_cast<std::size_t>(params[0]) - 1);
            auto to = mag::poseAt(model, t, static_cast<std::size_t>(params[1]) - 1);
            if (!from && !to) {
                continue;
            }
            if (!from) {
                effect.reference = *to;
                effect.visibility = 1;
            } else if (!to) {
                effect.reference = *from;
                effect.visibility = 2;
            } else {
                const auto& a = *from;
                const auto& b = *to;
                if (std::abs(a.scaleX) < 1e-6f || std::abs(a.scaleY) < 1e-6f) {
                    throw std::runtime_error("Captured neutral poses need nonzero scale.");
                }
                effect.reference = a;
                effect.delta = {b.x - a.x,           b.y - a.y,           b.rotation - a.rotation,
                                b.scaleX / a.scaleX, b.scaleY / a.scaleY, b.opacity - a.opacity};
                if (effect.delta.scaleX < 0.001f || effect.delta.scaleX > 10 ||
                    effect.delta.scaleY < 0.001f || effect.delta.scaleY > 10 ||
                    std::abs(effect.delta.x) > 1000000 || std::abs(effect.delta.y) > 1000000 ||
                    std::abs(effect.delta.rotation) > 1000000) {
                    throw std::runtime_error("Captured poses must use compatible signed scales.");
                }
            }
        } else {
            auto base = visibleReference(t, frameIndex);
            if (!base) {
                throw std::runtime_error(
                    "Every target needs a visible pose somewhere in this clip.");
            }
            effect.reference = *base;
            switch (mode) {
            case TransformOffsets:
                effect.delta = {params[0], params[1], params[2] * pi / 180,
                                params[3], params[4], params[5]};
                break;
            case ShowSprite:
                effect.visibility = 1;
                break;
            case HideSprite:
                effect.visibility = 2;
                break;
            case VisibleInterval:
                effect.visibility = 3;
                effect.rangeStart = params[0] / 100;
                effect.rangeEnd = params[1] / 100;
                break;
            case SpriteSequence:
                // Native list selection is ordered top-to-bottom, not by click timing.
                effect.visibility = 3;
                effect.rangeStart = float(i) / float(targets.size());
                effect.rangeEnd = float(i + 1) / float(targets.size());
                break;
            }
        }
        result.push_back(std::move(effect));
    }
    if (result.empty()) {
        throw std::runtime_error("No selected objects are visible in either captured pose.");
    }
    return result;
}
void chooseDial(int index) {
    std::vector<std::wstring> names;
    for (const auto& c : smartControls()) {
        names.push_back(wide(c.name));
    }
    updateList(SmartSelect, names, index, true);
}
} // namespace

std::vector<mag::SmartControl>& smartControls() {
    return project.clips.at(project.active).smart;
}
void clearSmartPreview() {
    previewIndex = previewAt = -1;
}
void smartPresetChanged() {
    switch (presetIndex()) {
    case TransformOffsets:
        set(SmartParams, L"0, 0, 0, 1, 1, 0");
        break;
    case CapturePoses:
        set(SmartParams, L"1, " + std::to_wstring(std::min<std::size_t>(
                                      model.frames.size(), std::max(2, frameIndex + 1))));
        break;
    case VisibleInterval:
        set(SmartParams, L"0, 100");
        break;
    default:
        set(SmartParams, L"");
        break;
    }
    refreshSmartUI();
}
void refreshSmartUI() {
    if (project.clips.empty() || !GetDlgItem(mainWindow, SmartSelect)) {
        return;
    }
    if (previewAt != frameIndex) {
        clearSmartPreview();
    }
    auto i = selectedDial();
    if (i < 0 && !smartControls().empty()) {
        i = 0;
    }
    chooseDial(i);
    float value = 0;
    bool keyed = false;
    std::wstring labelText = L"Action: 0%";
    if (i >= 0) {
        const auto& control = smartControls()[i];
        value = previewIndex == i ? previewAmount : mag::smartValue(control, frameIndex);
        keyed = control.keys.contains(frameIndex);
        labelText = wide(control.name) + L": " +
                    std::to_wstring(static_cast<int>(std::lround(value * 100))) + L"%" +
                    (keyed ? L" | KEY" : L"") + L" (" + std::to_wstring(control.effects.size()) +
                    L" targets)";
    }
    set(SmartValueLabel, labelText);
    if (previewIndex < 0) {
        SendDlgItemMessageW(mainWindow, SmartValue, TBM_SETPOS, TRUE, std::lround(value * 100));
    }
    const auto targets = actionTargets();
    const int mode = presetIndex();
    for (int id : {SmartValue, SmartKey, SmartRemove}) {
        EnableWindow(GetDlgItem(mainWindow, id), i >= 0 && !playing);
    }
    EnableWindow(GetDlgItem(mainWindow, SmartDeleteKey), i >= 0 && keyed && !playing);
    const bool hasTargets = !targets.empty() && !playing;
    EnableWindow(GetDlgItem(mainWindow, SmartNew), hasTargets);
    EnableWindow(GetDlgItem(mainWindow, SmartLink), i >= 0 && hasTargets);
    EnableWindow(GetDlgItem(mainWindow, SmartParams),
                 !playing &&
                     (mode == TransformOffsets || mode == CapturePoses || mode == VisibleInterval));
    std::wstring hint = std::to_wstring(targets.size()) + L" selected | ";
    switch (mode) {
    case TransformOffsets:
        hint += L"X, Y, degrees, scale X/Y, opacity offset";
        break;
    case CapturePoses:
        hint += L"Neutral frame, action frame (existing poses)";
        break;
    case VisibleInterval:
        hint += L"Visible from %, to %";
        break;
    case SpriteSequence:
        hint += L"Switch sprites in list order, top to bottom";
        break;
    default:
        hint += L"Visibility changes across the dial";
        break;
    }
    set(SmartHint, hint);
}
void smartNew(bool link) {
    clearSmartPreview();
    auto effectsToAdd = selectedEffects();
    auto i = selectedDial();
    auto& controls = smartControls();
    if (link && i < 0) {
        throw std::runtime_error("Select an existing smart bone dial first.");
    }
    if (!link && controls.size() >= 128) {
        throw std::runtime_error("Smart bone dial limit reached.");
    }
    auto name = utf8(textOf(SmartName));
    if (!link) {
        if (name.empty()) {
            for (std::size_t n = 1;; ++n) {
                name = "Smart bone " + std::to_string(n);
                if (std::none_of(controls.begin(), controls.end(),
                                 [&](const auto& c) { return c.name == name; })) {
                    break;
                }
            }
        }
        if (name.size() > 1024 || std::any_of(name.begin(), name.end(),
                                              [](unsigned char c) { return c < 32 || c == 127; })) {
            throw std::runtime_error("Enter a valid smart bone name.");
        }
        if (std::any_of(controls.begin(), controls.end(),
                        [&](const auto& c) { return c.name == name; })) {
            throw std::runtime_error(
                "Smart bone name already exists. Use Link target or choose a new name.");
        }
    }
    // Validate and merge before recording history; the whole selected batch is one action.
    mag::SmartControl updated;
    if (link) {
        updated = controls[i];
    } else {
        updated.name = std::move(name);
    }
    for (auto& effect : effectsToAdd) {
        auto it = std::find_if(updated.effects.begin(), updated.effects.end(), [&](const auto& e) {
            return e.bone == effect.bone && e.target == effect.target;
        });
        if (it == updated.effects.end()) {
            updated.effects.push_back(std::move(effect));
        } else {
            *it = std::move(effect);
        }
    }
    if (updated.effects.size() > 1024) {
        throw std::runtime_error("Smart bone target limit reached.");
    }
    remember();
    if (link) {
        controls[i] = std::move(updated);
    } else {
        controls.push_back(std::move(updated));
        i = static_cast<int>(controls.size() - 1);
    }
    dirty = true;
    chooseDial(i);
    set(SmartName, L"");
    refreshSmartUI();
    refreshHistory();
    repaint();
    status(L"Smart bone ready. Move to a frame, then drag the action dial to key it.");
}
void smartKey() {
    const auto i = selectedDial();
    if (i < 0) {
        return;
    }
    const float value =
        static_cast<float>(SendDlgItemMessageW(mainWindow, SmartValue, TBM_GETPOS, 0, 0)) / 100;
    clearSmartPreview();
    auto& c = smartControls()[i];
    if (c.keys.contains(frameIndex) && c.keys.at(frameIndex) == value) {
        refreshSmartUI();
        repaint();
        return;
    }
    remember();
    c.keys[frameIndex] = value;
    dirty = true;
    refreshSmartUI();
    refreshHistory();
    repaint();
    status(L"Smart bone key recorded at frame " + std::to_wstring(frameIndex + 1) + L".");
}
void smartDeleteKey() {
    const auto i = selectedDial();
    if (i < 0 || !smartControls()[i].keys.contains(frameIndex)) {
        return;
    }
    clearSmartPreview();
    remember();
    auto& keys = smartControls()[i].keys;
    keys.erase(frameIndex);
    if (keys.empty()) {
        keys[0] = 0;
    }
    dirty = true;
    refreshSmartUI();
    refreshHistory();
    repaint();
}
void smartRemove() {
    const auto i = selectedDial();
    if (i < 0) {
        return;
    }
    clearSmartPreview();
    remember();
    auto& controls = smartControls();
    controls.erase(controls.begin() + i);
    dirty = true;
    chooseDial(controls.empty() ? -1 : std::min(i, static_cast<int>(controls.size()) - 1));
    refreshSmartUI();
    refreshHistory();
    repaint();
}
void smartSlider(UINT code) {
    const auto i = selectedDial();
    if (i < 0 || playing) {
        return;
    }
    if (code == TB_THUMBTRACK) {
        previewIndex = i;
        previewAt = frameIndex;
        previewAmount =
            static_cast<float>(SendDlgItemMessageW(mainWindow, SmartValue, TBM_GETPOS, 0, 0)) / 100;
        refreshSmartUI();
        repaint();
    } else if (code == TB_ENDTRACK || code == TB_LINEUP || code == TB_LINEDOWN ||
               code == TB_PAGEUP || code == TB_PAGEDOWN || code == TB_TOP || code == TB_BOTTOM) {
        smartKey();
    }
}
mag::Frame smartPreviewFrame(std::size_t frame) {
    const auto& controls = smartControls();
    const int preview = !playing && static_cast<int>(frame) == previewAt ? previewIndex : -1;
    try {
        auto f = mag::constrainedFrame(model, frame, ikTracks, controls, preview, previewAmount);
        mag::applyFollows(model, f, follows);
        return f;
    } catch (const std::exception&) {
        auto f = model.frames.at(frame);
        mag::applySmart(model, f, controls, frame, preview, previewAmount);
        mag::applyFollows(model, f, follows);
        return f;
    }
}
} // namespace magwin
