#include "mag/clip_line.hpp"
#include "editor_internal.hpp"
#include <cwchar>

namespace magwin {
RectF fitted(const RECT& r, float w, float h) {
    const float s = std::min(float(r.right - r.left) / w, float(r.bottom - r.top) / h);
    return {float(r.left) + (float(r.right - r.left) - w * s) / 2,
            float(r.top) + (float(r.bottom - r.top) - h * s) / 2, w * s, h * s};
}
RectF zoomed(RectF r, const ViewZoom& z) {
    r.X += (r.Width - r.Width * z.zoom) / 2 + z.x;
    r.Y += (r.Height - r.Height * z.zoom) / 2 + z.y;
    r.Width *= z.zoom;
    r.Height *= z.zoom;
    return r;
}
RectF rigRect() {
    return zoomed(fitted(rigView, float(model.width), float(model.height)), rigZoom);
}
RectF atlasRect() {
    const auto& a = model.atlases[atlasIndex];
    return zoomed(fitted(atlasView, float(a.width), float(a.height)), atlasZoom);
}
PointF atlasPoint(POINT p) {
    const auto r = atlasRect();
    const auto& a = model.atlases[atlasIndex];
    return {std::clamp((p.x - r.X) * a.width / r.Width, 0.0f, float(a.width)),
            std::clamp((p.y - r.Y) * a.height / r.Height, 0.0f, float(a.height))};
}
bool contains(const RectF& r, POINT p) {
    return p.x >= r.X && p.y >= r.Y && p.x < r.GetRight() && p.y < r.GetBottom();
}
bool canCrop() {
    return atlasIndex >= 0 && static_cast<std::size_t>(atlasIndex) < sheets.size() &&
           sheets[atlasIndex].bitmap != nullptr;
}
void trimExisting() {
    if (spriteIndex < 0) {
        throw std::runtime_error("Select a sprite.");
    }
    const auto& s = model.sprites[spriteIndex];
    const auto& atlas = model.atlases[s.atlas];
    if (s.atlas >= sheets.size() || !sheets[s.atlas].bitmap) {
        throw std::runtime_error("Load the sprite sheet first.");
    }
    auto c = mag::trimCrop(s.crop, sheets[s.atlas].pixels, atlas.width, atlas.height);
    if (c.width == s.crop.width && c.height == s.crop.height) {
        status(L"Crop already tight, or entirely transparent.");
        return;
    }
    remember();
    mag::replaceCrop(model, static_cast<std::uint32_t>(spriteIndex), c);
    dirty = true;
    refreshTimeline();
    refreshInspector();
    repaint();
    status(L"Crop trimmed.");
}
// Measure changes from the original mouse-down so grabbing the outer
// half of a handle never moves the edge by the handle's hit radius.
std::optional<mag::Crop> resizedCrop() {
    if (!recropMode || !canCrop() || spriteIndex < 0 ||
        static_cast<std::size_t>(spriteIndex) >= model.sprites.size() ||
        model.sprites[spriteIndex].atlas != static_cast<std::uint32_t>(atlasIndex)) {
        return {};
    }
    const auto& sheet = model.atlases[atlasIndex];
    const auto r = atlasRect();
    if (r.Width <= 0 || r.Height <= 0) {
        return {};
    }
    auto c = model.sprites[spriteIndex].crop;
    auto resize = [](float start, float end, float origin, float scale, unsigned limit,
                     unsigned& pos, unsigned& size, bool& hit) {
        const float lo = origin + pos * scale, hi = lo + size * scale;
        if (start < lo - 7 || start > hi + 7) {
            return false;
        }
        const auto delta = std::lround((end - start) / scale);
        const long right = long(pos + size);
        if (std::abs(start - lo) <= 7 && start <= (lo + hi) / 2) {
            pos = static_cast<unsigned>(std::clamp(long(pos) + delta, 0L, right - 1));
            size = static_cast<unsigned>(right) - pos;
            hit = true;
        } else if (std::abs(start - hi) <= 7) {
            size =
                static_cast<unsigned>(std::clamp(right + delta, long(pos) + 1, long(limit))) - pos;
            hit = true;
        }
        return true;
    };
    bool hit = false;
    if (!resize(float(dragStart.x), float(dragEnd.x), r.X, r.Width / sheet.width, sheet.width, c.x,
                c.width, hit) ||
        !resize(float(dragStart.y), float(dragEnd.y), r.Y, r.Height / sheet.height, sheet.height,
                c.y, c.height, hit) ||
        !hit) {
        return {};
    }
    return c;
}
void createSprite() {
    if (const auto next = resizedCrop()) {
        const auto old = model.sprites[spriteIndex].crop;
        if (next->x != old.x || next->y != old.y || next->width != old.width ||
            next->height != old.height) {
            remember();
            mag::replaceCrop(model, static_cast<std::uint32_t>(spriteIndex), *next);
            dirty = true;
            refreshInspector();
            refreshTimeline();
            status(L"Crop updated. Drag another edge or press Esc to finish.");
        }
        return;
    }
    if (std::abs(dragStart.x - dragEnd.x) < 2 || std::abs(dragStart.y - dragEnd.y) < 2) {
        return;
    }
    const auto a = atlasPoint(dragStart), b = atlasPoint(dragEnd);
    auto x = static_cast<std::uint32_t>(std::floor(std::min(a.X, b.X)));
    auto y = static_cast<std::uint32_t>(std::floor(std::min(a.Y, b.Y)));
    auto right = static_cast<std::uint32_t>(std::ceil(std::max(a.X, b.X)));
    auto bottom = static_cast<std::uint32_t>(std::ceil(std::max(a.Y, b.Y)));
    if (right <= x || bottom <= y) {
        return;
    }
    if (!recropMode && (model.sprites.size() >= 10000 ||
                        std::uint64_t(model.frames.size()) *
                                (4 + 24 * model.bones.size() + 28 * (model.sprites.size() + 1)) >
                            mag::maxPayload / 2)) {
        throw std::runtime_error("Sprite limit reached.");
    }
    mag::Crop crop{x, y, right - x, bottom - y};
    const auto& atlas = model.atlases[atlasIndex];
    auto better = mag::trimCrop(crop, sheets[atlasIndex].pixels, atlas.width, atlas.height);
    if (better.width != crop.width || better.height != crop.height) {
        auto msg = L"Remove transparent margins?\n" + std::to_wstring(crop.width) + L" x " +
                   std::to_wstring(crop.height) + L" -> " + std::to_wstring(better.width) + L" x " +
                   std::to_wstring(better.height) + L" pixels.";
        if (MessageBoxW(mainWindow, msg.c_str(), L"Better crop?", MB_YESNO | MB_ICONQUESTION) ==
            IDYES) {
            crop = better;
        }
    }
    if (recropMode) {
        if (spriteIndex < 0 ||
            model.sprites[spriteIndex].atlas != static_cast<std::uint32_t>(atlasIndex)) {
            throw std::runtime_error("Select a sprite on this atlas to re-crop.");
        }
        remember();
        mag::replaceCrop(model, static_cast<std::uint32_t>(spriteIndex), crop);
        recropMode = false;
        dirty = true;
        refreshTimeline();
        refreshInspector();
        status(L"Crop replaced.");
        return;
    }
    mag::Sprite s;
    for (std::size_t n = model.sprites.size() + 1;; ++n) {
        s.name = "sprite_" + std::to_string(n);
        if (std::none_of(model.sprites.begin(), model.sprites.end(),
                         [&](const auto& item) { return item.name == s.name; })) {
            break;
        }
    }
    s.atlas = static_cast<std::uint32_t>(atlasIndex);
    s.crop = crop;
    s.pivotX = crop.width / 2.0f;
    s.pivotY = crop.height / 2.0f;
    remember();
    spriteIndex = static_cast<int>(model.sprites.size());
    model.sprites.push_back(s);
    mag::Pose p;
    p.x = model.width / 2.0f;
    p.y = model.height / 2.0f;
    for (auto& f : model.frames) {
        f.sprites.push_back({static_cast<std::uint32_t>(spriteIndex), p});
    }
    spriteKeys.push_back({{0, p}});
    spriteKeys.back().curves[0] = {mag::Ease::SmoothBezier};
    renameBone = false;
    dirty = true;
    set(NameField, wide(s.name));
    refreshLists();
    refreshTimeline();
    scenePage = 1;
    inspectorPage = 0;
    inspectorOffset = 0;
    relayout();
    status(L"Sprite created.");
}
std::vector<Affine> worldBones(const mag::Frame& f) {
    std::vector<Affine> world;
    world.reserve(model.bones.size());
    for (std::size_t i = 0; i < model.bones.size(); ++i) {
        auto t = transform(f.bones[i]);
        const auto parent = model.bones[i].parent;
        if (parent != mag::noBone) {
            t = compose(world[parent], t);
        }
        world.push_back(t);
    }
    return world;
}
namespace {
struct SpringDialogOptions {
    float frequency = 4, damping = 0.35f, limit = 40, length = 40, direction = -90;
};
constexpr int springFrequency = 410, springDamping = 411, springLimit = 412, springLength = 413,
              springDirection = 414, springPreset = 415;
struct SpringPreset {
    const wchar_t* name;
    float frequency, damping, limit;
};
constexpr SpringPreset springPresets[] = {
    {L"Balanced / custom", 4.0f, 0.35f, 40},
    {L"Leaf (light and floppy)", 4.0f, 0.25f, 45},
    {L"Antenna (quick wobble)", 6.5f, 0.20f, 35},
    {L"Ear (soft flap)", 3.5f, 0.40f, 50},
    {L"Tail (slow sway)", 2.2f, 0.35f, 55},
    {L"Hair / tuft", 5.0f, 0.30f, 40},
    {L"Feather", 5.5f, 0.22f, 45},
    {L"Tentacle / vine", 2.8f, 0.25f, 65},
    {L"Loose limb", 2.5f, 0.48f, 55},
    {L"Dangling accessory", 3.0f, 0.18f, 70},
    {L"Heavy / stiff part", 7.0f, 0.75f, 15},
};
struct ParticleOptions {
    mag::Emitter e;
    int sprite = 0;
    bool exists = false;
};
static auto fxFields(mag::Emitter& e) {
    return std::array<float*, 10>{&e.rate,    &e.life,  &e.speed, &e.direction, &e.spread,
                                  &e.gravity, &e.start, &e.end,   &e.spin,      &e.opacity};
}
INT_PTR CALLBACK particleDialog(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    constexpr int preset = 600, source = 601, first = 602;
    static const mag::Emitter presets[] = {{},
                                           {"", 6, 3, 30, -90, 42, -10, .5f, 2, 40, .5f},
                                           {"", 28, .65f, 175, -90, 85, 290, .22f, .04f, 200, 1},
                                           {"", 12, 2, 42, -90, 55, -8, .15f, .55f, 15, .85f},
                                           {"", 35, .8f, 190, -90, 105, 500, .4f, .14f, 95, 1}};
    auto fill = [&](mag::Emitter e) {
        int id = first;
        for (auto* v : fxFields(e)) {
            SetDlgItemTextW(w, id++, decimal(*v).c_str());
        }
    };
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(w, DWLP_USER, lp);
        auto* o = reinterpret_cast<ParticleOptions*>(lp);
        SetWindowTextW(w, L"Bone particles");
        auto control = [&](const wchar_t* cls, const wchar_t* title, DWORD style, int x, int y,
                           int width, int height, int id, DWORD ex = 0) {
            RECT r{x, y, x + width, y + height};
            MapDialogRect(w, &r);
            auto child = CreateWindowExW(ex, cls, title, WS_CHILD | WS_VISIBLE | style, r.left,
                                         r.top, r.right - r.left, r.bottom - r.top, w,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                         GetModuleHandleW(nullptr), nullptr);
            SendMessageW(child, WM_SETFONT,
                         reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        };

        control(L"STATIC", L"Template", 0, 10, 12, 62, 12, -1);
        control(L"STATIC", L"Source sprite", 0, 10, 34, 62, 12, -1);
        for (int id : {preset, source}) {
            control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 76,
                    id == preset ? 9 : 31, 217, 140, id);
        }
        for (auto label : {L"Steam", L"Smoke", L"Sparks", L"Bubbles", L"Splash", L"Custom"}) {
            SendDlgItemMessageW(w, preset, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        }
        for (auto& s : model.sprites) {
            SendDlgItemMessageW(w, source, CB_ADDSTRING, 0,
                                reinterpret_cast<LPARAM>(wide(s.name).c_str()));
        }
        SendDlgItemMessageW(w, preset, CB_SETCURSEL, o->exists ? 5 : 0, 0);
        SendDlgItemMessageW(w, source, CB_SETCURSEL, o->sprite, 0);
        control(L"STATIC", L"Emission", 0, 10, 59, 125, 13, -1);
        control(L"STATIC", L"Motion and fade", 0, 158, 59, 125, 13, -1);
        int i = 0;
        for (auto label : {L"Rate / sec", L"Lifetime (s)", L"Speed (px/s)", L"Angle (deg)",
                           L"Spread (deg)", L"Gravity (px/s^2)", L"Start scale", L"End scale",
                           L"Spin (deg/s)", L"Opacity (0-1)"}) {
            int x = 10 + 148 * (i / 5), y = 76 + 21 * (i % 5);
            control(L"STATIC", label, 0, x, y + 2, 79, 14, -1);
            control(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, x + 81, y, 54, 15, first + i++,
                    WS_EX_CLIENTEDGE);
        }
        fill(o->e);
        control(L"STATIC",
                L"Angles start at right. Use -90 for up. Hide the original sprite to show only the "
                L"emitted copies.",
                0, 10, 186, 280, 26, -1);
        if (o->exists) {
            control(L"BUTTON", L"Remove", WS_TABSTOP, 10, 218, 64, 18, IDNO);
        }
        control(L"BUTTON", L"Cancel", WS_TABSTOP, 156, 218, 64, 18, IDCANCEL);
        control(L"BUTTON", L"Apply", WS_TABSTOP | BS_DEFPUSHBUTTON, 228, 218, 65, 18, IDOK);
        return TRUE;
    }
    if (msg == WM_CLOSE) {
        EndDialog(w, IDCANCEL);
        return TRUE;
    }
    if (msg != WM_COMMAND) {
        return FALSE;
    }
    int id = LOWORD(wp);
    if (id >= first && id < first + 10 && HIWORD(wp) == EN_CHANGE &&
        GetFocus() == GetDlgItem(w, id)) {
        SendDlgItemMessageW(w, preset, CB_SETCURSEL, 5, 0);
        return TRUE;
    }
    if (id == preset && HIWORD(wp) == CBN_SELCHANGE) {
        auto n = SendDlgItemMessageW(w, preset, CB_GETCURSEL, 0, 0);
        if (n >= 0 && n < 5) {
            fill(presets[n]);
        }
        return TRUE;
    }
    if (id == IDOK) {
        auto* o = reinterpret_cast<ParticleOptions*>(GetWindowLongPtrW(w, DWLP_USER));
        try {
            o->sprite = int(SendDlgItemMessageW(w, source, CB_GETCURSEL, 0, 0));
            o->e.sprite = model.sprites.at(o->sprite).name;
            int index = first;
            for (auto* v : fxFields(o->e)) {
                wchar_t text[64]{};
                GetDlgItemTextW(w, index++, text, 64);
                std::size_t n = 0;
                *v = std::stof(text, &n);
                if (n != std::wcslen(text)) {
                    throw std::invalid_argument("number");
                }
            }
            if (!mag::validEmitter(o->e)) {
                throw std::invalid_argument("range");
            }
        } catch (...) {
            MessageBoxW(
                w,
                L"Rate 1-120, lifetime 0.05-12, rate x lifetime at most 256. Speed 0-4096, angle "
                L"+-360, spread 0-360, gravity +-4096, scale 0-32, spin +-1440, opacity 0-1.",
                L"Check particle settings", MB_ICONWARNING);
            return TRUE;
        }
    }
    if (id == IDOK || id == IDNO || id == IDCANCEL) {
        EndDialog(w, id);
        return TRUE;
    }
    return FALSE;
}
INT_PTR CALLBACK springDialog(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(w, DWLP_USER, lp);
        const auto* options = reinterpret_cast<const SpringDialogOptions*>(lp);
        SetWindowTextW(w, L"Spring physics");
        auto control = [&](const wchar_t* cls, const wchar_t* title, DWORD style, int x, int y,
                           int width, int height, int id, DWORD ex = 0) {
            RECT r{x, y, x + width, y + height};
            MapDialogRect(w, &r);
            auto child = CreateWindowExW(ex, cls, title, WS_CHILD | WS_VISIBLE | style, r.left,
                                         r.top, r.right - r.left, r.bottom - r.top, w,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                         GetModuleHandleW(nullptr), nullptr);
            SendMessageW(child, WM_SETFONT,
                         reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        };
        auto field = [&](const wchar_t* label, int id, float value, int y) {
            control(L"STATIC", label, 0, 8, y + 2, 175, 12, -1);
            control(L"EDIT", decimal(value).c_str(), WS_TABSTOP | ES_AUTOHSCROLL, 190, y, 58, 14,
                    id, WS_EX_CLIENTEDGE);
        };
        control(L"STATIC", L"Add follow-through to the selected bone using its animated motion.", 0,
                8, 6, 240, 22, -1);
        control(L"STATIC", L"Motion preset", 0, 8, 33, 65, 12, -1);
        control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 78, 30, 170, 150,
                springPreset);
        for (const auto& preset : springPresets) {
            SendDlgItemMessageW(w, springPreset, CB_ADDSTRING, 0,
                                reinterpret_cast<LPARAM>(preset.name));
        }
        SendDlgItemMessageW(w, springPreset, CB_SETCURSEL, 0, 0);
        field(L"Stiffness (frequency, Hz)", springFrequency, options->frequency, 54);
        field(L"Damping (lower = more bounce)", springDamping, options->damping, 72);
        field(L"Maximum swing (degrees)", springLimit, options->limit, 90);
        field(L"Virtual tip length (pixels)", springLength, options->length, 108);
        field(L"Tip direction (0 right, -90 up)", springDirection, options->direction, 126);
        control(L"STATIC", L"Live constraint; original animation keys are preserved.", 0, 8, 147,
                240, 24, -1);
        control(L"BUTTON", L"Apply", WS_TABSTOP | BS_DEFPUSHBUTTON, 108, 174, 74, 17, IDOK);
        control(L"BUTTON", L"Remove", WS_TABSTOP, 25, 174, 74, 17, IDNO);
        control(L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, 188, 174, 60, 17, IDCANCEL);
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == springPreset && HIWORD(wp) == CBN_SELCHANGE) {
        const auto selected = SendDlgItemMessageW(w, springPreset, CB_GETCURSEL, 0, 0);
        if (selected >= 0 && selected < static_cast<LRESULT>(std::size(springPresets))) {
            const auto& preset = springPresets[selected];
            SetDlgItemTextW(w, springFrequency, decimal(preset.frequency).c_str());
            SetDlgItemTextW(w, springDamping, decimal(preset.damping).c_str());
            SetDlgItemTextW(w, springLimit, decimal(preset.limit).c_str());
        }
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK) {
        auto* options = reinterpret_cast<SpringDialogOptions*>(GetWindowLongPtrW(w, DWLP_USER));
        auto field = [&](int id, float low, float high) {
            wchar_t value[64]{};
            GetDlgItemTextW(w, id, value, 64);
            std::size_t n = 0;
            auto number = std::stof(value, &n);
            if (n != std::wcslen(value) || !std::isfinite(number) || number < low ||
                number > high) {
                throw std::invalid_argument("Invalid spring setting.");
            }
            return number;
        };
        try {
            SpringDialogOptions next;
            next.frequency = field(springFrequency, 0.5f, 12);
            next.damping = field(springDamping, 0.05f, 2);
            next.limit = field(springLimit, 0, 90);
            next.length = field(springLength, 1, 8192);
            next.direction = field(springDirection, -360, 360);
            *options = next;
            EndDialog(w, IDOK);
        } catch (const std::exception&) {
            MessageBoxW(w,
                        L"Use stiffness 0.5-12, damping 0.05-2, swing 0-90, length 1-8192, and "
                        L"direction -360 to 360.",
                        L"Spring physics", MB_OK | MB_ICONWARNING);
        }
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDNO) {
        EndDialog(w, IDNO);
        return TRUE;
    }
    if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
        EndDialog(w, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}
} // namespace

void editFX(int id) {
    auto target = selectedTarget();
    if (playing || !target || target->bone != (id == ParticleSettings) || model.sprites.empty()) {
        status(
            L"Pause and select a bone for particles or a sprite for color. Import a sprite first.");
        return;
    }
    if (target->bone) {
        auto name = model.bones.at(target->index).name;
        ParticleOptions o;
        if (auto it = model.emitters.find(name); it != model.emitters.end()) {
            o.exists = true;
            o.e = it->second;
            for (int i = 0; i < int(model.sprites.size()); ++i) {
                if (model.sprites[i].name == o.e.sprite) {
                    o.sprite = i;
                }
            }
        } else if (model.emitters.size() >= 32) {
            status(L"Limit of 32 emitters per clip.");
            return;
        }
        struct alignas(4) Template {
            DLGTEMPLATE dialog;
            WORD menu = 0, windowClass = 0, title = 0;
        } t{};
        t.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
        t.dialog.cx = 303;
        t.dialog.cy = 246;
        auto choice = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &t.dialog, mainWindow,
                                              particleDialog, reinterpret_cast<LPARAM>(&o));
        if (choice != IDOK && choice != IDNO) {
            return;
        }
        remember();
        if (choice == IDOK) {
            model.emitters[name] = o.e;
        } else {
            model.emitters.erase(name);
        }
        InvalidateRect(GetDlgItem(mainWindow, BoneList), nullptr, FALSE);
        status(choice == IDOK ? L"Emitter saved on " + wide(name)
                              : L"Emitter removed from " + wide(name));
    } else {
        const auto targets = selectedSpriteTargets();
        if (targets.empty()) {
            return;
        }
        mag::Tint color = 0xffffff;
        if (id == SpriteTint) {
            static COLORREF custom[16]{};
            CHOOSECOLORW cc{};
            cc.lStructSize = sizeof(cc);
            cc.hwndOwner = mainWindow;
            cc.lpCustColors = custom;
            cc.Flags = CC_RGBINIT | CC_FULLOPEN;
            auto c = mag::tintAt(model, model.sprites.at(target->index).name, frameIndex);
            cc.rgbResult = RGB(c >> 16, c >> 8, c);
            if (!ChooseColorW(&cc)) {
                return;
            }
            color = (unsigned(GetRValue(cc.rgbResult)) << 16) |
                    (unsigned(GetGValue(cc.rgbResult)) << 8) | GetBValue(cc.rgbResult);
        }
        int changed = 0;
        for (auto t : targets) {
            auto& name = model.sprites.at(t.index).name;
            auto it = model.tints.find(name);
            bool keyed = it != model.tints.end() && it->second.contains(frameIndex);
            if (id == RemoveTint ? !keyed : keyed && it->second.at(frameIndex) == color) {
                continue;
            }
            if (!changed) {
                remember();
            }
            ++changed;
            if (id == RemoveTint) {
                it->second.erase(frameIndex);
                if (it->second.empty()) {
                    model.tints.erase(it);
                }
            } else {
                model.tints[name][frameIndex] = color;
            }
        }
        if (!changed) {
            status(L"No color keys changed.");
            return;
        }
        status(std::to_wstring(changed) +
               (id == RemoveTint ? L" color keys removed." : L" color keys set."));
    }
    dirty = true;
    refreshInspector();
    refreshTimeline();
    refreshHistory();
    InvalidateRect(mainWindow, nullptr, FALSE);
}
void editSpringPhysics() {
    const auto target = selectedTarget();
    if (!target || !target->bone || model.bones.at(target->index).parent == mag::noBone) {
        status(L"Select a child bone for the spring (for example, a leaf or antenna).");
        return;
    }
    const auto bone = target->index;
    const auto name = model.bones[bone].name;
    // Springs are evaluated after IK; don't allow them to move a pinned chain.
    for (const auto& [tip, keys] : ikTracks) {
        if (keys.empty()) {
            continue;
        }
        for (auto joint = tip; joint != mag::noBone; joint = model.bones.at(joint).parent) {
            if (joint == bone) {
                status(L"Choose a spring bone outside the IK chain.");
                return;
            }
        }
    }
    SpringDialogOptions options;
    constexpr float radians = 0.017453292519943295f;
    // Infer a virtual tip from the first child where possible; leaf bones default upwards.
    for (std::size_t i = bone + 1; i < model.bones.size(); ++i) {
        if (model.bones[i].parent == bone) {
            const auto& p = model.frames[frameIndex].bones[i];
            const auto length = std::hypot(p.x, p.y);
            if (length > 1) {
                options.length = std::clamp(length, 1.0f, 8192.0f);
                options.direction = std::atan2(p.y, p.x) / radians;
                break;
            }
        }
    }
    auto& bindings = project.clips.at(project.active).springs;
    if (auto it = std::find_if(bindings.begin(), bindings.end(),
                               [&](const auto& b) { return b.bone == name; });
        it != bindings.end()) {
        options = {it->frequency, it->damping, it->maxAngle / radians, it->length,
                   it->direction / radians};
    }
    struct alignas(4) Template {
        DLGTEMPLATE dialog;
        WORD menu = 0, windowClass = 0, title = 0;
    } t{};
    t.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
    t.dialog.cx = 256;
    t.dialog.cy = 200;
    const auto choice = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &t.dialog, mainWindow,
                                                springDialog, reinterpret_cast<LPARAM>(&options));
    if (choice != IDOK && choice != IDNO) {
        return;
    }
    remember();
    clearSmartPreview();
    auto updateBinding = [&](std::vector<mag::SpringBinding>& list) {
        std::erase_if(list, [&](const auto& b) { return b.bone == name; });
        if (choice == IDOK) {
            list.push_back({name, options.frequency, options.damping, options.limit * radians,
                            options.length, options.direction * radians});
        }
    };
    updateBinding(bindings);
    const auto& active = project.clips.at(project.active);
    // The default pose and linked clips of the same skeleton share rig constraints.
    for (auto& clip : project.clips) {
        if (&clip == &active ||
            (!(active.sharedRig && clip.sharedRig) && active.name != mag::defaultPoseName &&
             clip.name != mag::defaultPoseName) ||
            clip.animation.bones.size() != model.bones.size()) {
            continue;
        }
        bool sameRig = true;
        for (std::size_t j = 0; j < model.bones.size(); ++j) {
            sameRig = sameRig && model.bones[j].name == clip.animation.bones[j].name &&
                      model.bones[j].parent == clip.animation.bones[j].parent;
        }
        if (sameRig) {
            updateBinding(clip.springs);
        }
    }
    dirty = true;
    refreshTimeline();
    refreshHistory();
    status(choice == IDOK ? L"Spring constraint saved. Motion updates with animation."
                          : L"Spring constraint removed.");
}
bool autoConnectBones() {
    return IsDlgButtonChecked(mainWindow, BoneAutoConnect) == BST_CHECKED;
}
void addClipGuide() {
    if (boneIndex < 0 || boneIndex >= static_cast<int>(model.bones.size())) {
        throw std::runtime_error("Select the root bone of the artwork to clip.");
    }
    auto name = std::string(mag::clipPrefix) + model.bones[boneIndex].name;
    if (model.bones[boneIndex].name.starts_with(mag::clipPrefix)) {
        throw std::runtime_error("Select the artwork bone, not a clip guide.");
    }
    if (model.bones.size() >= 1024 ||
        std::uint64_t(model.frames.size()) *
                (4 + 24 * (model.bones.size() + 1) + 28 * model.sprites.size()) >
            mag::maxPayload / 2) {
        throw std::runtime_error("Bone limit reached.");
    }
    for (const auto& b : model.bones) {
        if (b.name == name) {
            throw std::runtime_error("Move the existing clip guide or delete it first.");
        }
    }
    const auto position = worldBones(previewFrame(frameIndex)).at(boneIndex);
    mag::Pose pose;
    pose.x = position.x + 40;
    pose.y = position.y;
    remember();
    model.bones.push_back({name, mag::noBone});
    for (auto& f : model.frames) {
        f.bones.push_back(pose);
    }
    boneKeys.push_back({{0, pose}});
    boneKeys.back().curves[0] = {mag::Ease::SmoothBezier};
    boneIndex = static_cast<int>(model.bones.size() - 1);
    spriteIndex = -1;
    renameBone = true;
    dirty = true;
    set(NameField, wide(name));
    refreshLists();
    refreshTimeline();
    InvalidateRect(mainWindow, nullptr, FALSE);
    status(L"Move the guide vertically to set the cutoff. Delete it to remove clipping.");
}

