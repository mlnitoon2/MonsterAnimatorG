#include "editor_internal.hpp"
#include <sstream>

namespace magwin {
namespace {
int previewIndex = -1, previewAt = -1;
float previewAmount = 0;
bool loadingFields = false;
bool fieldsDirty = false;
const int transformFields[] = {SmartX, SmartY, SmartAngle, SmartScaleX, SmartScaleY, SmartOpacity};
std::wstring fieldsContext;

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
mag::Pose readTransformFields() {
    std::vector<float> values;
    for (int id : transformFields) {
        std::wistringstream in(textOf(id));
        float v;
        if (!(in >> v) || !std::isfinite(v)) {
            throw std::runtime_error("Enter a valid number in every transform field.");
        }
        in >> std::ws;
        if (!in.eof()) {
            throw std::runtime_error("Invalid transform number.");
        }
        values.push_back(v);
    }
    if (std::abs(values[0]) > 1000000 || std::abs(values[1]) > 1000000 ||
        std::abs(values[2]) > 3600 || values[3] < 0.001f || values[3] > 10 || values[4] < 0.001f ||
        values[4] > 10 || std::abs(values[5]) > 1) {
        throw std::runtime_error("Invalid transform offsets (scale 0.001-10; opacity -1 to 1).");
    }
    return {values[0], values[1], values[2] * pi / 180, values[3], values[4], values[5]};
}
void loadTransformFields(const mag::Pose& p) {
    loadingFields = true;
    const float values[] = {p.x, p.y, p.rotation * 180 / pi, p.scaleX, p.scaleY, p.opacity};
    for (int j = 0; j < 6; ++j) {
        set(transformFields[j], decimal(values[j]));
    }
    loadingFields = false;
    fieldsDirty = false;
}
std::vector<std::size_t> matchingEffects(int i) {
    std::vector<std::size_t> result;
    if (i < 0 || !textOf(SmartName).empty()) {
        return result;
    }
    const auto targets = actionTargets();
    const auto& effects = smartControls()[i].effects;
    for (std::size_t j = 0; j < effects.size(); ++j) {
        const auto& e = effects[j];
        if (e.visibility == 0 && std::any_of(targets.begin(), targets.end(), [&](auto t) {
                return e.bone == t.bone && e.target == (t.bone ? model.bones[t.index].name
                                                               : model.sprites[t.index].name);
            })) {
            result.push_back(j);
        }
    }
    return result;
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
        (void)readTransformFields();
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
                effect.delta = readTransformFields();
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
        names.push_back(mag::isGlobalSquash(c) ? L"Global squash/stretch" : wide(c.name));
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
bool smartTransformMode() {
    return presetIndex() == TransformOffsets;
}
void smartFieldsChanged() {
    if (!loadingFields) {
        fieldsDirty = true;
    }
}
void smartAutoEdit() {
    if (loadingFields || !fieldsDirty || !smartTransformMode() || playing) {
        return;
    }
    fieldsDirty = false;
    const auto i = selectedDial();
    const auto matches = matchingEffects(i);
    if (matches.empty()) {
        return; // Draft for a new dial or unlinked target; do not silently bind it.
    }
    const auto p = readTransformFields();
    auto& effects = smartControls()[i].effects;
    auto differs = [&](const mag::Pose& d) {
        return d.x != p.x || d.y != p.y || d.rotation != p.rotation || d.scaleX != p.scaleX ||
               d.scaleY != p.scaleY || d.opacity != p.opacity;
    };
    if (std::none_of(matches.begin(), matches.end(),
                     [&](auto j) { return differs(effects[j].delta); })) {
        return;
    }
    remember();
    for (auto j : matches) {
        effects[j].delta = p;
    }
    dirty = true;
    // At neutral the edited action is intentionally not visible; the dial
    // remains at its current keyed value rather than silently changing animation.
    refreshSmartUI();
    refreshHistory();
    repaint();
    status(L"Dial updated.");
}
void smartPresetChanged() {
    switch (presetIndex()) {
    case TransformOffsets:
        fieldsContext.clear();
        loadTransformFields({0, 0, 0, 1, 1, 0});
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
    const bool global = i >= 0 && mag::isGlobalSquash(smartControls()[i]);
    float value = 0;
    bool keyed = false;
    std::wstring labelText = L"Action: 0%";
    if (i >= 0) {
        const auto& control = smartControls()[i];
        value = previewIndex == i ? previewAmount
                                  : mag::smartDriverValue(model, model.frames.at(frameIndex),
                                                          control, frameIndex);
        keyed = control.keys.contains(frameIndex);
        labelText = wide(control.name) + L": " +
                    std::to_wstring(static_cast<int>(std::lround(value * 100))) + L"%" +
                    (keyed ? L" | KEY" : L"") + L" (" + std::to_wstring(control.effects.size()) +
                    L" targets)";
    }
    const int position = int(std::lround(global ? mag::globalSquashPercent(value) : value * 100));
    if (global) {
        labelText = L"Global squash/stretch: " + std::to_wstring(position) + L"%" +
                    (keyed ? L" | KEY" : L"");
    }
    set(SmartValueLabel, labelText);
    const bool physical = i >= 0 && !smartControls()[i].driverBone.empty();
    const int minimum = global ? 80 : physical ? -100 : 0;
    const int maximum = global ? 125 : 100;
    if (SendDlgItemMessageW(mainWindow, SmartValue, TBM_GETRANGEMIN, 0, 0) != minimum ||
        SendDlgItemMessageW(mainWindow, SmartValue, TBM_GETRANGEMAX, 0, 0) != maximum) {
        SendDlgItemMessageW(mainWindow, SmartValue, TBM_SETRANGE, TRUE,
                            MAKELPARAM(minimum, maximum));
    }
    if (previewIndex < 0 &&
        SendDlgItemMessageW(mainWindow, SmartValue, TBM_GETPOS, 0, 0) != position) {
        SendDlgItemMessageW(mainWindow, SmartValue, TBM_SETPOS, TRUE, position);
    }
    const auto targets = actionTargets();
    const int mode = presetIndex();
    const auto matches = matchingEffects(i);
    if (mode == TransformOffsets) {
        // Reload the stored definition when the selected dial or linked target
        // changes. Do not replace an in-progress edit on a routine redraw.
        std::wstring context = std::to_wstring(project.active) + L":" + std::to_wstring(i);
        for (auto j : matches) {
            context += L":" + wide(smartControls()[i].effects[j].target);
        }
        if (!matches.empty() && !fieldsDirty) {
            loadTransformFields(smartControls()[i].effects[matches.front()].delta);
        } else if (context != fieldsContext && matches.empty()) {
            fieldsDirty = false;
        }
        fieldsContext = std::move(context);
    }
    const bool driven = i >= 0 && !smartControls()[i].driverBone.empty();
    EnableWindow(GetDlgItem(mainWindow, SmartValue), i >= 0 && !driven && !playing);
    EnableWindow(GetDlgItem(mainWindow, SmartRemove), i >= 0 && !playing);
    EnableWindow(GetDlgItem(mainWindow, SmartDeleteKey), i >= 0 && !driven && keyed && !playing);
    const auto selected = selectedTarget();
    EnableWindow(GetDlgItem(mainWindow, SmartDriverBind),
                 i >= 0 && !global && selected && selected->bone && !playing);
    EnableWindow(GetDlgItem(mainWindow, SmartDriverClear), driven && !playing);
    set(SmartDriverLabel, driven ? L"Driver: " + wide(smartControls()[i].driverBone) +
                                       L" | Move/rotate bone to animate"
                                 : L"Bone driver: select axis and distance, then choose a bone");
    const bool hasTargets = !targets.empty() && !playing;
    EnableWindow(GetDlgItem(mainWindow, SmartNew), hasTargets);
    EnableWindow(GetDlgItem(mainWindow, SmartLink), i >= 0 && !global && hasTargets);
    EnableWindow(GetDlgItem(mainWindow, SmartParams),
                 !playing &&
                     (mode == TransformOffsets || mode == CapturePoses || mode == VisibleInterval));
    std::wstring hint = std::to_wstring(targets.size()) + L" selected | ";
    switch (mode) {
    case TransformOffsets:
        if (matches.empty()) {
            hint += L"Draft: New dial or Link selected";
        } else {
            hint += L"Linked transform: edits save automatically";
        }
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
        hint += L"Add [Random] to dial name for one target per peak";
        break;
    }
    set(SmartHint, global ? L"Built-in track: animate the entire rig" : hint);
}
void smartNew(bool link) {
    clearSmartPreview();
    auto effectsToAdd = selectedEffects();
    auto i = selectedDial();
    auto& controls = smartControls();
    if (link && i >= 0 && mag::isGlobalSquash(controls[i])) {
        throw std::runtime_error("Global squash/stretch does not need linked targets.");
    }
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
        if (name == mag::globalSquashName) {
            throw std::runtime_error("Reserved built-in dial name.");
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
    status(L"Dial ready.");
}
bool smartPhysicalDriver(std::uint32_t bone) {
    if (project.clips.empty() || bone >= model.bones.size()) {
        return false;
    }
    return std::any_of(smartControls().begin(), smartControls().end(),
                       [&](const auto& c) { return c.driverBone == model.bones[bone].name; });
}
bool smartTranslationDriver(std::uint32_t bone) {
    if (project.clips.empty() || bone >= model.bones.size()) {
        return false;
    }
    return std::any_of(smartControls().begin(), smartControls().end(), [&](const auto& c) {
        return c.driverAxis < 2 && c.driverBone == model.bones[bone].name;
    });
}
void smartBindDriver(bool clear) {
    const auto i = selectedDial();
    if (i < 0) {
        return;
    }
    auto& control = smartControls()[i];
    if (mag::isGlobalSquash(control)) {
        return;
    }
    if (clear) {
        if (control.driverBone.empty()) {
            return;
        }
        remember();
        control.driverBone.clear();
    } else {
        auto t = selectedTarget();
        if (!t || !t->bone) {
            throw std::runtime_error("Select the controller bone first.");
        }
        const auto& name = model.bones[t->index].name;
        if (std::any_of(control.effects.begin(), control.effects.end(),
                        [&](const auto& e) { return e.bone && e.target == name; })) {
            throw std::runtime_error(
                "Use a separate controller bone, not a bone affected by this dial.");
        }
        const int axis =
            static_cast<int>(SendDlgItemMessageW(mainWindow, SmartDriverAxis, CB_GETCURSEL, 0, 0));
        float span = fieldFloat(SmartDriverSpan, -100000, 100000);
        if (axis < 0 || axis > 2 || std::abs(span) < 0.01f) {
            throw std::runtime_error("Choose a driver axis and a nonzero distance or angle.");
        }
        const auto& p = model.frames.at(frameIndex).bones.at(t->index);
        const float neutral = axis == 0 ? p.x : axis == 1 ? p.y : p.rotation;
        remember();
        control.driverBone = name;
        control.driverAxis = static_cast<std::uint32_t>(axis);
        control.driverNeutral = neutral;
        control.driverSpan = axis == 2 ? span * pi / 180 : span;
    }
    clearSmartPreview();
    dirty = true;
    refreshSmartUI();
    refreshHistory();
    repaint();
    status(clear ? L"Driver removed." : L"Driver linked.");
}
void smartKey() {
    const auto i = selectedDial();
    if (i < 0 || !smartControls()[i].driverBone.empty()) {
        return;
    }
    auto& c = smartControls()[i];
    const float position =
        static_cast<float>(SendDlgItemMessageW(mainWindow, SmartValue, TBM_GETPOS, 0, 0));
    const float value = mag::isGlobalSquash(c) ? mag::globalSquashValue(position) : position / 100;
    clearSmartPreview();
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
    status(L"Dial keyed at frame " + std::to_wstring(frameIndex + 1) + L".");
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
        keys[0] = mag::smartNeutral(smartControls()[i]);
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
    clearTimelineSelection();
    dopeScroll = std::clamp(dopeScroll, 0, std::max(0, dopeRows() - dopeVisible()));
    dirty = true;
    chooseDial(controls.empty() ? -1 : std::min(i, static_cast<int>(controls.size()) - 1));
    refreshSmartUI();
    refreshHistory();
    repaint();
}
void smartSlider(UINT code, UINT position) {
    const auto i = selectedDial();
    if (i < 0 || playing || !smartControls()[i].driverBone.empty()) {
        return;
    }
    const bool global = mag::isGlobalSquash(smartControls()[i]);
    if (code == TB_THUMBTRACK) {
        previewIndex = i;
        previewAt = frameIndex;
        previewAmount = std::clamp(
            global ? mag::globalSquashValue(float(position)) : position / 100.0f, 0.0f, 1.0f);
        refreshSmartUI();
        repaint();
    } else if (code == TB_THUMBPOSITION) {
        SendDlgItemMessageW(mainWindow, SmartValue, TBM_SETPOS, TRUE, position);
        smartKey();
    } else if (code == TB_ENDTRACK || code == TB_LINEUP || code == TB_LINEDOWN ||
               code == TB_PAGEUP || code == TB_PAGEDOWN || code == TB_TOP || code == TB_BOTTOM) {
        if (code == TB_ENDTRACK && previewIndex == i && previewAt == frameIndex) {
            SendDlgItemMessageW(mainWindow, SmartValue, TBM_SETPOS, TRUE,
                                std::lround(global ? mag::globalSquashPercent(previewAmount)
                                                   : previewAmount * 100));
        }
        smartKey();
    }
}
namespace {
mag::SpringTracks springPreviewTracks;
bool springPreviewValid = false;
} // namespace
void invalidateSpringPreview() {
    springPreviewValid = false;
    springPreviewTracks.clear();
}
mag::Frame smartPreviewFrame(std::size_t frame) {
    const auto& controls = smartControls();
    const int preview = !playing && static_cast<int>(frame) == previewAt ? previewIndex : -1;
    try {
        auto f = mag::constrainedFrame(model, frame, ikTracks, controls, preview, previewAmount,
                                       follows);
        if (!springPreviewValid) {
            springPreviewTracks = mag::evaluateSprings(model, ikTracks, controls, follows,
                                                       project.clips.at(project.active).springs);
            springPreviewValid = true;
        }
        mag::applySprings(f, frame, springPreviewTracks);
        mag::applyFollows(model, f, follows);
        return f;
    } catch (const std::exception&) {
        auto f = model.frames.at(frame);
        mag::applySmart(model, f, controls, frame, preview, previewAmount);
        mag::applyGlobalSquash(model, f, controls, frame, follows, preview, previewAmount);
        mag::applyFollows(model, f, follows);
        return f;
    }
}
} // namespace magwin
