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
std::wstring presetName(int i) {
    switch (i) {
    case 0:
        return L"Blink";
    case 1:
        return L"Eyelid reveal";
    case 2:
        return L"Eyelid hide";
    case 3:
        return L"Head squash";
    case 4:
        return L"Head stretch";
    default:
        return L"Action";
    }
}
int presetIndex() {
    return static_cast<int>(SendDlgItemMessageW(mainWindow, SmartPreset, CB_GETCURSEL, 0, 0));
}
mag::SmartEffect selectedEffect() {
    const auto t = selectedTarget();
    if (!t) {
        throw std::runtime_error("Select a sprite or bone to control.");
    }
    mag::SmartEffect effect;
    effect.bone = t->bone;
    effect.target = t->bone ? model.bones[t->index].name : model.sprites[t->index].name;
    auto params = textOf(SmartParams);
    std::replace(params.begin(), params.end(), L',', L' ');
    std::wistringstream in(params);
    auto& p = effect.delta;
    float angle = 0;
    if (!(in >> p.x >> p.y >> angle >> p.scaleX >> p.scaleY >> p.opacity)) {
        throw std::runtime_error(
            "Enter six action values: X, Y, degrees, scale X, scale Y, opacity.");
    }
    in >> std::ws;
    if (!in.eof() || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(angle) ||
        !std::isfinite(p.scaleX) || !std::isfinite(p.scaleY) || !std::isfinite(p.opacity) ||
        std::abs(p.x) > 1000000 || std::abs(p.y) > 1000000 || std::abs(angle) > 3600 ||
        p.scaleX < 0.001f || p.scaleX > 10 || p.scaleY < 0.001f || p.scaleY > 10 ||
        p.opacity < -1 || p.opacity > 1) {
        throw std::runtime_error(
            "Invalid smart bone parameters (scale 0.001-10, opacity -1 to 1).");
    }
    p.rotation = angle * pi / 180;
    const auto preset = presetIndex();
    if (preset == 1 || preset == 2) {
        if (t->bone) {
            throw std::runtime_error("Eyelid visibility presets need a sprite.");
        }
        effect.visibility = preset == 1 ? 1 : 2;
    }
    auto base = mag::poseAt(model, *t, frameIndex);
    if (!base) {
        const auto& keys = track(*t);
        auto next = keys.upper_bound(frameIndex);
        for (auto prev = next; prev != keys.begin() && !base;) {
            base = (--prev)->second;
        }
        for (; next != keys.end() && !base; ++next) {
            base = next->second;
        }
    }
    if (!base) {
        throw std::runtime_error("Give the target a visible pose before creating a smart bone.");
    }
    effect.reference = *base;
    return effect;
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
    const auto preset = presetIndex();
    switch (preset) {
    case 0:
        set(SmartParams, L"0, 0, 0, 1, 0.05, 0");
        break;
    case 1:
    case 2:
        set(SmartParams, L"0, 0, 0, 1, 1, 0");
        break;
    case 3:
        set(SmartParams, L"0, 0, 0, 1.25, 0.8, 0");
        break;
    case 4:
        set(SmartParams, L"0, 0, 0, 0.8, 1.25, 0");
        break;
    default:
        set(SmartParams, L"0, 0, 0, 1, 1, 0");
        break;
    }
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
    const auto target = selectedTarget();
    for (int id : {SmartValue, SmartKey, SmartRemove}) {
        EnableWindow(GetDlgItem(mainWindow, id), i >= 0 && !playing);
    }
    EnableWindow(GetDlgItem(mainWindow, SmartDeleteKey), i >= 0 && keyed && !playing);
    EnableWindow(GetDlgItem(mainWindow, SmartNew), target.has_value() && !playing);
    EnableWindow(GetDlgItem(mainWindow, SmartLink), i >= 0 && target.has_value() && !playing);
    set(SmartHint, target ? L"Target: " +
                                wide(target->bone ? model.bones[target->index].name
                                                  : model.sprites[target->index].name) +
                                L" | X, Y, degrees, scale X/Y, opacity"
                          : L"Select a sprite or bone. New creates a dial; Link adds a target.");
}
void smartNew(bool link) {
    clearSmartPreview();
    auto effect = selectedEffect();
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
            name = utf8(presetName(presetIndex())) + " - " + effect.target;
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
    remember();
    if (!link) {
        mag::SmartControl control;
        control.name = std::move(name);
        control.effects.push_back(std::move(effect));
        controls.push_back(std::move(control));
        i = static_cast<int>(controls.size() - 1);
    } else {
        auto& effects = controls[i].effects;
        auto it = std::find_if(effects.begin(), effects.end(), [&](const auto& e) {
            return e.bone == effect.bone && e.target == effect.target;
        });
        if (it == effects.end()) {
            if (effects.size() >= 1024) {
                throw std::runtime_error("Smart bone target limit reached.");
            }
            effects.push_back(std::move(effect));
        } else {
            *it = std::move(effect);
        }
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