void createBone(POINT point, bool independent) {
    auto r = rigRect();
    if (!contains(r, point)) {
        return;
    }
    if (model.bones.size() >= 1024 ||
        std::uint64_t(model.frames.size()) *
                (4 + 24 * (model.bones.size() + 1) + 28 * model.sprites.size()) >
            mag::maxPayload / 2) {
        throw std::runtime_error("Bone limit reached.");
    }
    const bool chain = autoConnectBones();
    auto parent = mag::noBone;
    if (chain && !independent) {
        for (std::uint32_t i = 0; i < model.bones.size(); ++i) {
            if (model.bones[i].name == placementParent) {
                parent = i;
                break;
            }
        }
    }
    PointF p{(point.x - r.X) * model.width / r.Width, (point.y - r.Y) * model.height / r.Height};
    if (parent != mag::noBone) {
        p = worldBones(previewFrame(frameIndex))[parent].inverse(p.X, p.Y);
    }
    mag::Pose pose;
    pose.x = p.X;
    pose.y = p.Y;
    remember();
    std::string name;
    for (std::size_t n = model.bones.size() + 1;; ++n) {
        name = "bone_" + std::to_string(n);
        if (std::none_of(model.bones.begin(), model.bones.end(),
                         [&](const auto& item) { return item.name == name; })) {
            break;
        }
    }
    model.bones.push_back({name, parent});
    for (auto& frame : model.frames) {
        frame.bones.push_back(pose);
    }
    boneKeys.push_back({{0, pose}});
    boneKeys.back().curves[0] = {mag::Ease::SmoothBezier};
    renameBone = true;
    boneIndex = static_cast<int>(model.bones.size() - 1);
    // Each new joint extends the chain from the previous one. Explicitly
    // choosing an existing joint or None starts a branch or a new root.
    placementParent = chain ? model.bones.back().name : std::string{};
    dirty = true;
    set(NameField, wide(model.bones.back().name));
    refreshLists();
    refreshTimeline();
    if (scenePage != 2) {
        scenePage = 2;
        relayout();
    }
    status(chain ? L"Next bone: " + wide(placementParent) : L"Bone created.");
}

void setFollow(bool clear) {
    if (spriteIndex < 0) {
        throw std::runtime_error("Select the shadow sprite first.");
    }
    const auto id = static_cast<std::uint32_t>(spriteIndex);
    auto name = model.sprites[id].name;
    auto old = std::find_if(follows.begin(), follows.end(),
                            [&](const auto& f) { return f.sprite == name; });
    if (clear && old == follows.end()) {
        return;
    }
    const auto source = SendDlgItemMessageW(mainWindow, FollowSource, CB_GETCURSEL, 0, 0) - 1;
    if (!clear && (source < 0 || source >= static_cast<LRESULT>(model.bones.size()) ||
                   model.sprites[id].bone != mag::noBone)) {
        throw std::runtime_error("Choose a source bone for an unbound shadow sprite.");
    }
    if (!clear && std::any_of(meshes.begin(), meshes.end(),
                              [&](const auto& m) { return m.sprite == name; })) {
        throw std::runtime_error("Clear the shadow mesh before adding a follow constraint.");
    }
    auto f = previewFrame(frameIndex);
    // Only transfer the old follow offset, not other preview effects.
    float dx = 0, dy = 0;
    if (old != follows.end()) {
        const auto joints = worldBones(f);
        for (std::size_t j = 0; j < model.bones.size(); ++j) {
            if (model.bones[j].name == old->bone) {
                dx = joints[j].x - old->referenceX;
                dy = old->horizontalOnly ? 0.0f : joints[j].y - old->referenceY;
                break;
            }
        }
    }
    std::optional<mag::FollowBinding> next;
    if (!clear) {
        next =
            mag::bindFollow(model, f, id, static_cast<std::uint32_t>(source),
                            SendDlgItemMessageW(mainWindow, FollowAxis, CB_GETCURSEL, 0, 0) != 1);
    }
    remember();
    if (old != follows.end()) {
        for (auto& [frame, p] : spriteKeys[id]) {
            if (p) {
                p->x += dx;
                p->y += dy;
            }
        }
        mag::bakeTrack(model, {false, id}, spriteKeys[id]);
    }
    std::erase_if(follows, [&](const auto& f) { return f.sprite == name; });
    if (next) {
        follows.push_back(*next);
    }
    dirty = true;
    renameBone = false;
    boneMode = ikMode = placeMode = false;
    scenePage = 1;
    relayout();
    refreshLists();
    refreshTimeline();
    status(clear ? L"Follow removed." : L"Follow enabled.");
}
void attachSprite() {
    if (spriteIndex < 0) {
        throw std::runtime_error("Select a sprite first.");
    }
    const auto next = boneIndex < 0 ? mag::noBone : static_cast<std::uint32_t>(boneIndex);
    if (model.sprites[spriteIndex].bone == next) {
        return;
    }
    if (std::any_of(follows.begin(), follows.end(),
                    [&](const auto& f) { return f.sprite == model.sprites[spriteIndex].name; })) {
        throw std::runtime_error("Clear translation follow before changing the bone attachment.");
    }
    remember();
    const auto id = static_cast<std::uint32_t>(spriteIndex);
    // Detach from the solved IK pose rather than the unsolved joint.
    if (next == mag::noBone && !ikTracks.empty()) {
        auto evaluated = mag::constrainedFrame(model, frameIndex, ikTracks, {});
        auto baseBones = model.frames[frameIndex].bones;
        model.frames[frameIndex].bones = std::move(evaluated.bones);
        try {
            mag::bindSprite(model, id, next, frameIndex, spriteKeys.at(id));
        } catch (...) {
            model.frames[frameIndex].bones = std::move(baseBones);
            throw;
        }
        model.frames[frameIndex].bones = std::move(baseBones);
    } else {
        mag::bindSprite(model, id, next, frameIndex, spriteKeys.at(id));
    }
    renameBone = false;
    std::erase_if(meshes, [&](const auto& m) { return !mag::validMesh(model, m); });
    dirty = true;
    refreshLists();
    refreshTimeline();
    status(next == mag::noBone ? L"Sprite unbound." : L"Sprite bound.");
}

void syncRig() {
    remember();
    auto next = savedProject();
    next.clips[next.active].sharedRig = true;
    mag::syncSharedRig(next, next.active);
    project = std::move(next);
    dirty = true;
    refreshClips();
    refreshHistory();
    status(L"Rig synchronized to all linked clips.");
}
void toggleLink() {
    remember();
    project.clips[project.active].sharedRig =
        IsDlgButtonChecked(mainWindow, LinkRig) == BST_CHECKED;
    dirty = true;
    refreshHistory();
    status(L"Clips linked.");
}
void placeSprite(POINT point) {
    const auto target = selectedTarget();
    if (!target) {
        throw std::runtime_error("Select a sprite or bone to move.");
    }
    const auto r = rigRect();
    if (!contains(r, point)) {
        return;
    }
    const auto parent =
        target->bone ? model.bones[target->index].parent : model.sprites[target->index].bone;
    PointF p{(point.x - r.X) * model.width / r.Width, (point.y - r.Y) * model.height / r.Height};
    if (parent != mag::noBone) {
        p = worldBones(model.frames[frameIndex])[parent].inverse(p.X, p.Y);
    }
    auto pose = mag::poseAt(model, *target, frameIndex).value_or(mag::Pose{});
    if (!target->bone && parent == mag::noBone) {
        auto preview = previewFrame(frameIndex);
        for (const auto& entry : preview.sprites) {
            if (entry.sprite == target->index) {
                p.X -= entry.pose.x - pose.x;
                p.Y -= entry.pose.y - pose.y;
                break;
            }
        }
    }
    pose.x = p.X;
    pose.y = p.Y;
    writeKey(*target, pose);
    status(L"Position key created on the current frame.");
}

void mirrorCurrent() {
    if (project.clips.size() >= 128) {
        throw std::runtime_error("Clip limit reached.");
    }
    auto next = savedProject();
    auto c = next.clips[next.active];
    c.name = mag::uniqueClipName(next, c.name + "_mirror");
    mag::mirrorClip(c);
    next.clips.push_back(std::move(c));
    remember();
    project = std::move(next);
    activateClip(static_cast<std::uint32_t>(project.clips.size() - 1));
    dirty = true;
    status(L"Mirrored clip created.");
}
void retargetCurrent() {
    wchar_t path[32768]{};
    if (!pick(path, L"MonsterAnimatorG (*.bin)\0*.bin\0\0", L"bin", false)) {
        return;
    }
    auto source = mag::importProject(path);
    auto next = savedProject();
    if (next.clips.size() >= 128) {
        throw std::runtime_error("Clip limit reached.");
    }
    auto c = mag::retargetClip(source.clips[source.active], next.clips[next.active]);
    c.name = mag::uniqueClipName(next, source.clips[source.active].name + "_retarget");
    next.clips.push_back(std::move(c));
    remember();
    project = std::move(next);
    activateClip(static_cast<std::uint32_t>(project.clips.size() - 1));
    dirty = true;
    status(L"Clip retargeted.");
}
void connectSelectedRoots() {
    auto target = selectedTarget();
    if (!target || !target->bone || model.bones[target->index].parent != mag::noBone) {
        throw std::runtime_error("Select the main body root bone first.");
    }
    auto next = savedProject();
    // New joints may still exist only in the active model until the first clip switch.
    mag::syncSharedRig(next, next.active);
    auto& active = next.clips[next.active];
    auto name = active.animation.bones[target->index].name;
    std::size_t cleaned = 0;
    // Linked clips must keep an identical topology; only clean standalone rigs.
    if (!active.sharedRig) {
        cleaned = mag::cleanRootConnectors(active, target->index, frameIndex);
    }
    for (std::size_t i = 0; i < next.clips.size(); ++i) {
        auto& c = next.clips[i];
        if (i != next.active && !(active.sharedRig && c.sharedRig)) {
            continue;
        }
        auto it =
            std::find_if(c.animation.bones.begin(), c.animation.bones.end(),
                         [&](const auto& b) { return b.name == name && b.parent == mag::noBone; });
        if (it == c.animation.bones.end()) {
            throw std::runtime_error("Linked clip has a different root hierarchy.");
        }
        mag::connectRoots(c, static_cast<std::uint32_t>(it - c.animation.bones.begin()),
                          std::min<std::size_t>(frameIndex, c.animation.frames.size() - 1));
    }
    remember();
    project = std::move(next);
    activateClip(project.active, true);
    enterPoseMode();
    SendDlgItemMessageW(mainWindow, GizmoMode, CB_SETCURSEL, 0, 0);
    refreshTimeline();
    dirty = true;
    status(L"Connected to " + wide(name) + L"; removed " + std::to_wstring(cleaned) +
           L" connectors.");
}
void applyStructure(bool reparent) {
    auto target = selectedTarget();
    if (!target) {
        return;
    }
    if (reparent && !target->bone) {
        throw std::runtime_error("Select a bone to reparent.");
    }
    if (!reparent && target->bone &&
        MessageBoxW(
            mainWindow,
            L"Delete this bone and its descendants? Bound sprites will be kept and detached.",
            L"Delete rig object", MB_YESNO | MB_ICONWARNING) != IDYES) {
        return;
    }
    auto next = savedProject();
    auto& clip = next.clips[next.active];
    if (reparent) {
        BOOL valid = FALSE;
        auto number = GetDlgItemInt(mainWindow, ParentField, &valid, FALSE);
        if (!valid || number > model.bones.size()) {
            throw std::runtime_error("Enter parent bone index (0 for root, 1-based otherwise).");
        }
        mag::reparentBone(clip, target->index, number == 0 ? mag::noBone : number - 1);
    } else if (target->bone) {
        // Detach in each linked clip using its own animation.
        mag::syncSharedRig(next, next.active);
        for (std::size_t i = 0; i < next.clips.size(); ++i) {
            if (i == next.active || (clip.sharedRig && next.clips[i].sharedRig)) {
                mag::deleteBoneSubtree(next.clips[i], target->index);
            }
        }
    } else {
        mag::deleteSprite(clip, target->index);
    }
    mag::syncSharedRig(next, next.active);
    auto oldFrame = frameIndex;
    remember();
    project = std::move(next);
    activateClip(project.active);
    if (!reparent) {
        frameIndex = oldFrame;
        // Leave selection empty after deletion so holding Delete cannot erase neighbors.
        refreshTimeline();
    }
    dirty = true;
    status(reparent ? L"Bone reparented." : L"Rig object deleted.");
}
void renameSelected() {
    const auto value = utf8(textOf(NameField));
    if (value.empty() || value.size() > 1024) {
        throw std::runtime_error("Enter a non-empty name (up to 1024 bytes).");
    }
    remember();
    if (renameBone && boneIndex >= 0) {
        for (std::size_t i = 0; i < model.bones.size(); ++i) {
            if (i != static_cast<std::size_t>(boneIndex) && model.bones[i].name == value) {
                throw std::runtime_error("Bone names must be unique.");
            }
        }
        auto old = model.bones[boneIndex].name;
        for (auto& control : smartControls()) {
            if (control.driverBone == old) {
                control.driverBone = value;
            }
            for (auto& effect : control.effects) {
                if (effect.bone && effect.target == old) {
                    effect.target = value;
                }
            }
        }
        if (placementParent == old) {
            placementParent = value;
        }
        for (auto& f : follows) {
            if (f.bone == old) {
                f.bone = value;
            }
        }
        for (auto& m : meshes) {
            if (m.firstBone == old) {
                m.firstBone = value;
            }
            if (m.secondBone == old) {
                m.secondBone = value;
            }
            if (m.parent == old) {
                m.parent = value;
            }
        }
        for (auto& spring : project.clips.at(project.active).springs) {
            if (spring.bone == old) {
                spring.bone = value;
            }
        }
        for (auto& b : model.bones) {
            if (b.name == std::string(mag::clipPrefix) + old) {
                b.name = std::string(mag::clipPrefix) + value;
            }
        }
        mag::renameFX(model, true, old, value);
        model.bones[boneIndex].name = value;
    } else if (spriteIndex >= 0) {
        for (std::size_t i = 0; i < model.sprites.size(); ++i) {
            if (i != static_cast<std::size_t>(spriteIndex) && model.sprites[i].name == value) {
                throw std::runtime_error("Sprite names must be unique.");
            }
        }
        auto old = model.sprites[spriteIndex].name;
        if (old != value) {
            if (auto it = project.spriteBounds.find(old); it != project.spriteBounds.end()) {
                auto bounds = it->second;
                project.spriteBounds.erase(it);
                project.spriteBounds[value] = bounds;
            }
        }
        for (auto& control : smartControls()) {
            for (auto& effect : control.effects) {
                if (!effect.bone && effect.target == old) {
                    effect.target = value;
                }
            }
        }
        for (auto& f : follows) {
            if (f.sprite == old) {
                f.sprite = value;
            }
        }
        for (auto& m : meshes) {
            if (m.sprite == old) {
                m.sprite = value;
            }
        }
        mag::renameFX(model, false, old, value);
        model.sprites[spriteIndex].name = value;
    } else {
        throw std::runtime_error("Select a sprite or bone.");
    }
    dirty = true;
    refreshLists();
    refreshTimeline();
}

} // namespace magwin
