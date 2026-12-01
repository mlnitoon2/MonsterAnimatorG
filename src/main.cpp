#include <windows.h>
#include <commdlg.h>
#include <commctrl.h>
#include <shlobj.h>
#include <algorithm>
#include <limits>
#include <array>
using std::max;
using std::min;
#include <gdiplus.h>
#include <windowsx.h>
#include <uxtheme.h>
#include <dwmapi.h>

#include "mag/animation.hpp"
#include "mag/editor.hpp"
#include "mag/project.hpp"
#include "mag/gif.hpp"
#include <shellapi.h>
#include <fstream>
#include <iomanip>
#include <mmsystem.h>
#include <chrono>
#include <iterator>
#include <initializer_list>
#include <cmath>
#include <utility>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace Gdiplus;
enum Id {
    NewFile = 100,
    ImportBin,
    ExportBin,
    ImportSheet,
    ReservedBrowseRoot,
    ReservedRootPath,
    AtlasList,
    SpriteList,
    BoneList,
    CropTool,
    BoneTool,
    NameField,
    Rename,
    Attach,
    Timeline,
    FrameCount,
    FPS,
    Loop,
    Apply,
    Status,
    FrameLabel,
    CanvasW,
    CanvasH,
    PlaceTool,
    AtlasTitle,
    RigTitle,
    RootLabel,
    AtlasLabel,
    SpriteLabel,
    BoneLabel,
    NameLabel,
    TimelineLabel,
    FramesLabel,
    FPSLabel,
    CanvasLabel,
    Play,
    Stop,
    PrevKey,
    NextKey,
    SetKey,
    DeleteKey,
    HideKey,
    PosX,
    PosY,
    Angle,
    ScaleX,
    ScaleY,
    Opacity,
    InspectorLabel,
    PosXLabel,
    PosYLabel,
    AngleLabel,
    ScaleXLabel,
    ScaleYLabel,
    OpacityLabel,
    BindingLabel,
    Undo,
    Redo,
    CurveType,
    CurveDir,
    CurveLabel,
    DirectionLabel,
    BezierX1,
    BezierY1,
    BezierX2,
    BezierY2,
    BezierLabel,
    ApplyCurve,
    PivotX,
    PivotY,
    PivotLabel,
    ApplyPivot,
    ResetZoom,
    CopyKey,
    CopyTrack,
    PasteKeys,
    DuplicateSprite,
    LayerBack,
    LayerForward,
    OnionPrev,
    OnionNext,
    OnionStep,
    OnionLabel,
    ClipSelect,
    ClipName,
    NewClip,
    DuplicateClip,
    RenameClip,
    RemoveClip,
    ImportClips,
    ClipLabel,
    AudioImport,
    AudioClear,
    AudioLabel,
    Tempo,
    TempoLabel,
    ApplyTempo,
    BeatSnap,
    IKTool,
    IKFlip,
    RangeFirst,
    RangeLast,
    CopyRange,
    SwapSprite,
    LinkRig,
    SyncRig,
    IKRelease,
    DopeToggle,
    GroupSelect,
    GroupApply,
    GizmoMode,
    DopeCopy,
    DopePaste,
    DeleteObjectTool,
    ReparentTool,
    ParentField,
    PreviewMode,
    TimelineFit,
    Recover,
    Recrop,
    TrimExisting,
    RotationMin,
    RotationMax,
    LimitLabel,
    LimitApply,
    SpeedSelect,
    SpeedLabel,
    DockSelect,
    DarkTheme,
    MeshBind,
    MeshClear,
    MeshFirst,
    MeshSecond,
    MeshAxis,
    MirrorClip,
    Retarget,
    RecentSelect,
    OpenRecent,
    ExportPNG,
    ExportGIF,
    MeshEdit,
    MeshWeight,
    MeshWeightLabel,
    MeshReset,
    SelectionFilter,
    RelinkAtlas,
    RefreshAssets,
    ShortcutSettings,
    HelpUsage,
    AboutApp,
    PrevFrame,
    NextFrame,
    SceneTextures,
    SceneSprites,
    SceneBones,
    PanelPose,
    PanelCurve,
    PanelRig,
    PanelMesh,
    PanelClip,
    PanelSetup,
    PanelTitle,
    SceneTitle,
    MeshBonesLabel,
    RangeLabel,
    ParentLabel,
    ClipSettingsTitle,
    AudioSection,
    AssetSection,
    ViewSection,
    ExpressionSection,
    ToolLabel,
    ShowSheet,
    InspectorScroll,
    ApplyStage,
    SceneDuplicate,
    FlipHorizontal,
    FlipVertical,
    LayerFront,
    LayerBottom,
    BoneParentSelect,
    FollowBind,
    FollowClear,
    FollowAxis,
    FollowLabel,
    ExtendTimeline,
    QuickBind,
    QuickBindLabel,
    ConnectRoots,
    UnbindSprite,
    SmoothTrack,
    SmoothClip,
    SmoothChannel,
    RigidSplit,
    RigidSplitLabel,
    PinFoot,
    FootHint,
    TimelineScroll,
    SquashLabel,
    SquashSlider,
    CheckUpdates,
    CleanBakedKeys
};
struct Sheet {
    std::unique_ptr<Bitmap> bitmap;
    std::vector<std::uint8_t> pixels;
};
struct Affine {
    float a = 1, b = 0, c = 0, d = 1, x = 0, y = 0;
    PointF apply(float px, float py) const {
        return {a * px + c * py + x, b * px + d * py + y};
    }
    PointF inverse(float px, float py) const {
        const float det = a * d - b * c;
        if (std::abs(det) < 0.000001f) {
            throw std::runtime_error("Parent bone transform is singular.");
        }
        px -= x;
        py -= y;
        return {(d * px - c * py) / det, (-b * px + a * py) / det};
    }
};
Affine compose(const Affine& p, const Affine& q) {
    const auto o = p.apply(q.x, q.y);
    return {p.a * q.a + p.c * q.b,
            p.b * q.a + p.d * q.b,
            p.a * q.c + p.c * q.d,
            p.b * q.c + p.d * q.d,
            o.X,
            o.Y};
}
Affine transform(const mag::Pose& p) {
    const auto co = std::cos(p.rotation), si = std::sin(p.rotation);
    return {co * p.scaleX, si * p.scaleX, -si * p.scaleY, co * p.scaleY, p.x, p.y};
}

mag::Animation model;
mag::Project project;
mag::Waveform wave;
bool ikMode = false, audioOpen = false;
int dragTransform = 0;
RECT waveView{};
float bpm = 120;
std::string audioPath; // Session-only absolute WAV path.
std::map<std::uint32_t, mag::KeyTrack> ikTracks;
int footDrag = -1;
mag::KeyTrack footBefore;
mag::Pose footStart, footPreview;
PointF footMouse{};
std::vector<mag::MeshBinding> meshes;
std::vector<mag::FollowBinding> follows;
std::string placementParent;
bool scrubbingTimeline = false;
void enterPoseMode();
mag::Frame previewFrame(std::size_t frame);
int meshDrag = -1, meshVertex = -1;
float meshBrush = 0.5f;
bool meshChanged = false;
mag::MeshBinding meshOriginal;
HWND tooltipWindow = nullptr;
struct Shortcut {
    int command;
    const wchar_t* name;
    WORD initial, key;
};
constexpr WORD hot(unsigned key, unsigned mods = 0) {
    return MAKEWORD(key, mods);
}
Shortcut shortcuts[] = {
    {NewFile, L"New project", hot('N', HOTKEYF_CONTROL), hot('N', HOTKEYF_CONTROL)},
    {ImportBin, L"Open BIN", hot('O', HOTKEYF_CONTROL), hot('O', HOTKEYF_CONTROL)},
    {ExportBin, L"Export BIN", hot('S', HOTKEYF_CONTROL), hot('S', HOTKEYF_CONTROL)},
    {Undo, L"Undo", hot('Z', HOTKEYF_CONTROL), hot('Z', HOTKEYF_CONTROL)},
    {Redo, L"Redo", hot('Y', HOTKEYF_CONTROL), hot('Y', HOTKEYF_CONTROL)},
    {CopyKey, L"Copy key", hot('C', HOTKEYF_CONTROL), hot('C', HOTKEYF_CONTROL)},
    {CopyTrack, L"Copy track", hot('C', HOTKEYF_CONTROL | HOTKEYF_SHIFT),
     hot('C', HOTKEYF_CONTROL | HOTKEYF_SHIFT)},
    {PasteKeys, L"Paste keys", hot('V', HOTKEYF_CONTROL), hot('V', HOTKEYF_CONTROL)},
    {DuplicateSprite, L"Duplicate sprite", hot('D', HOTKEYF_CONTROL), hot('D', HOTKEYF_CONTROL)},
    {LayerForward, L"Bring forward", hot(VK_UP, HOTKEYF_CONTROL), hot(VK_UP, HOTKEYF_CONTROL)},
    {LayerBack, L"Send backward", hot(VK_DOWN, HOTKEYF_CONTROL), hot(VK_DOWN, HOTKEYF_CONTROL)},
    {Play, L"Play / pause", hot('K'), hot('K')},
    {PlaceTool, L"Pose tool", hot('V'), hot('V')},
    {ExtendTimeline, L"Extend timeline one second", hot('T', HOTKEYF_CONTROL),
     hot('T', HOTKEYF_CONTROL)},
    {SetKey, L"Set key", hot('K', HOTKEYF_SHIFT), hot('K', HOTKEYF_SHIFT)},
    {DeleteObjectTool, L"Delete (timeline keys / selected object)", hot(VK_DELETE), hot(VK_DELETE)},
    {DeleteKey, L"Delete key", hot(VK_DELETE, HOTKEYF_SHIFT), hot(VK_DELETE, HOTKEYF_SHIFT)},
    {LayerFront, L"Bring to front", hot(VK_UP, HOTKEYF_CONTROL | HOTKEYF_SHIFT),
     hot(VK_UP, HOTKEYF_CONTROL | HOTKEYF_SHIFT)},
    {LayerBottom, L"Send to back", hot(VK_DOWN, HOTKEYF_CONTROL | HOTKEYF_SHIFT),
     hot(VK_DOWN, HOTKEYF_CONTROL | HOTKEYF_SHIFT)},
    {ResetZoom, L"Fit views", hot('F'), hot('F')},
    {PrevFrame, L"Previous frame", hot(VK_LEFT), hot(VK_LEFT)},
    {NextFrame, L"Next frame", hot(VK_RIGHT), hot(VK_RIGHT)}};
fs::path preferencesPath;
std::vector<std::wstring> recentProjects;
bool dopeMode = true, dopeDrag = false;
bool timelineContext = false, dopeAllDrag = false;
int dopeScroll = 0, dopeFirstRow = -1, dopeLastRow = -1, dopeFirstFrame = 0, dopeLastFrame = 0;
int dopeStart = 0, dopeSpan = 0, dopeDelta = 0;
bool dopeMoving = false;
constexpr UINT_PTR autosaveTimer = 2;
std::vector<std::uint8_t> lastRecovery;
fs::path recoveryPath;
struct DopeEntry {
    mag::Target target;
    mag::KeyTrack keys;
    std::string name;
    mag::KeyTrack ik;
};
std::vector<DopeEntry> dopeClipboard;
bool clipboardSingleRow = false;
std::vector<std::uint32_t> groupVariants;
std::vector<Sheet> sheets;
fs::path projectDirectory;
std::map<std::string, fs::path> localTextures, knownTextures;
int atlasIndex = -1, spriteIndex = -1, boneIndex = -1, frameIndex = 0;
bool boneMode = false, placeMode = false, dragging = false, dirty = false;
POINT dragStart{}, dragEnd{};
RECT atlasView{}, rigView{}, graphView{}, dopeView{}, splitter{};
float splitRatio = 0.27f, previewSpeed = 1;
int inspectorPage = 0, scenePage = 1, timelineHeight = 232, splitKind = 0;
int inspectorOffset = 0, inspectorMax = 0;
bool layoutBusy = false, poseLayoutBone = false;
RECT timelineDivider{}, scenePane{}, inspectorPane{}, timelinePane{};
bool showSheet = true;
HFONT uiFont = nullptr, headingFont = nullptr;
void layout(int w, int h);
void syncTimelineScroll(bool follow = false);
int visibleSpan();
void copyDope();
void pasteDope();
void relayout();
int dockMode = 0;
bool splitting = false, recropMode = false, darkTheme = true;
HBRUSH darkBackground = nullptr, darkInput = nullptr;
HWND mainWindow = nullptr;
bool rigOffsets() {
    return SendDlgItemMessageW(mainWindow, GizmoMode, CB_GETCURSEL, 0, 0) == 3;
}
void relayout() {
    if (mainWindow) {
        RECT r{};
        GetClientRect(mainWindow, &r);
        layout(r.right, r.bottom);
    }
}
bool renameBone = false, playing = false;
std::vector<mag::KeyTrack> boneKeys, spriteKeys;
std::chrono::steady_clock::time_point playbackStart;
int playbackFrame = 0;
constexpr UINT_PTR playbackTimer = 1;
constexpr float pi = 3.14159265358979323846f;
struct ViewZoom {
    float zoom = 1, x = 0, y = 0;
};
ViewZoom atlasZoom, rigZoom;
std::vector<std::vector<std::uint8_t>> undoStack, redoStack;
std::optional<mag::Target> dragTarget;
mag::Pose dragOriginal, dragPreview;
PointF dragLocal;
Affine dragParent;
PointF dragHandleLocal{}, dragAnchorLocal{};
int dragAxisX = 0, dragAxisY = 0;
float dragLastAngle = 0, dragAngleSum = 0;
bool panning = false, panAtlas = false;
POINT panLast{};
mag::KeyTrack keyClipboard;
bool clipboardBone = false;
int graphHandle = 0;
struct GraphMap {
    RectF area;
    float low = -0.15f, high = 1.15f;
    PointF point(float x, float y) const {
        return {area.X + x * area.Width, area.Y + (high - y) * area.Height / (high - low)};
    }
    PointF value(POINT p) const {
        return {std::clamp((p.x - area.X) / area.Width, 0.0f, 1.0f),
                std::clamp(high - (p.y - area.Y) * (high - low) / area.Height, -10.0f, 10.0f)};
    }
};
GraphMap dragGraph;
mag::Curve graphOriginal;
bool graphChanged = false;

std::wstring wide(const std::string& str) {
    if (str.empty()) {
        return {};
    }
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, str.data(),
                                      static_cast<int>(str.size()), nullptr, 0);
    if (!n) {
        throw std::runtime_error("Invalid UTF-8 name.");
    }
    std::wstring out(n, L' ');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, str.data(), static_cast<int>(str.size()),
                        out.data(), n);
    return out;
}
std::string utf8(const std::wstring& str) {
    if (str.empty()) {
        return {};
    }
    const int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, str.data(),
                                      static_cast<int>(str.size()), nullptr, 0, nullptr, nullptr);
    if (!n) {
        throw std::runtime_error("Invalid Unicode name.");
    }
    std::string out(n, ' ');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, str.data(), static_cast<int>(str.size()),
                        out.data(), n, nullptr, nullptr);
    return out;
}
std::wstring textOf(int id) {
    HWND c = GetDlgItem(mainWindow, id);
    std::wstring out(GetWindowTextLengthW(c) + 1, L'\0');
    int n = GetWindowTextW(c, out.data(), static_cast<int>(out.size()));
    out.resize(n);
    return out;
}
void set(int id, const std::wstring& text) {
    if (textOf(id) != text) {
        SetDlgItemTextW(mainWindow, id, text.c_str());
    }
}
void status(const std::wstring& text) {
    set(Status, text);
}
COLORREF uiBackground() {
    return darkTheme ? RGB(29, 32, 39) : GetSysColor(COLOR_BTNFACE);
}
COLORREF uiText(bool enabled = true) {
    return darkTheme ? (enabled ? RGB(226, 232, 240) : RGB(110, 120, 134))
                     : GetSysColor(enabled ? COLOR_BTNTEXT : COLOR_GRAYTEXT);
}
constexpr UINT controlActive = 0x10000, controlPrimary = 0x20000, controlTab = 0x40000;
void paintControl(HDC dc, RECT r, const std::wstring& text, UINT state, bool checkbox = false,
                  bool checked = false) {
    bool disabled = state & ODS_DISABLED, selected = state & ODS_SELECTED,
         active = state & controlActive, primary = state & controlPrimary, tab = state & controlTab,
         hover = state & ODS_HOTLIGHT;
    COLORREF bg = uiBackground(), fg = uiText(!disabled);
    if (darkTheme) {
        if (!checkbox) {
            bg = disabled            ? RGB(36, 40, 48)
                 : active || primary ? RGB(33, 111, 125)
                 : selected          ? RGB(47, 78, 90)
                 : hover             ? RGB(58, 65, 77)
                 : tab               ? RGB(36, 40, 48)
                                     : RGB(43, 48, 58);
            if ((active || primary) && !disabled) {
                fg = RGB(235, 250, 252);
            }
        }
    } else if (!checkbox) {
        bg = active || primary   ? RGB(207, 234, 239)
             : selected || hover ? RGB(225, 231, 239)
                                 : RGB(241, 244, 248);
        fg = uiText(!disabled);
    }
    HBRUSH brush = CreateSolidBrush(bg);
    FillRect(dc, &r, brush);
    DeleteObject(brush);
    if (!checkbox && !tab && !disabled) {
        brush = CreateSolidBrush(darkTheme ? RGB(61, 68, 81) : RGB(206, 213, 222));
        FrameRect(dc, &r, brush);
        DeleteObject(brush);
    }
    if (tab && active) {
        RECT line{r.left, r.bottom - 2, r.right, r.bottom};
        brush = CreateSolidBrush(RGB(91, 211, 219));
        FillRect(dc, &line, brush);
        DeleteObject(brush);
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, fg);
    if (checkbox) {
        RECT box{r.left + 3, r.top + (r.bottom - r.top - 14) / 2, r.left + 17,
                 r.top + (r.bottom - r.top - 14) / 2 + 14};
        brush = CreateSolidBrush(checked ? RGB(56, 160, 177) : RGB(69, 78, 91));
        FillRect(dc, &box, brush);
        DeleteObject(brush);
        if (checked) {
            SetTextColor(dc, RGB(245, 252, 255));
            DrawTextW(dc, L"\u2713", 1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        r.left += 22;
        SetTextColor(dc, fg);
    } else {
        InflateRect(&r, -4, 0);
    }
    DrawTextW(dc, text.c_str(), -1, &r,
              (checkbox ? DT_LEFT : DT_CENTER) | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
                  DT_NOPREFIX);
    if ((state & ODS_FOCUS) && !tab) {
        InflateRect(&r, -2, -3);
        DrawFocusRect(dc, &r);
    }
}
LRESULT CALLBACK hoverProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_MOUSEMOVE) {
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, w, 0};
        if (TrackMouseEvent(&t)) {
            InvalidateRect(w, nullptr, FALSE);
        }
    }
    if (msg == WM_MOUSELEAVE || msg == WM_ENABLE) {
        InvalidateRect(w, nullptr, FALSE);
    }
    return DefSubclassProc(w, msg, wp, lp);
}
LRESULT CALLBACK checkProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_PAINT && darkTheme) {
        PAINTSTRUCT ps{};
        auto dc = BeginPaint(w, &ps);
        RECT r{};
        GetClientRect(w, &r);
        wchar_t title[256]{};
        GetWindowTextW(w, title, 256);
        SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(w, WM_GETFONT, 0, 0)));
        paintControl(dc, r, title,
                     (IsWindowEnabled(w) ? 0 : ODS_DISABLED) | (GetFocus() == w ? ODS_FOCUS : 0),
                     true, SendMessageW(w, BM_GETCHECK, 0, 0) == BST_CHECKED);
        EndPaint(w, &ps);
        return 0;
    }
    auto result = DefSubclassProc(w, msg, wp, lp);
    if (msg == BM_SETCHECK || msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_LBUTTONUP ||
        msg == WM_KEYUP || msg == WM_ENABLE) {
        InvalidateRect(w, nullptr, TRUE);
    }
    return result;
}
LRESULT CALLBACK darkSliderProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR kind) {
    if (darkTheme && msg == WM_ERASEBKGND) {
        return 1;
    }
    if (darkTheme && msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(w, &ps);
        RECT r{};
        GetClientRect(w, &r);
        auto fill = [&](RECT rect, COLORREF color) {
            auto b = CreateSolidBrush(color);
            FillRect(dc, &rect, b);
            DeleteObject(b);
        };
        fill(r, RGB(29, 32, 39));
        if (kind == 0) {
            RECT channel{}, thumb{};
            SendMessageW(w, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&channel));
            SendMessageW(w, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
            LONG y = (r.top + r.bottom) / 2;
            fill({channel.left, y - 2, channel.right, y + 2}, RGB(53, 61, 74));
            fill({channel.left, y - 2, (thumb.left + thumb.right) / 2, y + 2}, RGB(49, 117, 132));
            InflateRect(&thumb, -2, -2);
            fill(thumb, IsWindowEnabled(w) ? RGB(100, 163, 174) : RGB(62, 70, 80));
        } else {
            bool vertical = kind == 2;
            SCROLLINFO si{sizeof(si), SIF_ALL};
            GetScrollInfo(w, SB_CTL, &si);
            int length = vertical ? r.bottom : r.right;
            int cross = vertical ? r.right : r.bottom;
            int arrow = std::min(cross, length / 2);
            int trackLength = std::max(0, length - 2 * arrow);
            int total = std::max(1, si.nMax - si.nMin + 1);
            int thumbLength =
                std::min(trackLength, std::max(12, int(double(trackLength) * si.nPage / total)));
            int maxPos = std::max(1, total - int(si.nPage));
            int pos = arrow + int(double(trackLength - thumbLength) * (si.nPos - si.nMin) / maxPos);
            auto segment = [&](int a, int b, COLORREF color) {
                fill(vertical ? RECT{2, a, cross - 2, b} : RECT{a, 2, b, cross - 2}, color);
            };
            segment(0, arrow, RGB(42, 48, 58));
            segment(length - arrow, length, RGB(42, 48, 58));
            segment(arrow, length - arrow, RGB(33, 38, 47));
            segment(pos, pos + thumbLength, RGB(74, 86, 102));
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(165, 179, 193));
            RECT a = vertical ? RECT{0, 0, cross, arrow} : RECT{0, 0, arrow, cross};
            RECT b = vertical ? RECT{0, length - arrow, cross, length}
                              : RECT{length - arrow, 0, length, cross};
            DrawTextW(dc, vertical ? L"\u25B4" : L"\u25C2", 1, &a,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            DrawTextW(dc, vertical ? L"\u25BE" : L"\u25B8", 1, &b,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        EndPaint(w, &ps);
        return 0;
    }
    auto result = DefSubclassProc(w, msg, wp, lp);
    if (darkTheme && (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_MOUSEMOVE ||
                      msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_ENABLE || msg == WM_SIZE ||
                      msg == SBM_SETSCROLLINFO || msg == SBM_SETPOS || msg == TBM_SETPOS ||
                      msg == TBM_SETRANGE || msg == TBM_SETRANGEMIN || msg == TBM_SETRANGEMAX)) {
        InvalidateRect(w, nullptr, FALSE);
    }
    return result;
}
void applyTheme() {
    BOOL dark = darkTheme ? TRUE : FALSE;
    DwmSetWindowAttribute(mainWindow, 20, &dark, sizeof(dark));
    for (int id = NewFile; id <= SquashSlider; ++id) {
        auto c = GetDlgItem(mainWindow, id);
        if (c) {
            SetWindowTheme(c, darkTheme ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        }
    }
    RedrawWindow(mainWindow, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}
bool isWorkspaceTab(int id) {
    return id >= SceneTextures && id <= PanelSetup;
}
bool isActiveTab(int id) {
    if (id >= SceneTextures && id <= SceneBones) {
        return id == SceneTextures + scenePage;
    }
    if (id >= PanelPose && id <= PanelSetup) {
        return id == PanelPose + inspectorPage;
    }
    return false;
}
void refreshTabPaint() {
    for (int id = SceneTextures; id <= PanelSetup; ++id) {
        auto c = GetDlgItem(mainWindow, id);
        if (c) {
            RedrawWindow(c, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        }
    }
}
void repaint() {
    set(RigTitle, boneMode       ? L"CANVAS / Add joints; click joint to choose parent"
                  : ikMode       ? L"CANVAS / Place IK target"
                  : rigOffsets() ? L"RIG OFFSETS / Adjust joints and artwork"
                                 : L"POSE / Drag limb to rotate; root to move");
    if (playing || dragTarget || scrubbingTimeline || meshDrag >= 0 || footDrag >= 0) {
        InvalidateRect(mainWindow, &rigView, FALSE);
        InvalidateRect(mainWindow, &dopeView, FALSE);
        if (waveView.bottom > waveView.top) {
            InvalidateRect(mainWindow, &waveView, FALSE);
        }
        return;
    }
    InvalidateRect(mainWindow, nullptr, FALSE);
    for (int id : {BoneTool, IKTool, PlaceTool}) {
        auto c = GetDlgItem(mainWindow, id);
        if (c) {
            InvalidateRect(c, nullptr, FALSE);
        }
    }
}
HWND add(int id, const wchar_t* cls, const wchar_t* title, DWORD style = 0, DWORD ex = 0) {
    if (lstrcmpiW(cls, L"COMBOBOX") == 0) {
        style |= CBS_OWNERDRAWFIXED | CBS_HASSTRINGS;
    }
    HWND c = CreateWindowExW(ex, cls, title, WS_CHILD | WS_VISIBLE | style, 0, 0, 1, 1, mainWindow,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                             GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT,
                 reinterpret_cast<WPARAM>(uiFont ? uiFont : GetStockObject(DEFAULT_GUI_FONT)),
                 TRUE);
    if (lstrcmpiW(cls, L"BUTTON") == 0 && (style & BS_TYPEMASK) == BS_OWNERDRAW) {
        SetWindowSubclass(c, hoverProc, 2, 0);
    }
    SetWindowTheme(c, darkTheme ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    if (lstrcmpiW(cls, L"BUTTON") == 0 && (style & BS_TYPEMASK) == BS_AUTOCHECKBOX) {
        SetWindowSubclass(c, checkProc, 1, 0);
    }
    if (lstrcmpiW(cls, L"COMBOBOX") == 0) {
        SendMessageW(c, CB_SETITEMHEIGHT, 0, 25);
        SendMessageW(c, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), 22);
    }
    if (lstrcmpiW(cls, L"LISTBOX") == 0) {
        SendMessageW(c, LB_SETITEMHEIGHT, 0, 25);
    }
    if (lstrcmpiW(cls, TRACKBAR_CLASSW) == 0) {
        SetWindowSubclass(c, darkSliderProc, 3, 0);
    } else if (lstrcmpiW(cls, L"SCROLLBAR") == 0) {
        SetWindowSubclass(c, darkSliderProc, 3, (style & SBS_VERT) ? 2 : 1);
    }
    return c;
}
void move(int id, int x, int y, int w, int h) {
    MoveWindow(GetDlgItem(mainWindow, id), x, y, std::max(1, w), std::max(1, h), TRUE);
}
void label(int id, const wchar_t* text) {
    add(id, L"STATIC", text);
}
void button(int id, const wchar_t* text) {
    add(id, L"BUTTON", text, WS_TABSTOP | BS_OWNERDRAW);
}
void edit(int id, const wchar_t* text, bool numeric = false) {
    add(id, L"EDIT", text, WS_TABSTOP | ES_AUTOHSCROLL | (numeric ? ES_NUMBER : 0), 0);
    SendDlgItemMessageW(mainWindow, id, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                        MAKELPARAM(7, 7));
}
void list(int id) {
    add(id, L"LISTBOX", L"",
        WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED |
            LBS_HASSTRINGS,
        0);
}
void listAdd(int id, const std::wstring& s) {
    SendDlgItemMessageW(mainWindow, id, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
}
int selection(int id) {
    return static_cast<int>(SendDlgItemMessageW(mainWindow, id, LB_GETCURSEL, 0, 0));
}
void updateList(int id, const std::vector<std::wstring>& entries, int selected,
                bool combo = false) {
    auto control = GetDlgItem(mainWindow, id);
    if (!control) {
        return;
    }
    const UINT count = combo ? CB_GETCOUNT : LB_GETCOUNT,
               length = combo ? CB_GETLBTEXTLEN : LB_GETTEXTLEN,
               text = combo ? CB_GETLBTEXT : LB_GETTEXT,
               reset = combo ? CB_RESETCONTENT : LB_RESETCONTENT,
               add = combo ? CB_ADDSTRING : LB_ADDSTRING,
               select = combo ? CB_SETCURSEL : LB_SETCURSEL;
    bool same = SendMessageW(control, count, 0, 0) == static_cast<LRESULT>(entries.size());
    for (std::size_t i = 0; same && i < entries.size(); ++i) {
        auto n = SendMessageW(control, length, i, 0);
        if (n < 0 || n != static_cast<LRESULT>(entries[i].size())) {
            same = false;
            break;
        }
        std::wstring value(n + 1, L'\0');
        SendMessageW(control, text, i, reinterpret_cast<LPARAM>(value.data()));
        value.resize(n);
        same = value == entries[i];
    }
    if (!same) {
        bool visible = (GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != 0;
        int scroll = combo ? 0 : static_cast<int>(SendMessageW(control, LB_GETTOPINDEX, 0, 0));
        if (visible) {
            SendMessageW(control, WM_SETREDRAW, FALSE, 0);
        }
        SendMessageW(control, reset, 0, 0);
        for (const auto& entry : entries) {
            SendMessageW(control, add, 0, reinterpret_cast<LPARAM>(entry.c_str()));
        }
        SendMessageW(control, select, selected, 0);
        if (!combo && scroll >= 0 && scroll < static_cast<int>(entries.size())) {
            SendMessageW(control, LB_SETTOPINDEX, scroll, 0);
        }
        if (visible) {
            SendMessageW(control, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(control, nullptr, FALSE);
        }
    } else if (SendMessageW(control, combo ? CB_GETCURSEL : LB_GETCURSEL, 0, 0) != selected) {
        SendMessageW(control, select, selected, 0);
    }
}
void refreshLists() {
    std::vector<std::wstring> textures, sprites, bones{L"(No parent / unbound)"},
        parents{L"Parent: None (root)"};
    for (std::size_t i = 0; i < model.atlases.size(); ++i) {
        auto name = wide(model.atlases[i].path);
        if (i >= sheets.size() || !sheets[i].bitmap) {
            name = L"[Missing] " + name;
        }
        textures.push_back(std::move(name));
    }
    for (auto it = model.sprites.rbegin(); it != model.sprites.rend(); ++it) {
        const auto& s = *it;
        sprites.push_back(wide(s.name) + (s.bone == mag::noBone
                                              ? L""
                                              : L"  ->  " + wide(model.bones[s.bone].name)));
    }
    int parentSelection = 0;
    for (std::size_t i = 0; i < model.bones.size(); ++i) {
        const auto& b = model.bones[i];
        int depth = 0;
        for (auto p = b.parent; p != mag::noBone; p = model.bones[p].parent) {
            ++depth;
        }
        bones.push_back(std::wstring(depth * 2, L' ') + wide(b.name));
        parents.push_back(L"Parent: " + wide(b.name));
        if (b.name == placementParent) {
            parentSelection = static_cast<int>(i) + 1;
        }
    }
    if (!parentSelection) {
        placementParent.clear();
    }
    updateList(AtlasList, textures, atlasIndex);
    updateList(SpriteList, sprites,
               spriteIndex < 0 ? -1 : static_cast<int>(model.sprites.size()) - 1 - spriteIndex);
    updateList(BoneList, bones, boneIndex + 1);
    updateList(BoneParentSelect, parents, parentSelection, true);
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
void closeAudio() {
    if (audioOpen) {
        mciSendStringW(L"close mag_audio", nullptr, 0, nullptr);
    }
    audioOpen = false;
}
void playAudio() {
    if (!audioOpen) {
        return;
    }
    if (previewSpeed != 1.0f) {
        mciSendStringW(L"stop mag_audio", nullptr, 0, nullptr);
        return;
    }
    const auto ms = static_cast<unsigned long long>(1000.0 * frameIndex / model.fps);
    if (ms >= wave.duration * 1000) {
        mciSendStringW(L"stop mag_audio", nullptr, 0, nullptr);
        return;
    }
    auto cmd = L"play mag_audio from " + std::to_wstring(ms);
    mciSendStringW(cmd.c_str(), nullptr, 0, nullptr);
}
void refreshInspector() {
    if (inspectorPage == 0 && poseLayoutBone != renameBone && !layoutBusy) {
        inspectorOffset = 0;
        relayout();
    }
    const auto target = selectedTarget();
    auto pose = target ? mag::poseAt(model, *target, frameIndex) : std::nullopt;
    if (GetFocus() != GetDlgItem(mainWindow, SquashSlider)) {
        float aspect = 1.0f;
        for (std::uint32_t i = 0; i < model.bones.size(); ++i) {
            if (model.bones[i].parent == mag::noBone) {
                auto root = model.frames[frameIndex].bones[i];
                if (std::abs(root.scaleX) > 1e-6f) {
                    aspect = std::sqrt(std::abs(root.scaleY / root.scaleX));
                }
                break;
            }
        }
        SendDlgItemMessageW(mainWindow, SquashSlider, TBM_SETPOS, TRUE,
                            std::clamp(int(std::lround(aspect * 100)), 80, 125));
    }
    const auto p = pose.value_or(mag::Pose{});
    for (int id :
         {PosX, PosY, Angle, ScaleX, ScaleY, Opacity, SetKey, DeleteKey, PrevKey, NextKey}) {
        EnableWindow(GetDlgItem(mainWindow, id), target.has_value() && !playing);
    }
    // In pose mode, an attached sprite and child joint retain their local offset.
    bool locked = target && !rigOffsets() &&
                  (target->bone ? model.bones[target->index].parent != mag::noBone
                                : model.sprites[target->index].bone != mag::noBone);
    for (int id : {PosX, PosY}) {
        EnableWindow(GetDlgItem(mainWindow, id), target.has_value() && !playing && !locked);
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
    if (locked) {
        title += L" | Offset locked";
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
    std::wstring followText = L"Shadow follow: select sprite + body bone";
    if (spriteIndex >= 0) {
        for (const auto& f : follows) {
            if (f.sprite == model.sprites[spriteIndex].name) {
                hasFollow = true;
                followText =
                    L"Following " + wide(f.bone) + (f.horizontalOnly ? L" (X only)" : L" (X/Y)");
            }
        }
    }
    set(FollowLabel, followText);
    EnableWindow(GetDlgItem(mainWindow, FollowBind),
                 spriteIndex >= 0 && boneIndex >= 0 && !playing);
    EnableWindow(GetDlgItem(mainWindow, FollowClear), hasFollow && !playing);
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
        SendDlgItemMessageW(mainWindow, GroupSelect, CB_SETCURSEL, 0, 0);
    }
    EnableWindow(GetDlgItem(mainWindow, GroupApply), groupVariants.size() > 1 && !playing);
    const bool range = timelineContext && dopeFirstRow >= 0 && dopeLastRow >= 0;
    EnableWindow(GetDlgItem(mainWindow, CopyKey), !playing && (target.has_value() || range));
    EnableWindow(GetDlgItem(mainWindow, CopyTrack), !playing && target.has_value());
    EnableWindow(GetDlgItem(mainWindow, PasteKeys),
                 !playing && (!dopeClipboard.empty() ||
                              (!keyClipboard.empty() && target && clipboardBone == target->bone)));
    EnableWindow(GetDlgItem(mainWindow, DopeCopy), !playing && (range || target.has_value()));
    EnableWindow(GetDlgItem(mainWindow, DopePaste),
                 !playing && (!dopeClipboard.empty() ||
                              (!keyClipboard.empty() && target && clipboardBone == target->bone)));
    EnableWindow(GetDlgItem(mainWindow, DeleteObjectTool), target.has_value() && !playing);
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
        for (const auto& [index, pose] : track(*target)) {
            if (index > 0 && index + 1 < model.frames.size()) {
                SendDlgItemMessageW(mainWindow, Timeline, TBM_SETTIC, 0,
                                    static_cast<LPARAM>(index));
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
    set(FrameLabel, L"Frame " + std::to_wstring(frameIndex + 1) + L" / " +
                        std::to_wstring(model.frames.size()));
    if (!playing) {
        refreshInspector();
    }
    repaint();
}
void pausePlayback() {
    if (!playing) {
        return;
    }
    playing = false;
    KillTimer(mainWindow, playbackTimer);
    if (audioOpen) {
        mciSendStringW(L"stop mag_audio", nullptr, 0, nullptr);
    }
    set(Play, L"Play (K)");
    refreshInspector();
    repaint();
}
void startPlayback() {
    if (playing) {
        pausePlayback();
        return;
    }
    if (model.frames.size() < 2) {
        status(L"This clip has one frame. Click +1 sec in the timeline to add animation frames.");
        return;
    }
    enterPoseMode();
    if (frameIndex == static_cast<int>(model.frames.size() - 1)) {
        frameIndex = 0;
    }
    playbackFrame = frameIndex;
    playbackStart = std::chrono::steady_clock::now();
    if (!SetTimer(mainWindow, playbackTimer, 10, nullptr)) {
        throw std::runtime_error("Could not start playback.");
    }
    playing = true;
    refreshInspector();
    playAudio();
    set(Play, L"Pause (K)");
    if (audioOpen && previewSpeed != 1.0f) {
        status(L"Audio muted at non-1x preview speed to avoid desynchronization.");
    }
    showFrame();
}
void tickPlayback() {
    if (!playing) {
        return;
    }
    const auto elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - playbackStart).count();
    auto next = static_cast<std::uint64_t>(playbackFrame + elapsed * model.fps * previewSpeed);
    if (model.loop) {
        next %= model.frames.size();
    } else if (next >= model.frames.size()) {
        frameIndex = static_cast<int>(model.frames.size() - 1);
        pausePlayback();
        showFrame();
        return;
    }
    if (static_cast<int>(next) != frameIndex) {
        bool wrapped = static_cast<int>(next) < frameIndex;
        frameIndex = static_cast<int>(next);
        if (wrapped) {
            playAudio();
        }
        showFrame();
    }
}
void refreshTimeline() {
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
void refreshRecent() {
    SendDlgItemMessageW(mainWindow, RecentSelect, CB_RESETCONTENT, 0, 0);
    for (const auto& p : recentProjects) {
        SendDlgItemMessageW(mainWindow, RecentSelect, CB_ADDSTRING, 0,
                            reinterpret_cast<LPARAM>(p.c_str()));
    }
    if (!recentProjects.empty()) {
        SendDlgItemMessageW(mainWindow, RecentSelect, CB_SETCURSEL, 0, 0);
    }
}
void addRecent(const fs::path& path) {
    auto p = path.wstring();
    std::erase(recentProjects, p);
    recentProjects.insert(recentProjects.begin(), p);
    if (recentProjects.size() > 8) {
        recentProjects.resize(8);
    }
    refreshRecent();
}
void savePreferences() {
    if (preferencesPath.empty()) {
        return;
    }
    auto put = [&](const wchar_t* k, const std::wstring& v) {
        WritePrivateProfileStringW(L"editor", k, v.c_str(), preferencesPath.c_str());
    };
    put(L"dark", darkTheme ? L"1" : L"0");
    put(L"dock", std::to_wstring(dockMode));
    put(L"split", std::to_wstring(splitRatio));
    WritePrivateProfileStringW(L"editor", L"root", nullptr, preferencesPath.c_str());
    put(L"dope", dopeMode ? L"1" : L"0");
    put(L"workspace_v2", L"1");
    put(L"object_delete_shortcut", L"1");
    put(L"playback_k_v1", L"1");
    put(L"timeline_height", std::to_wstring(timelineHeight));
    put(L"sheet_visible", showSheet ? L"1" : L"0");
    for (const auto& k : shortcuts) {
        put((L"shortcut_" + std::to_wstring(k.command)).c_str(), std::to_wstring(k.key));
    }
    for (unsigned i = 0; i < 8; ++i) {
        put((L"recent" + std::to_wstring(i)).c_str(),
            i < recentProjects.size() ? recentProjects[i] : L"");
    }
}
void loadPreferences() {
    if (preferencesPath.empty()) {
        return;
    }
    auto get = [&](const wchar_t* k, const wchar_t* fallback) {
        wchar_t b[32768]{};
        GetPrivateProfileStringW(L"editor", k, fallback, b, 32768, preferencesPath.c_str());
        return std::wstring(b);
    };
    for (auto& k : shortcuts) {
        try {
            auto n = std::stoi(get((L"shortcut_" + std::to_wstring(k.command)).c_str(),
                                   std::to_wstring(k.initial).c_str()));
            if (n >= 0 && n <= 65535 && LOBYTE(n) != VK_ESCAPE) {
                k.key = static_cast<WORD>(n) & 0x07ff;
            }
        } catch (...) {
        }
    }
    if (get(L"playback_k_v1", L"0") != L"1") {
        for (auto& k : shortcuts) {
            if (k.command == Play && k.key == hot(VK_SPACE)) {
                k.key = k.initial;
            }
            if (k.command == SetKey && k.key == hot('K')) {
                k.key = k.initial;
            }
        }
    }
    if (get(L"object_delete_shortcut", L"0") != L"1") {
        for (auto& k : shortcuts) {
            if (k.command == DeleteKey && k.key == hot(VK_DELETE)) {
                k.key = k.initial;
            }
        }
    }
    for (std::size_t i = 0; i < std::size(shortcuts); ++i) {
        for (std::size_t j = 0; j < i; ++j) {
            if (shortcuts[i].key && shortcuts[i].key == shortcuts[j].key) {
                shortcuts[i].key = 0;
            }
        }
    }
    darkTheme = get(L"dark", L"1") == L"1";
    dopeMode = get(L"dope", L"0") == L"1";
    try {
        dockMode = std::clamp(std::stoi(get(L"dock", L"0")), 0, 2);
        splitRatio = std::clamp(std::stof(get(L"split", L"0.5")), 0.25f, 0.75f);
        if (!std::isfinite(splitRatio)) {
            splitRatio = 0.5f;
        }
    } catch (...) {
    }
    if (get(L"workspace_v2", L"0") != L"1") {
        dopeMode = true;
        splitRatio = 0.27f;
        dockMode = 0;
    } else {
        showSheet = get(L"sheet_visible", L"1") == L"1";
        try {
            timelineHeight = std::clamp(std::stoi(get(L"timeline_height", L"232")), 150, 390);
        } catch (...) {
        }
    }
    for (unsigned i = 0; i < 8; ++i) {
        auto p = get((L"recent" + std::to_wstring(i)).c_str(), L"");
        if (!p.empty()) {
            recentProjects.push_back(p);
        }
    }
}
void refreshClips() {
    std::vector<std::wstring> names;
    for (const auto& c : project.clips) {
        names.push_back(wide(c.name));
    }
    updateList(ClipSelect, names, project.active, true);
    set(ClipName, wide(project.clips.at(project.active).name));
    EnableWindow(GetDlgItem(mainWindow, RemoveClip), project.clips.size() > 1);
    set(Tempo, decimal(bpm));
    set(AudioLabel, audioPath.empty() ? L"No WAV (session only)"
                                      : fs::path(wide(audioPath)).filename().wstring());
    CheckDlgButton(mainWindow, LinkRig,
                   project.clips[project.active].sharedRig ? BST_CHECKED : BST_UNCHECKED);
}
void reset() {
    projectDirectory.clear();
    localTextures.clear();
    lastRecovery.clear();
    dopeStart = dopeSpan = 0;
    recropMode = false;
    pausePlayback();
    clearHistory();
    closeAudio();
    wave = {};
    bpm = 120;
    audioPath.clear();
    ikTracks.clear();
    meshes.clear();
    follows.clear();
    placementParent.clear();
    meshDrag = meshVertex = -1;
    SendDlgItemMessageW(mainWindow, MeshEdit, CB_SETCURSEL, 0, 0);
    dopeScroll = 0;
    timelineContext = false;
    dopeFirstRow = dopeLastRow = -1;
    dopeClipboard.clear();
    keyClipboard.clear();
    ikMode = false;
    project = {{{"idle", {}}}, 0};
    atlasZoom = {};
    rigZoom = {};
    model = {};
    model.width = 512;
    model.height = 512;
    mag::initialize(model);
    model.fps = 24;
    model.frames.resize(60, model.frames.front());
    captureKeys();
    renameBone = false;
    sheets.clear();
    atlasIndex = spriteIndex = boneIndex = -1;
    frameIndex = 0;
    dirty = false;
    boneMode = false;
    placeMode = false;
    set(NameField, L"");
    refreshLists();
    refreshSettings();
    refreshClips();
    status(
        L"Import a PNG, build your rig, then choose a frame and drag to animate. 60 frames ready.");
    relayout();
}
bool pick(wchar_t (&path)[32768], const wchar_t* filter, const wchar_t* ext, bool save) {
    OPENFILENAMEW f{};
    f.lStructSize = sizeof(f);
    f.hwndOwner = mainWindow;
    f.lpstrFile = path;
    f.nMaxFile = 32768;
    f.lpstrFilter = filter;
    f.lpstrDefExt = ext;
    f.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR |
              (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return (save ? GetSaveFileNameW(&f) : GetOpenFileNameW(&f)) != FALSE;
}
// Runtime texture names are independent of where Windows stores the actual PNG.
std::string texturePath(const fs::path& path) {
    auto folder = path.parent_path().filename();
    if (folder.empty()) {
        throw std::runtime_error("Put the PNG inside a named folder first.");
    }
    auto name = utf8((fs::path(L"gfx") / folder / path.filename()).generic_wstring());
    if (!mag::validAssetPath(name)) {
        throw std::runtime_error("Invalid texture filename or parent folder.");
    }
    return name;
}
fs::path textureRegistry() {
    return preferencesPath.empty() ? fs::path{} : preferencesPath.parent_path() / L"textures.txt";
}
void loadTextureRegistry() {
    auto path = textureRegistry();
    if (path.empty()) {
        return;
    }
    std::error_code ec;
    auto size = fs::file_size(path, ec);
    if (ec || size > 8 * 1024 * 1024) {
        return;
    }
    std::ifstream in(path, std::ios::binary);
    std::string key, value;
    while (knownTextures.size() < 4096 && in >> std::quoted(key) >> std::quoted(value)) {
        if (key.size() > 1024 || value.size() > 131072 || !mag::validAssetPath(key)) {
            continue;
        }
        auto file = fs::path(wide(value));
        if (file.is_absolute()) {
            knownTextures[key] = std::move(file);
        }
    }
}
void rememberTexture(const std::string& name, const fs::path& file) {
    localTextures[name] = file;
    if (knownTextures.size() >= 4096 && !knownTextures.contains(name)) {
        knownTextures.erase(knownTextures.begin());
    }
    knownTextures[name] = file;
    auto path = textureRegistry();
    if (path.empty()) {
        return;
    }
    auto temp = path;
    temp += L".tmp";
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    for (const auto& [key, value] : knownTextures) {
        out << std::quoted(key) << ' ' << std::quoted(utf8(value.wstring())) << '\n';
    }
    out.close();
    if (out) {
        MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
}
fs::path findTextureNear(const fs::path& folder, const std::string& name) {
    if (folder.empty()) {
        return {};
    }
    auto relative = fs::path(wide(name));
    std::error_code ec;
    auto parent = folder;
    for (int i = 0; i < 12 && !parent.empty(); ++i) {
        auto candidate = parent / relative;
        if (fs::is_regular_file(candidate, ec)) {
            return candidate;
        }
        auto next = parent.parent_path();
        if (next == parent) {
            break;
        }
        parent = next;
    }
    return {};
}
// Only automatically probe ordinary local drive paths from imported BINs.
// Device and UNC paths must be explicitly relinked by the user.
fs::path embeddedTexture(const std::string& path) {
    if (path.size() < 4 ||
        !((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) ||
        path[1] != ':' || (path[2] != '\\' && path[2] != '/') ||
        path.find(':', 2) != std::string::npos) {
        return {};
    }
    auto file = fs::path(wide(path));
    auto drive = file.root_path();
    auto type = GetDriveTypeW(drive.c_str());
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_CDROM &&
        type != DRIVE_RAMDISK) {
        return {};
    }
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        return {};
    }
    return file;
}
fs::path resolveTexture(const std::string& name) {
    std::error_code ec;
    if (auto it = localTextures.find(name);
        it != localTextures.end() && fs::is_regular_file(it->second, ec)) {
        return it->second;
    }
    if (auto it = project.textureSources.find(name); it != project.textureSources.end()) {
        auto file = embeddedTexture(it->second);
        if (!file.empty()) {
            return file;
        }
    }
    auto nearby = findTextureNear(projectDirectory, name);
    if (!nearby.empty()) {
        return nearby;
    }
    if (auto it = knownTextures.find(name);
        it != knownTextures.end() && fs::is_regular_file(it->second, ec)) {
        return it->second;
    }
    nearby = findTextureNear(fs::current_path(), name);
    if (!nearby.empty()) {
        return nearby;
    }
    throw std::runtime_error("Texture missing. Relink the PNG in the Textures tab.");
}
Sheet readSheet(const fs::path& path) {
    Sheet s;
    s.bitmap = std::make_unique<Bitmap>(path.c_str(), FALSE);
    if (s.bitmap->GetLastStatus() != Ok) {
        throw std::runtime_error("Could not open sprite sheet.");
    }
    const auto w = s.bitmap->GetWidth(), h = s.bitmap->GetHeight();
    if (!w || !h || w > 8192 || h > 8192) {
        throw std::runtime_error("Sprite sheet dimensions must be 1-8192.");
    }
    s.pixels.resize(std::size_t(w) * h * 4);
    Rect rect(0, 0, static_cast<INT>(w), static_cast<INT>(h));
    BitmapData bits{};
    if (s.bitmap->LockBits(&rect, ImageLockModeRead, PixelFormat32bppARGB, &bits) != Ok) {
        throw std::runtime_error("Could not access sprite alpha.");
    }
    for (UINT y = 0; y < h; ++y) {
        std::memcpy(s.pixels.data() + std::size_t(y) * w * 4,
                    static_cast<const std::uint8_t*>(bits.Scan0) +
                        static_cast<std::ptrdiff_t>(y) * bits.Stride,
                    std::size_t(w) * 4);
    }
    s.bitmap->UnlockBits(&bits);
    std::unique_ptr<Bitmap> decoded(
        s.bitmap->Clone(0, 0, static_cast<INT>(w), static_cast<INT>(h), PixelFormat32bppPARGB));
    if (decoded && decoded->GetLastStatus() == Ok) {
        s.bitmap = std::move(decoded);
    }
    return s;
}
void reloadSheets() {
    sheets.clear();
    sheets.resize(model.atlases.size());
    std::size_t missing = 0;
    for (std::size_t i = 0; i < model.atlases.size(); ++i) {
        try {
            const auto& a = model.atlases[i];
            auto source = resolveTexture(a.path);
            auto s = readSheet(source);
            if (s.bitmap->GetWidth() != a.width || s.bitmap->GetHeight() != a.height) {
                throw std::runtime_error("Atlas dimensions changed.");
            }
            localTextures[a.path] = fs::absolute(source);
            sheets[i] = std::move(s);
        } catch (...) {
            ++missing;
        }
    }
    status(missing ? L"Missing or mismatched sheets: " + std::to_wstring(missing) +
                         L". Select the texture and click Relink."
                   : L"All referenced sprite sheets loaded.");
    refreshLists();
    repaint();
}
void importSheetPath(const fs::path& input) {
    fs::path full = fs::weakly_canonical(input);
    auto relative = texturePath(full);
    for (std::size_t i = 0; i < model.atlases.size(); ++i) {
        if (model.atlases[i].path == relative) {
            auto replacement = readSheet(full);
            const auto& atlas = model.atlases[i];
            if (replacement.bitmap->GetWidth() != atlas.width ||
                replacement.bitmap->GetHeight() != atlas.height) {
                throw std::runtime_error("A texture with this exported path already exists with "
                                         "different dimensions. Rename the PNG or its folder.");
            }
            // Selecting a duplicate path is safe only when it refers to the same
            // source, or the user explicitly chooses to update that local mapping.
            bool same = false;
            try {
                same = fs::equivalent(resolveTexture(relative), full);
            } catch (...) {
            }
            if (!same && sheets[i].bitmap &&
                MessageBoxW(mainWindow,
                            L"A different PNG already uses this runtime path. Use the newly "
                            L"imported file for this texture?",
                            L"Duplicate texture path", MB_YESNO | MB_ICONQUESTION) != IDYES) {
                return;
            }
            rememberTexture(relative, full);
            sheets[i] = std::move(replacement);
            atlasIndex = static_cast<int>(i);
            showSheet = true;
            scenePage = 0;
            relayout();
            refreshLists();
            repaint();
            return;
        }
    }
    if (model.atlases.size() >= 64) {
        throw std::runtime_error("Atlas limit reached.");
    }
    auto s = readSheet(full);
    for (const auto& clip : project.clips) {
        for (const auto& atlas : clip.animation.atlases) {
            if (atlas.path == relative) {
                if (atlas.width != s.bitmap->GetWidth() || atlas.height != s.bitmap->GetHeight()) {
                    throw std::runtime_error(
                        "Another clip already uses this texture path with different dimensions.");
                }
                bool same = false;
                try {
                    same = fs::equivalent(resolveTexture(relative), full);
                } catch (...) {
                }
                if (!same &&
                    MessageBoxW(mainWindow,
                                L"Another clip references this path. Use the selected PNG for all "
                                L"matching clips?",
                                L"Duplicate texture path", MB_YESNO | MB_ICONQUESTION) != IDYES) {
                    return;
                }
            }
        }
    }
    remember();
    rememberTexture(relative, full);
    const bool firstImage = model.atlases.empty();
    if (firstImage) {
        model.width = s.bitmap->GetWidth();
        model.height = s.bitmap->GetHeight();
        rigZoom = {};
        set(CanvasW, std::to_wstring(model.width));
        set(CanvasH, std::to_wstring(model.height));
    }
    model.atlases.push_back({relative, s.bitmap->GetWidth(), s.bitmap->GetHeight()});
    sheets.push_back(std::move(s));
    atlasIndex = static_cast<int>(sheets.size() - 1);
    showSheet = true;
    scenePage = 0;
    relayout();
    ikMode = false;
    SendDlgItemMessageW(mainWindow, MeshEdit, CB_SETCURSEL, 0, 0);
    dirty = true;
    boneMode = false;
    placeMode = false;
    refreshLists();
    repaint();
    refreshHistory();
    status(L"Imported " + wide(relative) +
           (firstImage ? L". Stage matched to image (" + std::to_wstring(model.width) + L" x " +
                             std::to_wstring(model.height) + L")."
                       : L".") +
           L" Drag a rectangle to crop a sprite.");
}
void relinkAtlas() {
    if (atlasIndex < 0) {
        throw std::runtime_error("Select a missing or existing texture in Texture paths.");
    }
    wchar_t path[32768]{};
    if (!pick(path, L"PNG sprite sheet (*.png)\0*.png\0\0", L"png", false)) {
        return;
    }
    auto full = fs::weakly_canonical(path);
    auto replacement = readSheet(full);
    const auto old = model.atlases.at(atlasIndex);
    if (replacement.bitmap->GetWidth() != old.width ||
        replacement.bitmap->GetHeight() != old.height) {
        throw std::runtime_error("Replacement sheet dimensions must match the original.");
    }
    // Relinking repairs the editor's local source, not the game's runtime reference.
    rememberTexture(old.path, full);
    sheets[atlasIndex] = std::move(replacement);
    refreshLists();
    refreshTimeline();
    status(L"Local PNG relinked for " + wide(old.path) +
           L". Exported path and animation keys unchanged.");
}
void importSheet() {
    wchar_t path[32768]{};
    if (pick(path, L"PNG sprite sheet (*.png)\0*.png\0\0", L"png", false)) {
        importSheetPath(path);
    }
}
void loadClipAudio() {
    closeAudio();
    wave = {};
    set(AudioLabel, audioPath.empty() ? L"No WAV (session only)"
                                      : fs::path(wide(audioPath)).filename().wstring());
    if (audioPath.empty()) {
        relayout();
        return;
    }
    try {
        auto file = fs::path(wide(audioPath));
        wave = mag::readWaveform(file);
        auto cmd = L"open \"" + file.wstring() + L"\" type waveaudio alias mag_audio";
        audioOpen = mciSendStringW(cmd.c_str(), nullptr, 0, nullptr) == 0;
        if (audioOpen) {
            mciSendStringW(L"set mag_audio time format milliseconds", nullptr, 0, nullptr);
        } else {
            status(L"WAV waveform loaded, but Windows audio playback could not open it.");
        }
    } catch (...) {
        status(L"WAV reference missing or unsupported. Import the WAV again.");
    }
    relayout();
}
void activateClip(std::uint32_t index, bool keepWorkspace = false) {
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
    status(L"Transparent margins trimmed; pivot and keys preserved.");
}
void createSprite() {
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
        status(L"Crop replaced; texture-space pivot and animation retained.");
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
    status(L"Sprite created. Select a bone and use Bind / unbind in Rig.");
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
void createBone(POINT point) {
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
    auto parent = mag::noBone;
    for (std::uint32_t i = 0; i < model.bones.size(); ++i) {
        if (model.bones[i].name == placementParent) {
            parent = i;
            break;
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
    dirty = true;
    set(NameField, wide(model.bones.back().name));
    refreshLists();
    refreshTimeline();
    if (scenePage != 2) {
        scenePage = 2;
        relayout();
    }
    status(L"Bone created. Placement parent remains " +
           (placementParent.empty() ? std::wstring(L"None (root)") : wide(placementParent)) +
           L". Click an existing joint or choose a parent to change it.");
}
void writeKey(mag::Target target, std::optional<mag::Pose> pose) {
    remember();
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
    refreshTimeline();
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
    status(horizontal ? L"Sprite flipped horizontally at the current frame."
                      : L"Sprite flipped vertically at the current frame.");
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
mag::Curve readCurve() {
    return {mag::Ease::SmoothBezier};
}
mag::Curve graphCurve() {
    try {
        return readCurve();
    } catch (...) {
        if (auto target = selectedTarget()) {
            auto& keys = track(*target);
            auto it = keys.upper_bound(frameIndex);
            if (it != keys.begin()) {
                return keys.curve(std::prev(it)->first);
            }
        }
        return {};
    }
}
GraphMap graphMap(const mag::Curve& curve) {
    GraphMap map;
    map.area = {float(graphView.left + 31), float(graphView.top + 28),
                float(std::max(1L, graphView.right - graphView.left - 45)),
                float(std::max(1L, graphView.bottom - graphView.top - 48))};
    for (int i = 0; i <= 100; ++i) {
        auto y = mag::easeValue(curve, i / 100.0f);
        map.low = std::min(map.low, y - 0.05f);
        map.high = std::max(map.high, y + 0.05f);
    }
    if (curve.ease == mag::Ease::Bezier) {
        map.low = std::min({map.low, curve.y1 - 0.08f, curve.y2 - 0.08f});
        map.high = std::max({map.high, curve.y1 + 0.08f, curve.y2 + 0.08f});
    }
    return map;
}
bool beginCurveDrag(POINT point) {
    auto target = selectedTarget();
    if (!target || !track(*target).contains(frameIndex)) {
        status(L"Select an authored key before dragging curve handles.");
        return false;
    }
    auto c = graphCurve();
    if (c.ease != mag::Ease::Bezier) {
        status(L"Custom Bezier has draggable segment handles. Smooth Bezier calculates tangents "
               L"from neighboring keys.");
        return false;
    }
    auto map = graphMap(c);
    const auto p1 = map.point(c.x1, c.y1), p2 = map.point(c.x2, c.y2);
    const auto d1 = std::hypot(point.x - p1.X, point.y - p1.Y),
               d2 = std::hypot(point.x - p2.X, point.y - p2.Y);
    if (std::min(d1, d2) > 14) {
        return false;
    }
    graphHandle = d1 < d2 ? 1 : 2;
    dragGraph = map;
    graphOriginal = c;
    graphChanged = false;
    SetCapture(mainWindow);
    return true;
}
void moveCurveDrag(POINT point) {
    if (!graphHandle) {
        return;
    }
    auto p = dragGraph.value(point);
    set(graphHandle == 1 ? BezierX1 : BezierX2, decimal(p.X));
    set(graphHandle == 1 ? BezierY1 : BezierY2, decimal(p.Y));
    graphChanged = true;
    repaint();
}
void importAudioPath(const fs::path& path) {
    auto full = fs::weakly_canonical(path);
    mag::readWaveform(full);
    audioPath = utf8(full.wstring());
    loadClipAudio();
    status(L"WAV loaded for this editor session only; it will never be exported.");
}
void importAudio() {
    wchar_t path[32768]{};
    if (pick(path, L"PCM WAV (*.wav)\0*.wav\0\0", L"wav", false)) {
        importAudioPath(path);
    }
}
void importDropped(const fs::path& path) {
    auto ext = path.extension().wstring();
    for (auto& c : ext) {
        c = static_cast<wchar_t>(towlower(c));
    }
    if (ext == L".bin") {
        openProjectPath(path);
    } else if (ext == L".png") {
        importSheetPath(path);
    } else if (ext == L".wav") {
        importAudioPath(path);
    } else {
        status(L"Drop a BIN, PNG or PCM WAV file.");
    }
}
void setTempo() {
    auto value = fieldFloat(Tempo, 20, 400);
    remember();
    bpm = value;
    dirty = true;
    set(Tempo, decimal(bpm));
    refreshHistory();
    repaint();
}
int snapFrame(int index) {
    if (IsDlgButtonChecked(mainWindow, BeatSnap) != BST_CHECKED) {
        return index;
    }
    const double beat = 60.0 * model.fps / bpm;
    return std::clamp(static_cast<int>(std::llround(std::round(index / beat) * beat)), 0,
                      static_cast<int>(model.frames.size()) - 1);
}
void setCurve() {
    const auto target = selectedTarget();
    if (!target) {
        return;
    }
    auto c = readCurve();
    auto& keys = track(*target);
    auto it = keys.upper_bound(frameIndex);
    if (it == keys.begin()) {
        status(L"Select an authored key or its outgoing segment.");
        return;
    }
    auto first = std::prev(it)->first;
    auto previous = keys.curve(first);
    if (previous.ease == c.ease && previous.direction == c.direction && previous.x1 == c.x1 &&
        previous.x2 == c.x2 && previous.y1 == c.y1 && previous.y2 == c.y2) {
        refreshInspector();
        return;
    }
    remember();
    keys.curves[first] = c;
    mag::bakeTrack(model, *target, keys);
    dirty = true;
    refreshTimeline();
    status(L"Outgoing easing saved on key " + std::to_wstring(first + 1) + L".");
}
void smoothAnimation(bool wholeClip) {
    auto target = selectedTarget();
    if (!wholeClip && !target) {
        return;
    }
    auto smooth = [](mag::KeyTrack& keys) {
        for (auto it = keys.begin(); it != keys.end(); ++it) {
            auto next = std::next(it);
            if (next != keys.end() && it->second && next->second &&
                keys.curve(it->first).ease != mag::Ease::Hold) {
                keys.curves[it->first] = {mag::Ease::SmoothBezier};
            }
        }
    };
    remember();
    if (wholeClip) {
        for (std::uint32_t i = 0; i < boneKeys.size(); ++i) {
            smooth(boneKeys[i]);
            mag::bakeTrack(model, {true, i}, boneKeys[i]);
        }
        for (std::uint32_t i = 0; i < spriteKeys.size(); ++i) {
            smooth(spriteKeys[i]);
            mag::bakeTrack(model, {false, i}, spriteKeys[i]);
        }
        for (auto& [tip, keys] : ikTracks) {
            smooth(keys);
        }
    } else {
        smooth(track(*target));
        mag::bakeTrack(model, *target, track(*target));
    }
    dirty = true;
    refreshTimeline();
    status(wholeClip ? L"Smooth Bezier applied across clip. Hold and visibility changes retained."
                     : L"Smooth Bezier applied across selected track.");
}
void cleanBakedKeys() {
    // Do not destroy the original project or its undo history.
    auto next = savedProject();
    auto removed = repairImportedKeys(next);
    if (!removed) {
        status(L"No safely removable dense baked keys found.");
        return;
    }
    remember();
    project = std::move(next);
    activateClip(project.active, true);
    dirty = true;
    status(L"Removed " + std::to_wstring(removed) +
           L" redundant baked keys across clips. Undo available.");
}
void finishCurveDrag(bool commit) {
    if (!graphHandle) {
        return;
    }
    graphHandle = 0;
    if (commit && graphChanged) {
        setCurve();
    } else {
        set(BezierX1, decimal(graphOriginal.x1));
        set(BezierY1, decimal(graphOriginal.y1));
        set(BezierX2, decimal(graphOriginal.x2));
        set(BezierY2, decimal(graphOriginal.y2));
        repaint();
    }
    graphChanged = false;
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
    if (copied.empty()) {
        status(L"No authored keys in range.");
        return;
    }
    dopeClipboard.clear();
    keyClipboard = std::move(copied);
    clipboardBone = target->bone;
    EnableWindow(GetDlgItem(mainWindow, PasteKeys), TRUE);
    status(L"Copied keys in selected frame range, with original timing and curves.");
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
    status(L"Expression group switched; other variants hidden at this frame.");
}
void copySelection(bool all) {
    if (!all && timelineContext && dopeFirstRow >= 0 && dopeLastRow >= 0) {
        copyDope();
        return;
    }
    const auto target = selectedTarget();
    if (!target) {
        return;
    }
    const auto& keys = track(*target);
    if (keys.empty()) {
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
    clipboardBone = target->bone;
    keyClipboard = std::move(copied);
    EnableWindow(GetDlgItem(mainWindow, PasteKeys), TRUE);
    status(L"Copied " + std::to_wstring(keyClipboard.size()) +
           L" key(s), including easing. Paste at the playhead.");
}
void pasteSelection() {
    if (!dopeClipboard.empty()) {
        pasteDope();
        return;
    }
    const auto target = selectedTarget();
    if (!target || keyClipboard.empty() || clipboardBone != target->bone) {
        status(L"Select a compatible bone or sprite track to paste.");
        return;
    }
    if (keyClipboard.rbegin()->first >=
        model.frames.size() - static_cast<std::size_t>(frameIndex)) {
        status(L"Copied keys extend past the timeline. Increase frame count first.");
        return;
    }
    remember();
    mag::pasteKeys(model, *target, track(*target), keyClipboard, frameIndex);
    dirty = true;
    refreshTimeline();
    status(L"Pasted keys and easing at the playhead.");
}
void duplicateSelected() {
    if (spriteIndex < 0 || renameBone) {
        return;
    }
    const auto source = static_cast<std::uint32_t>(spriteIndex);
    auto oldName = model.sprites[source].name;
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
    remember();
    spriteIndex = static_cast<int>(mag::duplicateSprite(model, spriteKeys, source));
    if (meshCopy) {
        meshCopy->sprite = model.sprites[spriteIndex].name;
        meshes.push_back(std::move(*meshCopy));
    }
    if (followCopy) {
        followCopy->sprite = model.sprites[spriteIndex].name;
        follows.push_back(*followCopy);
    }
    renameBone = false;
    atlasIndex = model.sprites[spriteIndex].atlas;
    set(NameField, wide(model.sprites[spriteIndex].name));
    dirty = true;
    refreshLists();
    refreshTimeline();
    scenePage = 1;
    relayout();
    status(L"Sprite duplicated with crop, bone, pivot, keys and mesh. Drag the selected copy to "
           L"move it.");
}
void reorderSelected(bool forward, bool extreme = false) {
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
           std::to_wstring(model.sprites.size()) +
           L" (1 = front). Order updated across all frames.");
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
    status(L"Sprite pivot updated; authored key positions compensated.");
}
void setKey() {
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
    if (!rigOffsets() && (target->bone ? model.bones[target->index].parent != mag::noBone
                                       : model.sprites[target->index].bone != mag::noBone)) {
        if (auto old = mag::poseAt(model, *target, frameIndex)) {
            p.x = old->x;
            p.y = old->y;
        }
    }
    const auto curve = readCurve();
    writeKey(*target, p);
    track(*target).curves[frameIndex] = curve;
    mag::bakeTrack(model, *target, track(*target));
    refreshTimeline();
    status(L"Key saved. Between keys the transform is interpolated automatically.");
}
void deleteKey() {
    const auto target = selectedTarget();
    if (!target) {
        return;
    }
    auto& keys = track(*target);
    if (keys.size() <= 1 || !keys.contains(frameIndex)) {
        status(L"Select a key to delete. Each track must retain at least one key.");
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
    const auto& keys = track(*target);
    if (forward) {
        auto it = keys.upper_bound(frameIndex);
        if (it == keys.end()) {
            return;
        }
        frameIndex = static_cast<int>(it->first);
    } else {
        auto it = keys.lower_bound(frameIndex);
        if (it == keys.begin()) {
            return;
        }
        frameIndex = static_cast<int>(std::prev(it)->first);
    }
    showFrame();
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
    if (!clear && (boneIndex < 0 || model.sprites[id].bone != mag::noBone)) {
        throw std::runtime_error(
            "Select an unbound shadow sprite and then its body bone. Unbind first if needed.");
    }
    if (!clear && std::any_of(meshes.begin(), meshes.end(),
                              [&](const auto& m) { return m.sprite == name; })) {
        throw std::runtime_error("Clear the shadow mesh before adding a follow constraint.");
    }
    auto f = previewFrame(frameIndex);
    auto base = mag::poseAt(model, {false, id}, frameIndex);
    auto current = std::find_if(f.sprites.begin(), f.sprites.end(),
                                [&](const auto& s) { return s.sprite == id; });
    std::optional<mag::FollowBinding> next;
    if (!clear) {
        next =
            mag::bindFollow(model, f, id, boneIndex,
                            SendDlgItemMessageW(mainWindow, FollowAxis, CB_GETCURSEL, 0, 0) != 1);
    }
    remember();
    if (base && current != f.sprites.end() && old != follows.end()) {
        auto dx = current->pose.x - base->x, dy = current->pose.y - base->y;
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
    status(
        clear ? L"Follow removed; current position retained."
              : L"Translation follow enabled. Shadow retains its own rotation, scale and opacity.");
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
    mag::bindSprite(model, static_cast<std::uint32_t>(spriteIndex), next, frameIndex,
                    spriteKeys.at(spriteIndex));
    std::erase_if(meshes, [&](const auto& m) { return !mag::validMesh(model, m); });
    dirty = true;
    refreshLists();
    refreshTimeline();
    status(next == mag::noBone
               ? L"Sprite unbound."
               : L"Sprite bound: it inherits bone motion, rotation, scale and opacity.");
}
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
void pinSelectedFoot(std::optional<PointF> position = {}) {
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
    status(L"Linked clips synchronize rig definitions on clip switch or export.");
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
void bindSelectedMesh() {
    auto selected = selectedTarget();
    if (!selected || selected->bone) {
        throw std::runtime_error(
            "Select the actual leg sprite in Sprites before clicking Bind bend.");
    }
    BOOL a = FALSE, b = FALSE;
    auto first = GetDlgItemInt(mainWindow, MeshFirst, &a, FALSE),
         second = GetDlgItemInt(mainWindow, MeshSecond, &b, FALSE);
    if (!a || !b || first < 1 || second < 1 || first > model.bones.size() ||
        second > model.bones.size()) {
        throw std::runtime_error("Enter two 1-based bone indices.");
    }
    if (std::any_of(follows.begin(), follows.end(),
                    [&](const auto& f) { return f.sprite == model.sprites[spriteIndex].name; })) {
        throw std::runtime_error("Clear translation follow before binding a mesh.");
    }
    auto reference = mag::constrainedFrame(model, frameIndex, ikTracks);
    auto mode = SendDlgItemMessageW(mainWindow, MeshAxis, CB_GETCURSEL, 0, 0);
    bool rigid = mode >= 2, vertical = mode % 2 == 0;
    float split = -1;
    if (rigid && textOf(RigidSplit) != L"auto") {
        split = fieldFloat(RigidSplit, 0.01f, 0.99f);
    }
    auto binding =
        rigid
            ? mag::bindRigid(model, reference, spriteIndex, first - 1, second - 1, vertical, split)
            : mag::bindMesh(model, reference, spriteIndex, first - 1, second - 1, vertical, 12);
    remember();
    std::erase_if(meshes, [&](const auto& m) { return m.sprite == binding.sprite; });
    meshes.push_back(std::move(binding));
    dirty = true;
    refreshTimeline();
    SendDlgItemMessageW(mainWindow, MeshEdit, CB_SETCURSEL, rigid ? 0 : 1, 0);
    status((rigid ? L"Rigid split bound: " : L"Mesh bound: ") +
           wide(model.sprites[spriteIndex].name) + L" (" + wide(model.bones[first - 1].name) +
           L" / " + wide(model.bones[second - 1].name) + L"). Save BIN to retain the binding.");
}
void clearSelectedMesh() {
    if (spriteIndex < 0) {
        return;
    }
    remember();
    std::erase_if(meshes,
                  [&](const auto& m) { return m.sprite == model.sprites[spriteIndex].name; });
    dirty = true;
    refreshTimeline();
}
PointF canvasPoint(POINT point);
int selectedMesh() {
    if (spriteIndex < 0 || renameBone) {
        return -1;
    }
    for (int i = 0; i < static_cast<int>(meshes.size()); ++i) {
        if (meshes[i].sprite == model.sprites[spriteIndex].name &&
            mag::validMesh(model, meshes[i])) {
            return i;
        }
    }
    return -1;
}
const mag::SpritePose* visibleSprite(const mag::Frame& f, std::uint32_t id) {
    for (const auto& p : f.sprites) {
        if (p.sprite == id) {
            return &p;
        }
    }
    return nullptr;
}
void moveMeshEdit(POINT p) {
    if (meshDrag < 0) {
        return;
    }
    auto& mesh = meshes.at(meshDrag);
    auto f = previewFrame(frameIndex);
    auto entry = visibleSprite(f, static_cast<std::uint32_t>(spriteIndex));
    if (!entry) {
        return;
    }
    auto r = rigRect();
    auto pos = canvasPoint(p);
    auto mode = SendDlgItemMessageW(mainWindow, MeshEdit, CB_GETCURSEL, 0, 0);
    if (mode == 1 && meshVertex >= 0) {
        try {
            mag::moveMeshVertex(model, f, *entry, mesh, meshVertex, pos.X, pos.Y);
            meshChanged = true;
        } catch (const std::exception&) {
            status(L"Cannot move vertex in this singular pose.");
        }
    } else if (mode == 2) {
        auto points = mag::meshVertices(model, f, *entry, mesh);
        float scale = r.Width / model.width;
        for (std::size_t i = 0; i < points.size(); ++i) {
            float distance =
                std::hypot(p.x - r.X - points[i].x * scale, p.y - r.Y - points[i].y * scale);
            if (distance < 30) {
                auto& v = mesh.vertices[i];
                auto next =
                    std::lerp(v.weight, meshBrush, std::clamp(1 - distance / 30, 0.0f, 1.0f));
                if (next != v.weight) {
                    v.weight = next;
                    meshChanged = true;
                }
            }
        }
    }
    repaint();
}
bool beginMeshEdit(POINT p) {
    auto mode = SendDlgItemMessageW(mainWindow, MeshEdit, CB_GETCURSEL, 0, 0);
    if (mode <= 0 || inspectorPage != 3 ||
        SendDlgItemMessageW(mainWindow, PreviewMode, CB_GETCURSEL, 0, 0) != 0) {
        return false;
    }
    auto index = selectedMesh();
    if (index < 0) {
        status(L"Select a visible mesh sprite in the sprite list.");
        return true;
    }
    auto f = previewFrame(frameIndex);
    auto entry = visibleSprite(f, static_cast<std::uint32_t>(spriteIndex));
    if (!entry) {
        status(L"Mesh sprite is hidden on this frame.");
        return true;
    }
    if (meshes[index].rigid) {
        SendDlgItemMessageW(mainWindow, MeshEdit, CB_SETCURSEL, 0, 0);
        return false;
    }
    auto points = mag::meshVertices(model, f, *entry, meshes[index]);
    auto r = rigRect();
    float scale = r.Width / model.width;
    float nearest = mode == 1 ? 14 : 30;
    int vertex = -1;
    for (int i = 0; i < static_cast<int>(points.size()); ++i) {
        float d = std::hypot(p.x - r.X - points[i].x * scale, p.y - r.Y - points[i].y * scale);
        if (d < nearest) {
            nearest = d;
            vertex = i;
        }
    }
    if (vertex < 0) {
        return true;
    }
    if (mode == 2) {
        meshBrush = fieldFloat(MeshWeight, 0, 1);
    }
    meshDrag = index;
    meshVertex = vertex;
    meshOriginal = meshes[index];
    mag::initializeMeshVertices(meshes[index]);
    meshChanged = false;
    SetCapture(mainWindow);
    if (mode == 2) {
        moveMeshEdit(p);
    } else {
        repaint();
    }
    return true;
}
void finishMeshEdit(bool commit) {
    if (meshDrag < 0) {
        return;
    }
    auto index = meshDrag;
    meshDrag = -1;
    meshVertex = -1;
    auto edited = std::move(meshes[index]);
    meshes[index] = std::move(meshOriginal);
    if (commit && meshChanged) {
        remember();
        meshes[index] = std::move(edited);
        dirty = true;
        refreshHistory();
        status(L"Mesh edit saved. Undo restores the previous mesh.");
    }
    meshChanged = false;
    repaint();
}
void resetMeshWeights() {
    auto index = selectedMesh();
    if (index < 0) {
        return;
    }
    if (meshes[index].rigid) {
        status(L"Rigid joints have no mesh weights. Rebind to change the split.");
        return;
    }
    remember();
    meshes[index].vertices.clear();
    mag::initializeMeshVertices(meshes[index]);
    dirty = true;
    refreshTimeline();
    status(L"Mesh geometry and weights reset to the original gradient.");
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
    status(L"Mirrored clip created; original clip retained. IK baked into the copy.");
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
    status(L"Active source clip retargeted onto current skeleton by compatible bone names.");
}
void connectSelectedRoots() {
    auto target = selectedTarget();
    if (!target || !target->bone || model.bones[target->index].parent != mag::noBone) {
        throw std::runtime_error("Select the main body root bone first.");
    }
    auto next = savedProject();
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
           L" redundant connectors. Limb joints retained for IK.");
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
    status(reparent ? L"Bone reparented; local animation keys retained."
                    : L"Rig object deleted; attached artwork retained on bone deletion. Undo is "
                      L"available.");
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
        model.bones[boneIndex].name = value;
    } else if (spriteIndex >= 0) {
        for (std::size_t i = 0; i < model.sprites.size(); ++i) {
            if (i != static_cast<std::size_t>(spriteIndex) && model.sprites[i].name == value) {
                throw std::runtime_error("Sprite names must be unique.");
            }
        }
        auto old = model.sprites[spriteIndex].name;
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
        model.sprites[spriteIndex].name = value;
    } else {
        throw std::runtime_error("Select a sprite or bone.");
    }
    dirty = true;
    refreshLists();
    refreshTimeline();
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
                break;
            }
        }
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
    auto verts = mag::meshVertices(model, frame, entry, mesh);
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
struct TransformBox {
    mag::Target target;
    Affine parent, poseWorld;
    std::array<PointF, 8> handles, localHandles;
    PointF center, rotation, pivot;
    bool offsetLocked = false;
};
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
    box.offsetLocked = !target->bone && parent != mag::noBone && !rigOffsets();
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
    // An attached sprite has a visible selection outline, but the local offset
    // cannot be changed until the user explicitly switches to Rig offsets.
    if (box.offsetLocked) {
        return -1;
    }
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
    if (box.offsetLocked) {
        outline.SetDashStyle(DashStyleDash);
        g.DrawPolygon(&outline, corners, 4);
        for (auto p : corners) {
            g.FillRectangle(&accent, p.X - 3, p.Y - 3, 6.0f, 6.0f);
        }
        g.Restore(saved);
        return;
    }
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
bool beginDrag(POINT point) {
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
    bool jointHit = false, artHit = false;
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
    if (filter != 1 && !(GetKeyState(VK_MENU) & 0x8000)) {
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
        if (!target && !editOffsets) {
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
                    artHit = true;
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
                artHit = true;
                break;
            }
        }
    }
    if (!target) {
        return false;
    }
    const auto picked = *target;
    const bool localRotation = (GetKeyState(VK_CONTROL) & 0x8000) ||
                               SendDlgItemMessageW(mainWindow, GizmoMode, CB_GETCURSEL, 0, 0) == 1;
    if (!editOffsets) {
        // Keep selection on the actual joint. A torso endpoint is a lever for
        // its incoming body segment; knees and terminal joints rotate locally.
        // Ctrl explicitly requests local joint rotation even at a torso endpoint.
        if (jointHit && target->bone && model.bones[target->index].parent != mag::noBone) {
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
        } else if (artHit && !target->bone && model.sprites[target->index].bone != mag::noBone) {
            auto bone = model.sprites[target->index].bone;
            if (!localRotation && terminalArtworkEndpoint(bone)) {
                bone = model.bones[bone].parent;
            }
            target = mag::Target{true, bone};
            handleMode = 1;
        }
    }
    auto pose = mag::poseAt(model, *target, frameIndex);
    if (!pose) {
        return false;
    }
    auto parent =
        target->bone ? model.bones[target->index].parent : model.sprites[target->index].bone;
    dragParent = parent == mag::noBone ? Affine{} : world[parent];
    if (!target->bone && parent == mag::noBone) {
        for (const auto& p : frame.sprites) {
            if (p.sprite == target->index) {
                dragParent.x = p.pose.x - pose->x;
                dragParent.y = p.pose.y - pose->y;
                break;
            }
        }
    }
    dragLocal = dragParent.inverse(v.X, v.Y);
    dragOriginal = dragPreview = *pose;
    dragAxisX = dragAxisY = 0;
    dragAngleSum = 0;
    dragLastAngle = std::atan2(dragLocal.Y - pose->y, dragLocal.X - pose->x);
    if (handleMode == 4) {
        dragHandleLocal = box->localHandles[hit];
        dragAnchorLocal =
            target->bone && !editOffsets ? PointF(0, 0) : box->localHandles[(hit + 4) % 8];
        dragAxisX = hit != 1 && hit != 5;
        dragAxisY = hit != 3 && hit != 7;
    }
    auto mode = SendDlgItemMessageW(mainWindow, GizmoMode, CB_GETCURSEL, 0, 0);
    dragTransform = handleMode                           ? handleMode
                    : (GetKeyState(VK_SHIFT) & 0x8000)   ? 1
                    : (GetKeyState(VK_CONTROL) & 0x8000) ? 2
                    : editOffsets                        ? 0
                                  : static_cast<int>(std::clamp<LRESULT>(mode, 0, 2));
    if (!editOffsets && target->bone && model.bones[target->index].parent != mag::noBone &&
        (dragTransform == 0 || dragTransform == 3)) {
        dragTransform = 1;
    }
    dragTarget = target;
    // Select the actual hit, even when a joint or artwork drag drives another bone.
    const auto selectionTarget = picked;
    renameBone = selectionTarget.bone;
    if (renameBone) {
        boneIndex = selectionTarget.index;
        set(NameField, wide(model.bones[boneIndex].name));
    } else {
        spriteIndex = selectionTarget.index;
        atlasIndex = model.sprites[spriteIndex].atlas;
        if (!editOffsets && target->bone) {
            boneIndex = target->index;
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
    auto local = dragParent.inverse(v.X, v.Y);
    dragPreview = dragOriginal;
    if (dragTransform == 5) {
        const auto r = rigRect();
        const float pixels = (local.X - dragLocal.X) * r.Width / model.width;
        dragPreview.rotation += pixels * 0.025f;
        if (GetKeyState(VK_SHIFT) & 0x8000) {
            dragPreview.rotation = std::round(dragPreview.rotation / (pi / 12)) * (pi / 12);
        }
    } else if (dragTransform == 1) {
        auto angle = std::atan2(local.Y - dragOriginal.y, local.X - dragOriginal.x);
        if (std::hypot(local.X - dragOriginal.x, local.Y - dragOriginal.y) < 0.001f) {
            return;
        }
        dragAngleSum += std::remainder(angle - dragLastAngle, 2 * pi);
        dragLastAngle = angle;
        dragPreview.rotation += dragAngleSum;
        if (GetKeyState(VK_SHIFT) & 0x8000) {
            dragPreview.rotation = std::round(dragPreview.rotation / (pi / 12)) * (pi / 12);
        }
    } else if (dragTransform == 4) {
        dragPreview = resizePose(dragOriginal, dragHandleLocal, dragAnchorLocal, dragAxisX,
                                 dragAxisY, {local.X - dragLocal.X, local.Y - dragLocal.Y},
                                 (GetKeyState(VK_SHIFT) & 0x8000) != 0);
    } else if (dragTransform == 2) {
        auto a = std::hypot(dragLocal.X - dragOriginal.x, dragLocal.Y - dragOriginal.y);
        auto b = std::hypot(local.X - dragOriginal.x, local.Y - dragOriginal.y);
        auto factor = std::clamp(b / std::max(a, 1.0f), 0.01f, 100.0f);
        dragPreview.scaleX *= factor;
        dragPreview.scaleY *= factor;
    } else {
        dragPreview.x += local.X - dragLocal.X;
        dragPreview.y += local.Y - dragLocal.Y;
    }
    setPreviewPose(*dragTarget, dragPreview);
    repaint();
}
void finishDrag(bool commit) {
    if (!dragTarget) {
        return;
    }
    auto target = *dragTarget;
    dragTarget.reset();
    setPreviewPose(target, dragOriginal);
    if (commit &&
        (dragOriginal.x != dragPreview.x || dragOriginal.y != dragPreview.y ||
         dragOriginal.rotation != dragPreview.rotation ||
         dragOriginal.scaleX != dragPreview.scaleX || dragOriginal.scaleY != dragPreview.scaleY)) {
        writeKey(target, dragPreview);
        status(L"Key recorded on frame " + std::to_wstring(frameIndex + 1) +
               L". Move to another frame to animate.");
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
            if (!attached) {
                status(L"Bone moved, but no sprites are attached to it. Select a sprite and choose "
                       L"its bone in Pose.");
            }
        }
    } else {
        repaint();
    }
}
void checker(Graphics& g, const RectF& r) {
    HatchBrush brush(HatchStyleLargeCheckerBoard, Color(255, 61, 65, 73), Color(255, 48, 52, 60));
    g.FillRectangle(&brush, r);
}

int dopeRows() {
    return static_cast<int>(model.bones.size() + model.sprites.size());
}
mag::Target rowTarget(int row) {
    if (row < static_cast<int>(model.bones.size())) {
        return {true, static_cast<std::uint32_t>(row)};
    }
    return {false, static_cast<std::uint32_t>(row - model.bones.size())};
}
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
void beginDope(POINT p) {
    enterPoseMode();
    timelineContext = true;
    dopeAllDrag = false;
    if (p.y >= dopeView.top + 26 && p.y < dopeView.top + 47 && dopeRows()) {
        if (p.x >= dopeView.left + 122 && (GetKeyState(VK_SHIFT) & 0x8000)) {
            int f = dopeFrame(p);
            if (dopeFirstRow == 0 && dopeLastRow == dopeRows() - 1 &&
                f >= std::min(dopeFirstFrame, dopeLastFrame) &&
                f <= std::max(dopeFirstFrame, dopeLastFrame)) {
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
    auto clicked = rowTarget(row);
    bool onKey =
        track(clicked).contains(frame) || (clicked.bone && ikTracks.contains(clicked.index) &&
                                           ikTracks.at(clicked.index).contains(frame));
    bool selecting = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    dopeMoving = p.x >= dopeView.left + 122 && !selecting &&
                 (onKey || ((GetKeyState(VK_SHIFT) & 0x8000) && inside));
    dopeDelta = 0;
    if (dopeMoving) {
        if (!inside) {
            dopeFirstRow = dopeLastRow = row;
            dopeFirstFrame = dopeLastFrame = frame;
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
    dopeDrag = false;
    dopeAllDrag = false;
    bool moving = dopeMoving;
    dopeMoving = false;
    int delta = dopeDelta;
    dopeDelta = 0;
    if (!moving || !delta) {
        repaint();
        return;
    }
    auto newBones = boneKeys, newSprites = spriteKeys;
    auto newIK = ikTracks;
    auto first = std::min(dopeFirstFrame, dopeLastFrame),
         last = std::max(dopeFirstFrame, dopeLastFrame);
    for (int row = std::min(dopeFirstRow, dopeLastRow);
         row <= std::max(dopeFirstRow, dopeLastRow) && row < dopeRows(); ++row) {
        auto t = rowTarget(row);
        auto& k = (t.bone ? newBones : newSprites)[t.index];
        k = mag::moveKeys(k, first, last, delta, model.frames.size());
        if (t.bone && newIK.contains(t.index)) {
            newIK[t.index] = mag::moveKeys(newIK[t.index], first, last, delta, model.frames.size());
        }
    }
    remember();
    boneKeys = std::move(newBones);
    spriteKeys = std::move(newSprites);
    ikTracks = std::move(newIK);
    for (std::uint32_t i = 0; i < boneKeys.size(); ++i) {
        mag::bakeTrack(model, {true, i}, boneKeys[i]);
    }
    for (std::uint32_t i = 0; i < spriteKeys.size(); ++i) {
        mag::bakeTrack(model, {false, i}, spriteKeys[i]);
    }
    dopeFirstFrame =
        std::clamp(dopeFirstFrame + delta, 0, static_cast<int>(model.frames.size()) - 1);
    dopeLastFrame = std::clamp(dopeLastFrame + delta, 0, static_cast<int>(model.frames.size()) - 1);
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
    std::vector<mag::Target> changed;
    std::size_t removed = 0;
    bool retained = false;
    auto eraseRange = [&](mag::KeyTrack& keys, bool keepBase) {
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
        auto t = rowTarget(row);
        auto& keys = (t.bone ? newBones : newSprites)[t.index];
        auto n = eraseRange(keys, true);
        removed += n;
        if (n) {
            changed.push_back(t);
        }
        if (t.bone) {
            auto it = newIK.find(t.index);
            if (it != newIK.end()) {
                removed += eraseRange(it->second, false);
                if (it->second.empty()) {
                    newIK.erase(it);
                }
            }
        }
    }
    if (!removed) {
        status(retained ? L"Each transform track needs one base key."
                        : L"No keys in the selected range.");
        return;
    }
    remember();
    boneKeys = std::move(newBones);
    spriteKeys = std::move(newSprites);
    ikTracks = std::move(newIK);
    for (auto t : changed) {
        mag::bakeTrack(model, t, track(t));
    }
    dirty = true;
    refreshTimeline();
    status(L"Deleted " + std::to_wstring(removed) + L" selected key(s)." +
           (retained ? std::wstring(L" Base keys retained.") : std::wstring{}));
}
void copyDope() {
    if (dopeFirstRow < 0 || dopeLastRow < 0) {
        copySelection(false);
        return;
    }
    std::vector<DopeEntry> copied;
    int first = std::min(dopeFirstFrame, dopeLastFrame),
        last = std::max(dopeFirstFrame, dopeLastFrame);
    for (int row = std::max(0, std::min(dopeFirstRow, dopeLastRow));
         row <= std::max(dopeFirstRow, dopeLastRow) && row < dopeRows(); ++row) {
        auto t = rowTarget(row);
        auto keys = mag::copyKeys(track(t), first, last);
        mag::KeyTrack ik;
        if (t.bone && ikTracks.contains(t.index)) {
            ik = mag::copyKeys(ikTracks.at(t.index), first, last);
        }
        if (keys.empty() && ik.empty() && first == last) {
            keys[0] = mag::poseAt(model, t, first);
            auto prev = track(t).upper_bound(first);
            keys.curves[0] = prev == track(t).begin() ? mag::Curve{mag::Ease::SmoothBezier}
                                                      : track(t).curve(std::prev(prev)->first);
        }
        if (!keys.empty() || !ik.empty()) {
            copied.push_back({t, std::move(keys),
                              t.bone ? model.bones[t.index].name : model.sprites[t.index].name,
                              std::move(ik)});
        }
    }
    if (copied.empty()) {
        status(L"No keys in selection.");
        return;
    }
    clipboardSingleRow = dopeFirstRow == dopeLastRow;
    dopeClipboard = std::move(copied);
    keyClipboard.clear();
    refreshInspector();
    status(L"Copied keys and IK targets across " + std::to_wstring(dopeClipboard.size()) +
           L" tracks.");
}
void pasteDope() {
    if (dopeClipboard.empty()) {
        pasteSelection();
        return;
    }
    auto newBones = boneKeys, newSprites = spriteKeys;
    auto newIK = ikTracks;
    std::vector<mag::Target> changed;
    const auto selected = selectedTarget();
    const auto remaining = model.frames.size() - static_cast<std::size_t>(frameIndex);
    for (const auto& e : dopeClipboard) {
        auto t = e.target;
        if (clipboardSingleRow && dopeClipboard.size() == 1 && e.ik.empty() && selected &&
            selected->bone == t.bone) {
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
            (!e.ik.empty() && e.ik.rbegin()->first >= remaining)) {
            throw std::runtime_error("Copied keys extend past timeline. Add frames first.");
        }
        auto merge = [&](mag::KeyTrack& into, const mag::KeyTrack& from) {
            for (const auto& [offset, pose] : from) {
                into[frameIndex + offset] = pose;
                into.curves[frameIndex + offset] = from.curve(offset);
            }
        };
        if (!e.keys.empty()) {
            merge((t.bone ? newBones : newSprites)[t.index], e.keys);
            changed.push_back(t);
        }
        if (!e.ik.empty()) {
            if (!t.bone || model.bones[t.index].parent == mag::noBone ||
                model.bones[model.bones[t.index].parent].parent == mag::noBone) {
                throw std::runtime_error("IK keys require a valid foot chain.");
            }
            merge(newIK[t.index], e.ik);
        }
    }
    remember();
    boneKeys = std::move(newBones);
    spriteKeys = std::move(newSprites);
    ikTracks = std::move(newIK);
    for (auto t : changed) {
        mag::bakeTrack(model, t, track(t));
    }
    dirty = true;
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
    if (allSelected) {
        float a = x(std::min(dopeFirstFrame, dopeLastFrame)),
              b = x(std::max(dopeFirstFrame, dopeLastFrame));
        g.FillRectangle(&selection, a - 4, r.Y + 26, std::max(8.0f, b - a + 8), 21.0f);
    }
    std::vector<bool> aggregate(visibleSpan());
    auto collect = [&](const mag::KeyTrack& keys) {
        for (auto it = keys.lower_bound(dopeStart);
             it != keys.end() && it->first < static_cast<std::size_t>(dopeStart + visibleSpan());
             ++it) {
            aggregate[it->first - dopeStart] = true;
        }
    };
    for (const auto& keys : boneKeys) {
        collect(keys);
    }
    for (const auto& keys : spriteKeys) {
        collect(keys);
    }
    for (const auto& [tip, keys] : ikTracks) {
        collect(keys);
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
        auto target = rowTarget(row);
        if (auto selected = selectedTarget();
            selected && selected->bone == target.bone && selected->index == target.index) {
            SolidBrush highlight(Color(255, 45, 78, 88));
            g.FillRectangle(&highlight, r.X, y, 118.0f, 21.0f);
        }
        auto name =
            wide(target.bone ? model.bones[target.index].name : model.sprites[target.index].name);
        g.DrawString(name.c_str(), -1, &font, RectF(r.X + 4, y + 3, 114, 19), nullptr, &text);
        if (dopeFirstRow >= 0 && row >= std::min(dopeFirstRow, dopeLastRow) &&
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
            if (dopeMoving && row >= std::min(dopeFirstRow, dopeLastRow) &&
                row <= std::max(dopeFirstRow, dopeLastRow) &&
                f >= std::min(dopeFirstFrame, dopeLastFrame) &&
                f <= std::max(dopeFirstFrame, dopeLastFrame)) {
                f += dopeDelta;
            }
            if (f < dopeStart || f >= dopeStart + visibleSpan()) {
                continue;
            }
            float px = x(f), py = y + 10;
            PointF diamond[] = {{px, py - 4}, {px + 4, py}, {px, py + 4}, {px - 4, py}};
            g.FillPolygon(target.bone ? &bone : &sprite, diamond, 4);
        }
        if (target.bone) {
            if (auto it = ikTracks.find(target.index); it != ikTracks.end()) {
                for (const auto& [frame, p] : it->second) {
                    int f = static_cast<int>(frame);
                    if (dopeMoving && row >= std::min(dopeFirstRow, dopeLastRow) &&
                        row <= std::max(dopeFirstRow, dopeLastRow) &&
                        f >= std::min(dopeFirstFrame, dopeLastFrame) &&
                        f <= std::max(dopeFirstFrame, dopeLastFrame)) {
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
void drawGraph(Graphics& g) {
    auto c = graphCurve();
    const auto m = graphHandle ? dragGraph : graphMap(c);
    auto saved = g.Save();
    RectF bounds(float(graphView.left), float(graphView.top),
                 float(graphView.right - graphView.left), float(graphView.bottom - graphView.top));
    g.SetClip(bounds);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    SolidBrush bg(Color(255, 27, 31, 39)), text(Color(255, 205, 214, 227)),
        muted(Color(255, 145, 156, 173)), handle(Color(255, 249, 191, 82));
    Pen border(Color(255, 80, 93, 110)), grid(Color(255, 52, 61, 75)),
        baseline(Color(255, 99, 112, 129)), curve(Color(255, 85, 215, 232), 2.2f),
        tangent(Color(255, 249, 191, 82), 1.4f);
    tangent.SetDashStyle(DashStyleDash);
    g.FillRectangle(&bg, bounds);
    g.DrawRectangle(&border, bounds);
    FontFamily family(L"Segoe UI");
    Font font(&family, 11, FontStyleRegular, UnitPixel);
    if (c.ease == mag::Ease::SmoothBezier) {
        if (auto target = selectedTarget()) {
            auto channel = std::clamp<LRESULT>(
                SendDlgItemMessageW(mainWindow, SmoothChannel, CB_GETCURSEL, 0, 0), 0, 5);
            auto value = [&](const mag::Pose& p) {
                switch (channel) {
                case 0:
                    return p.x;
                case 1:
                    return p.y;
                case 2:
                    return p.rotation * 180 / pi;
                case 3:
                    return p.scaleX;
                case 4:
                    return p.scaleY;
                default:
                    return p.opacity;
                }
            };
            float low = std::numeric_limits<float>::infinity(), high = -low;
            for (std::size_t f = 0; f < model.frames.size(); ++f) {
                if (auto pose = mag::poseAt(model, *target, f)) {
                    auto v = value(*pose);
                    low = std::min(low, v);
                    high = std::max(high, v);
                }
            }
            if (!std::isfinite(low)) {
                low = 0;
                high = 1;
            }
            if (high - low < 0.001f) {
                low -= 0.5f;
                high += 0.5f;
            }
            GraphMap map = m;
            map.low = low;
            map.high = high;
            auto point = [&](std::size_t f, float v) {
                return map.point(float(f) / std::max<std::size_t>(1, model.frames.size() - 1), v);
            };
            g.DrawString(L"SMOOTH BEZIER / WHOLE TRACK", -1, &font,
                         PointF(bounds.X + 9, bounds.Y + 6), &text);
            for (int i = 0; i <= 4; ++i) {
                float y = low + (high - low) * i / 4;
                g.DrawLine(&grid, map.point(0, y), map.point(1, y));
            }
            std::optional<PointF> previous;
            // Sample for display only; authored and baked animation data remain intact.
            auto step = std::max<std::size_t>(1, model.frames.size() / 1000);
            for (std::size_t f = 0;; f = std::min(f + step, model.frames.size() - 1)) {
                if (auto pose = mag::poseAt(model, *target, f)) {
                    auto pt = point(f, value(*pose));
                    if (previous) {
                        g.DrawLine(&curve, *previous, pt);
                    }
                    previous = pt;
                } else {
                    previous.reset();
                }
                if (f == model.frames.size() - 1) {
                    break;
                }
            }
            for (const auto& [f, pose] : track(*target)) {
                if (pose) {
                    auto pt = point(f, value(*pose));
                    g.FillEllipse(&handle, pt.X - 3, pt.Y - 3, 6.0f, 6.0f);
                }
            }
            g.DrawString(L"1", -1, &font, PointF(map.area.X, map.area.GetBottom() + 2), &muted);
            auto end = std::to_wstring(model.frames.size());
            g.DrawString(end.c_str(), -1, &font,
                         PointF(map.area.GetRight() - 29, map.area.GetBottom() + 2), &muted);
            g.Restore(saved);
            return;
        }
    }
    g.DrawString(L"EASING  /  OUTGOING SEGMENT", -1, &font, PointF(bounds.X + 9, bounds.Y + 6),
                 &text);
    for (int i = 0; i <= 4; ++i) {
        auto a = m.point(i / 4.0f, m.low), b = m.point(i / 4.0f, m.high);
        g.DrawLine(&grid, a, b);
    }
    for (float y : {0.0f, 0.5f, 1.0f}) {
        auto a = m.point(0, y), b = m.point(1, y);
        g.DrawLine(y == 0 || y == 1 ? &baseline : &grid, a, b);
        const auto label = decimal(y);
        g.DrawString(label.c_str(), -1, &font, PointF(bounds.X + 4, a.Y - 7), &muted);
    }
    std::vector<PointF> points;
    points.reserve(129);
    for (int i = 0; i <= 128; ++i) {
        float t = i / 128.0f;
        points.push_back(m.point(t, mag::easeValue(c, t)));
    }
    g.DrawLines(&curve, points.data(), static_cast<INT>(points.size()));
    if (c.ease == mag::Ease::Bezier) {
        auto p1 = m.point(c.x1, c.y1), p2 = m.point(c.x2, c.y2);
        g.DrawLine(&tangent, m.point(0, 0), p1);
        g.DrawLine(&tangent, m.point(1, 1), p2);
        for (auto p : {p1, p2}) {
            g.FillEllipse(&handle, p.X - 5, p.Y - 5, 10.0f, 10.0f);
        }
    }
    g.DrawString(L"0%", -1, &font, PointF(m.area.X, m.area.GetBottom() + 2), &muted);
    g.DrawString(L"100%", -1, &font, PointF(m.area.GetRight() - 29, m.area.GetBottom() + 2),
                 &muted);
    g.Restore(saved);
}
void drawWave(Graphics& g) {
    RectF r(float(waveView.left), float(waveView.top), float(waveView.right - waveView.left),
            float(waveView.bottom - waveView.top));
    SolidBrush bg(Color(255, 29, 34, 43)), ink(Color(255, 190, 204, 218));
    Pen line(Color(255, 64, 78, 94)), peak(Color(255, 99, 196, 179)),
        beatPen(Color(255, 98, 110, 134)), cursor(Color(255, 247, 188, 75), 2);
    g.FillRectangle(&bg, r);
    const double duration = double(model.frames.size()) / model.fps;
    for (double t = 0; t < duration && t / (60.0 / bpm) < 5000; t += 60.0 / bpm) {
        float x = r.X + float(t / duration) * r.Width;
        g.DrawLine(&beatPen, x, r.Y, x, r.GetBottom());
    }
    if (!wave.peaks.empty()) {
        for (int px = 0; px < static_cast<int>(r.Width); ++px) {
            double t = duration * px / r.Width;
            if (t >= wave.duration) {
                break;
            }
            auto index = std::min(wave.peaks.size() - 1,
                                  static_cast<std::size_t>(t / wave.duration * wave.peaks.size()));
            float height = wave.peaks[index] * (r.Height - 4) * 0.5f;
            g.DrawLine(&peak, r.X + px, r.Y + r.Height / 2 - height, r.X + px,
                       r.Y + r.Height / 2 + height);
        }
    } else {
        FontFamily ff(L"Segoe UI");
        Font font(&ff, 11, FontStyleRegular, UnitPixel);
        g.DrawString(L"Beat grid / import PCM WAV for waveform", -1, &font,
                     PointF(r.X + 8, r.Y + 8), &ink);
    }
    float playhead = r.X + float(frameIndex) / model.frames.size() * r.Width;
    g.DrawLine(&cursor, playhead, r.Y, playhead, r.GetBottom());
}
const mag::MeshBinding* meshFor(const mag::Sprite& s) {
    for (const auto& m : meshes) {
        if (m.sprite == s.name && mag::validMesh(model, m)) {
            return &m;
        }
    }
    return nullptr;
}
void drawWeighted(Graphics& g, const mag::Frame& frame, const mag::SpritePose& entry,
                  const mag::MeshBinding& mesh, Bitmap* bitmap, ImageAttributes& attr, float x,
                  float y, float scale) {
    const auto& s = model.sprites[entry.sprite];
    auto points = mag::meshVertices(model, frame, entry, mesh);
    g.ResetTransform();
    auto p = [&](unsigned i) { return PointF(x + points[i].x * scale, y + points[i].y * scale); };
    if (mesh.rigid) {
        for (unsigned part = 0; part < 2; ++part) {
            unsigned k = part * 4;
            PointF dest[] = {p(k), p(k + (mesh.vertical ? 1 : 2)), p(k + (mesh.vertical ? 2 : 1))};
            float start = part ? mesh.split : 0, len = part ? 1 - mesh.split : mesh.split;
            g.DrawImage(bitmap, dest, 3, s.crop.x + (mesh.vertical ? 0 : start * s.crop.width),
                        s.crop.y + (mesh.vertical ? start * s.crop.height : 0),
                        s.crop.width * (mesh.vertical ? 1 : len),
                        s.crop.height * (mesh.vertical ? len : 1), UnitPixel, &attr);
        }
        return;
    }
    for (unsigned i = 0; i < mesh.divisions; ++i) {
        PointF a = p(i * 2), b = p(i * 2 + 1), c = p(i * 2 + 2), d = p(i * 2 + 3);
        if (!mesh.vertical) {
            std::swap(b, c);
        }
        float u = mesh.vertical ? 0 : float(i) / mesh.divisions,
              v = mesh.vertical ? float(i) / mesh.divisions : 0;
        float sw = float(s.crop.width) / (mesh.vertical ? 1 : mesh.divisions),
              sh = float(s.crop.height) / (mesh.vertical ? mesh.divisions : 1);
        PointF second(a);
        second.X = b.X + c.X - d.X;
        second.Y = b.Y + c.Y - d.Y;
        auto triangle = [&](PointF p0, PointF p1, PointF p2, PointF origin, PointF topRight,
                            PointF bottomLeft) {
            auto state = g.Save();
            GraphicsPath clip;
            PointF polygon[] = {p0, p1, p2};
            clip.AddPolygon(polygon, 3);
            g.SetClip(&clip, CombineModeIntersect);
            PointF dest[] = {origin, topRight, bottomLeft};
            g.DrawImage(bitmap, dest, 3, s.crop.x + u * s.crop.width, s.crop.y + v * s.crop.height,
                        sw, sh, UnitPixel, &attr);
            g.Restore(state);
        };
        triangle(a, b, c, a, b, c);
        triangle(b, d, c, second, b, c);
    }
}
void renderClean(Graphics& g, const mag::Frame& frame) {
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    auto world = worldBones(frame);
    std::vector<float> alpha;
    for (std::size_t i = 0; i < model.bones.size(); ++i) {
        auto p = model.bones[i].parent;
        alpha.push_back(frame.bones[i].opacity * (p == mag::noBone ? 1 : alpha[p]));
    }
    for (const auto& entry : frame.sprites) {
        const auto& s = model.sprites[entry.sprite];
        auto* bmp = sheets.at(s.atlas).bitmap.get();
        if (!bmp) {
            throw std::runtime_error("Missing referenced texture.");
        }
        auto t = transform(entry.pose);
        float opacity = entry.pose.opacity;
        if (s.bone != mag::noBone) {
            t = compose(world[s.bone], t);
            opacity *= alpha[s.bone];
        }
        if (opacity <= 0) {
            continue;
        }
        ColorMatrix cm = {{{1, 0, 0, 0, 0},
                           {0, 1, 0, 0, 0},
                           {0, 0, 1, 0, 0},
                           {0, 0, 0, opacity, 0},
                           {0, 0, 0, 0, 1}}};
        ImageAttributes attr;
        attr.SetColorMatrix(&cm);
        if (auto mesh = meshFor(s)) {
            drawWeighted(g, frame, entry, *mesh, bmp, attr, 0, 0, 1);
        } else {
            Matrix m(t.a, t.b, t.c, t.d, t.x, t.y);
            g.SetTransform(&m);
            g.DrawImage(bmp, RectF(-s.pivotX, -s.pivotY, float(s.crop.width), float(s.crop.height)),
                        float(s.crop.x), float(s.crop.y), float(s.crop.width), float(s.crop.height),
                        UnitPixel, &attr);
        }
    }
    g.ResetTransform();
}
fs::path sequenceFile(const fs::path& output, std::size_t frame) {
    auto index = std::to_wstring(frame + 1);
    index = std::wstring(index.size() < 5 ? 5 - index.size() : 0, L'0') + index;
    return output.parent_path() / (output.stem().wstring() + L"_" + index + L".png");
}
void exportImagesTo(const fs::path& output, bool gif) {
    if (std::uint64_t(model.width) * model.height * model.frames.size() > 300000000ull) {
        throw std::runtime_error(
            "Image export exceeds 300 million total pixels; reduce canvas or frame count.");
    }
    for (const auto& sheet : sheets) {
        if (!sheet.bitmap) {
            throw std::runtime_error("Load all referenced textures before image export.");
        }
    }
    CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    std::unique_ptr<mag::GifWriter> writer;
    if (gif) {
        writer = std::make_unique<mag::GifWriter>(output, model.width, model.height, model.fps,
                                                  model.loop);
    }
    for (std::size_t i = 0; i < model.frames.size(); ++i) {
        Bitmap bitmap(model.width, model.height, PixelFormat32bppARGB);
        {
            Graphics g(&bitmap);
            g.Clear(Color(0, 0, 0, 0));
            renderClean(g, mag::constrainedFrame(model, i, ikTracks));
        }
        if (gif) {
            Rect r(0, 0, model.width, model.height);
            BitmapData bits{};
            if (bitmap.LockBits(&r, ImageLockModeRead, PixelFormat32bppARGB, &bits) != Ok) {
                throw std::runtime_error("Could not access rendered frame.");
            }
            std::vector<std::uint8_t> pixels(std::size_t(model.width) * model.height * 4);
            for (unsigned y = 0; y < model.height; ++y) {
                std::memcpy(pixels.data() + std::size_t(y) * model.width * 4,
                            static_cast<const std::uint8_t*>(bits.Scan0) +
                                std::ptrdiff_t(y) * bits.Stride,
                            std::size_t(model.width) * 4);
            }
            bitmap.UnlockBits(&bits);
            writer->add(pixels);
        } else {
            auto file = sequenceFile(output, i);
            if (bitmap.Save(file.c_str(), &png) != Ok) {
                throw std::runtime_error("PNG export failed.");
            }
        }
    }
    if (writer) {
        writer->finish();
    }
    status(gif ? L"Animated GIF exported." : L"Transparent PNG sequence exported.");
}
void exportImages(bool gif) {
    wchar_t path[32768]{};
    if (!pick(path,
              gif ? L"Animated GIF (*.gif)\0*.gif\0\0" : L"PNG sequence prefix (*.png)\0*.png\0\0",
              gif ? L"gif" : L"png", true)) {
        return;
    }
    fs::path output(path);
    if (!gif) {
        for (std::size_t i = 0; i < model.frames.size(); ++i) {
            if (fs::exists(sequenceFile(output, i))) {
                if (MessageBoxW(mainWindow, L"Some numbered frames already exist. Overwrite them?",
                                L"PNG sequence", MB_YESNO | MB_ICONWARNING) != IDYES) {
                    return;
                }
                break;
            }
        }
    }
    if (gif) {
        auto temp = output;
        temp += L".magtmp_" + std::to_wstring(GetCurrentProcessId());
        try {
            exportImagesTo(temp, true);
            if (!MoveFileExW(temp.c_str(), output.c_str(),
                             MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                throw std::runtime_error("Could not replace GIF output.");
            }
        } catch (...) {
            std::error_code ec;
            fs::remove(temp, ec);
            throw;
        }
    } else {
        exportImagesTo(output, false);
    }
}
void drawMeshOverlay(Graphics& g, const mag::Frame& frame, RectF r, float scale) {
    int index = selectedMesh();
    if (index < 0 || playing ||
        SendDlgItemMessageW(mainWindow, MeshEdit, CB_GETCURSEL, 0, 0) <= 0) {
        return;
    }
    auto entry = visibleSprite(frame, static_cast<std::uint32_t>(spriteIndex));
    if (!entry) {
        return;
    }
    const auto& mesh = meshes[index];
    if (mesh.rigid) {
        return;
    }
    auto vertices = mag::meshVertices(model, frame, *entry, mesh);
    auto point = [&](std::size_t i) {
        return PointF(r.X + vertices[i].x * scale, r.Y + vertices[i].y * scale);
    };
    Pen wire(Color(210, 215, 231, 242), 1);
    for (unsigned i = 0; i <= mesh.divisions; ++i) {
        g.DrawLine(&wire, point(i * 2), point(i * 2 + 1));
        if (i < mesh.divisions) {
            g.DrawLine(&wire, point(i * 2), point(i * 2 + 2));
            g.DrawLine(&wire, point(i * 2 + 1), point(i * 2 + 3));
            g.DrawLine(&wire, point(i * 2 + 1), point(i * 2 + 2));
        }
    }
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        auto p = point(i);
        float w = mesh.vertices.empty() ? float(i / 2) / mesh.divisions : mesh.vertices[i].weight;
        SolidBrush color(Color(255, BYTE(65 + 185 * w), BYTE(190 - 70 * w), BYTE(245 - 145 * w)));
        g.FillEllipse(&color, p.X - 4, p.Y - 4, 8.0f, 8.0f);
        if (static_cast<int>(i) == meshVertex) {
            g.DrawEllipse(&wire, p.X - 7, p.Y - 7, 14.0f, 14.0f);
        }
    }
}
void draw(HDC dc, HRGN invalid = nullptr) {
    Graphics g(dc);
    auto needs = [&](const RECT& area) { return !invalid || RectInRegion(invalid, &area); };
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.Clear(darkTheme ? Color(255, 29, 32, 39) : Color(255, 235, 239, 244));
    SolidBrush dark(Color(255, 20, 23, 29));
    Pen border(Color(255, 83, 91, 106)), cyan(Color(255, 80, 216, 240), 2),
        yellow(Color(255, 248, 190, 80), 2);
    for (const auto& r : {atlasView, rigView}) {
        if (r.bottom <= r.top || r.right <= r.left) {
            continue;
        }
        RectF box(float(r.left), float(r.top), float(r.right - r.left), float(r.bottom - r.top));
        g.FillRectangle(&dark, box);
        g.DrawRectangle(&border, box);
    }
    if (dopeMode && needs(dopeView)) {
        drawDope(g);
    }
    if (showSheet && canCrop() && needs(atlasView)) {
        auto atlasState = g.Save();
        g.SetClip(RectF(float(atlasView.left), float(atlasView.top),
                        float(atlasView.right - atlasView.left),
                        float(atlasView.bottom - atlasView.top)));
        auto r = atlasRect();
        const auto& a = model.atlases[atlasIndex];
        checker(g, r);
        g.DrawImage(sheets[atlasIndex].bitmap.get(), r);
        for (std::size_t i = 0; i < model.sprites.size(); ++i) {
            const auto& s = model.sprites[i];
            if (s.atlas != static_cast<std::uint32_t>(atlasIndex)) {
                continue;
            }
            auto c = s.crop;
            RectF cr(r.X + c.x * r.Width / a.width, r.Y + c.y * r.Height / a.height,
                     c.width * r.Width / a.width, c.height * r.Height / a.height);
            g.DrawRectangle(i == static_cast<std::size_t>(spriteIndex) ? &yellow : &cyan, cr);
        }
        if (dragging) {
            auto a = atlasPoint(dragStart), b = atlasPoint(dragEnd);
            const auto& sheet = model.atlases[atlasIndex];
            RectF cr(r.X + std::min(a.X, b.X) * r.Width / sheet.width,
                     r.Y + std::min(a.Y, b.Y) * r.Height / sheet.height,
                     std::abs(a.X - b.X) * r.Width / sheet.width,
                     std::abs(a.Y - b.Y) * r.Height / sheet.height);
            g.DrawRectangle(&yellow, cr);
        }
        g.Restore(atlasState);
    }
    auto emptyHint = [&](RECT area, const wchar_t* title, const wchar_t* sub) {
        if (area.right <= area.left || area.bottom <= area.top) {
            return;
        }
        FontFamily ff(L"Segoe UI");
        Font heading(&ff, 16, FontStyleBold, UnitPixel),
            hintFont(&ff, 12, FontStyleRegular, UnitPixel);
        SolidBrush ink(Color(255, 211, 222, 235)), muted(Color(255, 146, 159, 177));
        StringFormat format;
        format.SetAlignment(StringAlignmentCenter);
        format.SetLineAlignment(StringAlignmentCenter);
        float x = float(area.left), y = float(area.top), w = float(area.right - area.left),
              h = float(area.bottom - area.top);
        g.DrawString(title, -1, &heading, RectF(x + 8, y + h / 2 - 34, w - 16, 28), &format, &ink);
        g.DrawString(sub, -1, &hintFont, RectF(x + 12, y + h / 2 - 4, w - 24, 48), &format, &muted);
    };
    if (showSheet && !canCrop()) {
        emptyHint(atlasView, L"No sprite sheet", L"Import a PNG or drop one here");
    }
    if (needs(rigView)) {
        const auto r = rigRect();
        auto rigState = g.Save();
        g.SetClip(RectF(float(rigView.left), float(rigView.top),
                        float(rigView.right - rigView.left), float(rigView.bottom - rigView.top)));
        auto preview = SendDlgItemMessageW(mainWindow, PreviewMode, CB_GETCURSEL, 0, 0);
        if (preview == 1) {
            SolidBrush black(Color(255, 15, 18, 23));
            g.FillRectangle(&black, r);
        } else {
            checker(g, r);
        }
        const float scale = r.Width / model.width;
        const auto frame = previewFrame(frameIndex);
        const auto world = worldBones(frame);
        auto state = g.Save();
        g.SetClip(r, CombineModeIntersect);
        auto renderFrame = [&](const mag::Frame& sample, float strength, float red, float green,
                               float blue, bool /*outline*/) {
            const auto sampleWorld = worldBones(sample);
            std::vector<float> alpha;
            for (std::size_t i = 0; i < model.bones.size(); ++i) {
                const auto p = model.bones[i].parent;
                alpha.push_back(sample.bones[i].opacity * (p == mag::noBone ? 1.0f : alpha[p]));
            }
            for (const auto& entry : sample.sprites) {
                const auto& s = model.sprites[entry.sprite];
                const auto& sheet = sheets[s.atlas];
                if (!sheet.bitmap) {
                    continue;
                }
                auto t = transform(entry.pose);
                float opacity = entry.pose.opacity * strength;
                if (s.bone != mag::noBone) {
                    t = compose(sampleWorld[s.bone], t);
                    opacity *= alpha[s.bone];
                }
                Matrix m(t.a * scale, t.b * scale, t.c * scale, t.d * scale, r.X + t.x * scale,
                         r.Y + t.y * scale);
                if (opacity <= 0) {
                    continue;
                }
                g.SetTransform(&m);
                ColorMatrix cm = {{{red, 0, 0, 0, 0},
                                   {0, green, 0, 0, 0},
                                   {0, 0, blue, 0, 0},
                                   {0, 0, 0, opacity, 0},
                                   {0, 0, 0, 0, 1}}};
                ImageAttributes attr;
                attr.SetColorMatrix(&cm);
                if (auto mesh = meshFor(s)) {
                    drawWeighted(g, sample, entry, *mesh, sheet.bitmap.get(), attr, r.X, r.Y,
                                 scale);
                } else {
                    g.DrawImage(
                        sheet.bitmap.get(),
                        RectF(-s.pivotX, -s.pivotY, float(s.crop.width), float(s.crop.height)),
                        float(s.crop.x), float(s.crop.y), float(s.crop.width), float(s.crop.height),
                        UnitPixel,
                        opacity == 1 && red == 1 && green == 1 && blue == 1 ? nullptr : &attr);
                }
            }
            g.ResetTransform();
        };
        if (!playing && preview == 0) {
            BOOL ok = FALSE;
            auto step = GetDlgItemInt(mainWindow, OnionStep, &ok, FALSE);
            int distance = ok ? static_cast<int>(std::clamp(step, 1u, 100u)) : 1;
            if (IsDlgButtonChecked(mainWindow, OnionPrev) == BST_CHECKED &&
                frameIndex >= distance) {
                renderFrame(previewFrame(frameIndex - distance), 0.30f, 1.0f, 0.45f, 0.48f, false);
            }
            if (IsDlgButtonChecked(mainWindow, OnionNext) == BST_CHECKED &&
                frameIndex + distance < static_cast<int>(model.frames.size())) {
                renderFrame(previewFrame(frameIndex + distance), 0.30f, 0.42f, 0.9f, 1.0f, false);
            }
        }
        if (preview != 2) {
            renderFrame(frame, 1.0f, 1.0f, 1.0f, 1.0f, !playing && preview == 0);
        }
        if (preview != 1) {
            SolidBrush joint(Color(255, 80, 216, 240)), selected(Color(255, 248, 190, 80));
            for (const auto& [tip, keys] : ikTracks) {
                if (auto p = sampledFoot(keys, frameIndex)) {
                    float x = r.X + p->x * scale, y = r.Y + p->y * scale;
                    if (tip < world.size()) {
                        g.DrawLine(&yellow, x, y, r.X + world[tip].x * scale,
                                   r.Y + world[tip].y * scale);
                    }
                }
            }
            for (std::size_t i = 0; i < world.size(); ++i) {
                const float x = r.X + world[i].x * scale, y = r.Y + world[i].y * scale;
                const auto p = model.bones[i].parent;
                if (p != mag::noBone) {
                    g.DrawLine(&cyan, r.X + world[p].x * scale, r.Y + world[p].y * scale, x, y);
                }
                if (p == mag::noBone ||
                    std::hypot(x - (r.X + world[p].x * scale), y - (r.Y + world[p].y * scale)) >
                        5 ||
                    i == static_cast<std::size_t>(boneIndex)) {
                    g.FillEllipse(i == static_cast<std::size_t>(boneIndex) ? &selected : &joint,
                                  x - 5, y - 5, 10.0f, 10.0f);
                }
            }
            for (const auto& [tip, keys] : ikTracks) {
                if (auto p = sampledFoot(keys, frameIndex)) {
                    float x = r.X + p->x * scale, y = r.Y + p->y * scale;
                    SolidBrush pin(Color(255, 244, 180, 83));
                    Pen outline(Color(255, 40, 32, 22), 1.5f);
                    g.FillRectangle(&pin, x - 7, y - 7, 14.0f, 14.0f);
                    g.DrawRectangle(&outline, x - 7, y - 7, 14.0f, 14.0f);
                    g.DrawLine(&outline, x - 4, y, x + 4, y);
                    g.DrawLine(&outline, x, y - 4, x, y + 4);
                }
            }
        }
        if (preview == 0) {
            drawMeshOverlay(g, frame, r, scale);
        }
        g.Restore(state);
        if (auto box = transformBox(frame, r)) {
            drawTransformBox(g, *box);
        }
        g.Restore(rigState);
        if (model.sprites.empty() && model.bones.empty()) {
            emptyHint(rigView, L"Start your monster",
                      L"Import a sheet, crop a sprite, then build a rig.");
        }
    }
    Pen divider(Color(255, 48, 56, 68));
    g.DrawLine(&divider, 0.0f, 78.0f, float(inspectorPane.right + 10), 78.0f);
    g.DrawLine(&divider, float(inspectorPane.left - 4), 84.0f, float(inspectorPane.left - 4),
               float(inspectorPane.bottom));
    if (inspectorPage == 1 && graphView.bottom > graphView.top && needs(graphView)) {
        drawGraph(g);
    }
    if (waveView.bottom > waveView.top && needs(waveView)) {
        drawWave(g);
    }
    SolidBrush bar(Color(255, 83, 96, 112));
    g.FillRectangle(&bar, RectF(float(splitter.left), float(splitter.top),
                                float(splitter.right - splitter.left),
                                float(splitter.bottom - splitter.top)));
    g.FillRectangle(&bar, RectF(float(timelineDivider.left), float(timelineDivider.top),
                                float(timelineDivider.right - timelineDivider.left),
                                float(timelineDivider.bottom - timelineDivider.top)));
}
void layout(int w, int h) {
    if (w < 700 || h < 440 || !GetDlgItem(mainWindow, PanelPose)) {
        return;
    }
    if (layoutBusy) {
        return;
    }
    layoutBusy = true;
    struct Guard {
        ~Guard() {
            layoutBusy = false;
        }
    } guard;
    bool visible[SquashSlider - NewFile + 1]{};
    bool inspectorContent = false;
    int contentTop = 0, contentBottom = h - 36;
    auto p = [&](int id, int x, int y, int width, int height = 27) {
        auto child = GetDlgItem(mainWindow, id);
        if (!child) {
            return;
        }
        if (inspectorContent &&
            (y < contentTop || y + (height > 100 ? 28 : height) > contentBottom)) {
            return;
        }
        if (id >= NewFile && id <= SquashSlider) {
            visible[id - NewFile] = true;
        }
        RECT old{};
        GetWindowRect(child, &old);
        MapWindowPoints(nullptr, mainWindow, reinterpret_cast<POINT*>(&old), 2);
        // Avoid moving and invalidating unchanged child controls on every edit.
        if (!(GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE) || old.left != x || old.top != y ||
            old.right - old.left != std::max(1, width) ||
            old.bottom - old.top != std::max(1, height)) {
            SetWindowPos(child, nullptr, x, y, std::max(1, width), std::max(1, height),
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
    };
    constexpr int margin = 10, top = 84;
    int side = std::clamp(w / 5, 282, 338), right = w - side - 8;
    int timeline = std::clamp(timelineHeight, 145, std::max(145, h - top - 265));
    if (!dopeMode) {
        timeline = wave.peaks.empty() ? 105 : 139;
    }
    int bottom = h - timeline - 32;
    int workspace = right - margin - 8;
    int browser = std::clamp(int(workspace * splitRatio), 205, std::max(205, workspace - 330));
    int bx = dockMode == 1 ? right - browser - 8 : margin;
    int rx = dockMode == 1 ? margin : bx + browser + 8;
    int rw = workspace - browser - 8;
    if (dockMode == 2) {
        browser = 205;
        bx = margin;
        rx = bx + browser + 8;
        rw = workspace - browser - 8;
    }
    int sceneReserve = scenePage == 1 ? 200 : 103;
    int sheetHeight = showSheet ? std::clamp((bottom - top) * 52 / 100, 85,
                                             std::max(85, bottom - top - sceneReserve))
                                : 0;
    scenePane = {bx, top - 4, bx + browser, bottom};
    inspectorPane = {right, top - 4, w - margin, h - 32};
    timelinePane = {margin, bottom + 7, right - 8, h - 32};
    atlasView = showSheet ? RECT{bx, top + 24, bx + browser, top + 24 + sheetHeight} : RECT{};
    rigView = {rx, top + 24, rx + rw, bottom};
    splitter = dockMode == 1 ? RECT{bx - 6, top, bx - 2, bottom}
                             : RECT{bx + browser + 2, top, bx + browser + 6, bottom};
    timelineDivider = {margin, bottom + 1, right - 8, bottom + 5};
    // Single primary toolbar, with a compact clip/view strip below.
    int x = margin;
    auto tool = [&](int id, int width) {
        p(id, x, 8, width, 30);
        x += width + 5;
    };
    tool(NewFile, 58);
    tool(ImportBin, 78);
    tool(ExportBin, 82);
    x += 6;
    tool(ImportSheet, 88);
    tool(CropTool, 62);
    tool(BoneTool, 76);
    tool(PlaceTool, 70);
    tool(IKTool, 68);
    x += 6;
    tool(Undo, 56);
    tool(Redo, 56);
    tool(ResetZoom, 72);
    tool(ShowSheet, 82);
    p(ToolLabel, margin, 46, 40, 24);
    p(ClipSelect, 54, 44, 172, 240);
    p(GizmoMode, 240, 44, 102, 160);
    p(SelectionFilter, 350, 44, 115, 130);
    p(PreviewMode, 473, 44, 132, 130);
    p(SpeedSelect, 613, 44, 77, 150);
    p(CanvasLabel, 704, 46, 51, 24);
    p(CanvasW, 760, 44, 66, 27);
    p(CanvasH, 832, 44, 66, 27);
    p(ApplyStage, 904, 44, 91, 27);
    p(RigTitle, rx, top - 1, rw, 24);
    p(AtlasTitle, bx, top - 1, browser, 24);
    set(AtlasTitle, showSheet ? L"SPRITE SHEET" : L"SCENE");
    set(RigTitle, boneMode       ? L"CANVAS / Add joints; click joint to choose parent"
                  : ikMode       ? L"CANVAS / Place IK target"
                  : rigOffsets() ? L"RIG OFFSETS / Adjust joints and artwork"
                                 : L"POSE / Drag limb to rotate; root to move");
    set(ShowSheet, showSheet ? L"Hide sheet" : L"Show sheet");
    int sy = top + 26 + sheetHeight + (showSheet ? 8 : 0), bw = (browser - 8) / 3;
    p(SceneTextures, bx, sy, bw, 26);
    p(SceneSprites, bx + bw + 4, sy, bw, 26);
    p(SceneBones, bx + 2 * bw + 8, sy, browser - 2 * bw - 8, 26);
    int ly = sy + 32, foot = scenePage == 1 ? 94 : 32;
    int lh = std::max(24, bottom - ly - foot);
    p(scenePage == 0 ? AtlasList : scenePage == 1 ? SpriteList : BoneList, bx, ly, browser, lh);
    if (scenePage == 0) {
        p(RelinkAtlas, bx, bottom - 27, (browser - 4) / 2, 27);
        p(RefreshAssets, bx + (browser - 4) / 2 + 4, bottom - 27, browser - (browser - 4) / 2 - 4,
          27);
    } else if (scenePage == 1) {
        int half = (browser - 4) / 2;
        p(LayerFront, bx, bottom - 89, half, 27);
        p(LayerBottom, bx + half + 4, bottom - 89, browser - half - 4, 27);
        p(LayerForward, bx, bottom - 58, half, 27);
        p(LayerBack, bx + half + 4, bottom - 58, browser - half - 4, 27);
        p(SceneDuplicate, bx, bottom - 27, browser, 27);
    } else {
        p(BoneParentSelect, bx, bottom - 27, browser, 220);
    }
    // Inspector pages. The scene lists remain available on the other side.
    int ix = right + 8, iw = side - 34, half = (iw - 6) / 2, third = (iw - 8) / 3;
    p(PanelTitle, ix, top - 2, iw, 24);
    const int tabs[] = {PanelPose, PanelCurve, PanelRig, PanelMesh, PanelClip, PanelSetup};
    for (int i = 0; i < 6; ++i) {
        p(tabs[i], ix + (i % 3) * (third + 4), top + 25 + (i / 3) * 29,
          i % 3 == 2 ? iw - 2 * (third + 4) : third, 25);
    }
    contentTop = top + 91;
    int y = contentTop - inspectorOffset;
    inspectorContent = true;
    auto lab = [&](int id, int height = 20) {
        p(id, ix, y, iw, height);
        y += height + 4;
    };
    auto one = [&](int id, int height = 28) {
        p(id, ix, y, iw, height);
        y += height + 7;
    };
    auto pair = [&](int a, int b, int height = 28) {
        p(a, ix, y, half, height);
        p(b, ix + half + 6, y, iw - half - 6, height);
        y += height + 7;
    };
    auto combo = [&](int id) {
        p(id, ix, y, iw, 180);
        y += 34;
    };
    auto twoFields = [&](int a, int b, int la, int lb) {
        p(la, ix, y, half, 19);
        p(lb, ix + half + 6, y, iw - half - 6, 19);
        y += 20;
        pair(a, b);
    };
    graphView = {};
    switch (inspectorPage) {
    case 0: // Pose
        poseLayoutBone = renameBone;
        lab(InspectorLabel, 30);
        p(NameField, ix, y, iw - 78, 27);
        p(Rename, ix + iw - 72, y, 72, 27);
        y += 34;
        twoFields(PosX, PosY, PosXLabel, PosYLabel);
        twoFields(Angle, Opacity, AngleLabel, OpacityLabel);
        twoFields(ScaleX, ScaleY, ScaleXLabel, ScaleYLabel);
        pair(SetKey, DeleteKey);
        lab(SquashLabel);
        one(SquashSlider);
        if (!renameBone) {
            pair(FlipHorizontal, FlipVertical);
            lab(QuickBindLabel);
            p(QuickBind, ix, y, iw - 81, 320);
            p(UnbindSprite, ix + iw - 75, y, 75, 27);
            y += 34;
            pair(HideKey, DuplicateSprite);
            lab(PivotLabel);
            pair(PivotX, PivotY);
            one(ApplyPivot);
            pair(Recrop, TrimExisting);
        } else {
            lab(QuickBindLabel, 40);
            one(ConnectRoots);
            one(PinFoot);
        }
        one(DeleteObjectTool);
        break;
    case 1: // Easing
        lab(CurveLabel);
        combo(CurveType);
        // Only the smooth spline is exposed; old curve fields remain for format compatibility.
        pair(SmoothTrack, SmoothClip);
        combo(SmoothChannel);
        if (y >= contentTop && y + 170 <= contentBottom) {
            graphView = {ix, y, ix + iw, y + 170};
        }
        y += 179;
        lab(RangeLabel);
        pair(RangeFirst, RangeLast);
        pair(CopyRange, SwapSprite);
        break;
    case 2: // Rig
        lab(BindingLabel, 42);
        one(Attach);
        lab(FollowLabel, 35);
        combo(FollowAxis);
        pair(FollowBind, FollowClear);
        lab(ParentLabel);
        pair(ParentField, ReparentTool);
        one(ConnectRoots);
        pair(LinkRig, SyncRig);
        lab(FootHint, 38);
        one(PinFoot);
        pair(IKFlip, IKRelease);
        lab(LimitLabel);
        pair(RotationMin, RotationMax);
        one(LimitApply);
        lab(ExpressionSection);
        combo(GroupSelect);
        one(GroupApply);
        one(DeleteObjectTool);
        break;
    case 3: // Mesh
        lab(MeshBonesLabel);
        pair(MeshFirst, MeshSecond);
        combo(MeshAxis);
        lab(RigidSplitLabel);
        one(RigidSplit);
        pair(MeshBind, MeshClear);
        combo(MeshEdit);
        lab(MeshWeightLabel);
        one(MeshWeight);
        one(MeshReset);
        break;
    case 4: // Clip
        lab(ClipSettingsTitle);
        one(ClipName);
        pair(RenameClip, NewClip);
        pair(DuplicateClip, RemoveClip);
        one(ImportClips);
        pair(MirrorClip, Retarget);
        one(Loop);
        pair(ExportPNG, ExportGIF);
        break;
    case 5: // Setup
        lab(AssetSection);
        combo(RecentSelect);
        one(OpenRecent);
        lab(AudioSection);
        pair(AudioImport, AudioClear);
        lab(AudioLabel);
        p(TempoLabel, ix, y, 36, 27);
        p(Tempo, ix + 39, y, 70, 27);
        p(ApplyTempo, ix + 115, y, iw - 115, 27);
        y += 34;
        one(BeatSnap);
        lab(ViewSection);
        combo(DockSelect);
        pair(DarkTheme, ShortcutSettings);
        one(Recover);
        break;
    }
    inspectorContent = false;
    inspectorMax = std::max(0, y + inspectorOffset - contentBottom);
    if (inspectorOffset > inspectorMax) {
        inspectorOffset = inspectorMax;
        layoutBusy = false;
        layout(w, h);
        return;
    }
    if (inspectorMax > 0) {
        p(InspectorScroll, w - 23, contentTop, 13, contentBottom - contentTop);
        SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS};
        info.nMin = 0;
        info.nMax = inspectorMax + contentBottom - contentTop - 1;
        info.nPage = contentBottom - contentTop;
        info.nPos = inspectorOffset;
        SetScrollInfo(GetDlgItem(mainWindow, InspectorScroll), SB_CTL, &info, TRUE);
    }
    // Playback / timeline: dope sheet is always at the bottom, independently of sheet docking.
    int tx = margin, ty = bottom + 9;
    auto t = [&](int id, int width) {
        p(id, tx, ty, width, 28);
        tx += width + 4;
    };
    t(Play, 64);
    t(Stop, 46);
    t(PrevKey, 58);
    t(NextKey, 58);
    t(DopeToggle, 72);
    t(TimelineFit, 58);
    int settingsX = tx + 8;
    p(FramesLabel, settingsX, ty + 3, 45, 24);
    p(FrameCount, settingsX + 47, ty, 59, 28);
    p(FPSLabel, settingsX + 113, ty + 3, 30, 24);
    p(FPS, settingsX + 145, ty, 43, 28);
    p(Apply, settingsX + 194, ty, 58, 28);
    p(ExtendTimeline, settingsX + 258, ty, 67, 28);
    int line = ty + 34;
    p(CopyKey, margin, line, 65, 24);
    p(CopyTrack, margin + 69, line, 77, 24);
    p(PasteKeys, margin + 150, line, 56, 24);
    p(DopeCopy, margin + 214, line, 81, 24);
    p(DopePaste, margin + 299, line, 79, 24);
    p(OnionPrev, margin + 385, line, 78, 24);
    p(OnionNext, margin + 465, line, 77, 24);
    p(OnionLabel, margin + 546, line + 2, 31, 20);
    p(OnionStep, margin + 580, line, 42, 24);
    p(FrameLabel, right - 147, line, 137, 24);
    int content = line + 29;
    int tail = h - 36;
    waveView = {};
    if (!wave.peaks.empty()) {
        waveView = {margin, tail - 29, right - 8, tail};
        tail -= 33;
    }
    dopeView = {};
    if (dopeMode) {
        p(Timeline, margin + 122, content, right - margin - 130, 22);
        dopeView = {margin, content + 23, right - 8, std::max(content + 49, tail - 18)};
        p(TimelineScroll, margin + 122, dopeView.bottom, right - margin - 130, 17);
        syncTimelineScroll();
    } else {
        p(Timeline, margin, content, right - margin - 8, 28);
    }
    set(DopeToggle, dopeMode ? L"Hide tracks" : L"Show tracks");
    p(Status, margin, h - 27, w - 20, 24);
    for (int id = NewFile; id <= SquashSlider; ++id) {
        if (!visible[id - NewFile]) {
            auto child = GetDlgItem(mainWindow, id);
            if (child && (GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE)) {
                ShowWindow(child, SW_HIDE);
            }
        }
    }
    InvalidateRect(mainWindow, nullptr, FALSE);
    refreshTabPaint();
}
void autoSave() {
    if (!dirty || playing || footDrag >= 0 || dragTarget || dragging || dopeDrag || graphHandle ||
        meshDrag >= 0 || recoveryPath.empty()) {
        return;
    }
    try {
        auto p = savedProject();
        mag::syncSharedRig(p, p.active);
        auto bytes = mag::encodeProject(p, true);
        if (bytes == lastRecovery) {
            return;
        }
        auto temp = recoveryPath;
        temp += L".tmp";
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(bytes.data()),
                   static_cast<std::streamsize>(bytes.size()));
        file.close();
        if (!file || !MoveFileExW(temp.c_str(), recoveryPath.c_str(),
                                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw std::runtime_error("Recovery write failed.");
        }
        lastRecovery = std::move(bytes);
        status(L"Recovery snapshot saved (audio excluded).");
    } catch (...) {
        status(L"Autosave failed; export a BIN to save your work.");
    }
}
void recoverProject() {
    if (recoveryPath.empty() || !fs::exists(recoveryPath)) {
        status(L"No recovery snapshot exists.");
        return;
    }
    if (!discard()) {
        return;
    }
    auto p = mag::importProject(recoveryPath);
    clearHistory();
    localTextures.clear();
    sheets.clear();
    projectDirectory.clear();
    project = std::move(p);
    activateClip(project.active);
    dirty = true;
    status(L"Recovered unsaved animation project. Export to save.");
}
void setupMenus() {
    HMENU menu = CreateMenu();
    auto section = [&](const wchar_t* title,
                       std::initializer_list<std::pair<int, const wchar_t*>> items) {
        auto popup = CreatePopupMenu();
        for (auto [id, name] : items) {
            if (id) {
                AppendMenuW(popup, MF_STRING, id, name);
            } else {
                AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
            }
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(popup), title);
    };
    section(L"&File", {{NewFile, L"&New project"},
                       {ImportBin, L"&Open BIN..."},
                       {ExportBin, L"&Export BIN..."},
                       {0, L""},
                       {ImportSheet, L"Import &PNG..."},
                       {ImportClips, L"Add BIN clips..."},
                       {AudioImport, L"Import reference WAV..."},
                       {0, L""},
                       {ExportPNG, L"Export PNG sequence..."},
                       {ExportGIF, L"Export animated GIF..."},
                       {Recover, L"Recover project"}});
    section(L"&Edit", {{Undo, L"Undo"},
                       {Redo, L"Redo"},
                       {0, L""},
                       {CopyKey, L"Copy key"},
                       {CopyTrack, L"Copy track"},
                       {PasteKeys, L"Paste keys"},
                       {DuplicateSprite, L"Duplicate sprite"},
                       {FlipHorizontal, L"Flip sprite horizontally"},
                       {FlipVertical, L"Flip sprite vertically"},
                       {LayerForward, L"Bring forward\tCtrl+Up"},
                       {LayerBack, L"Send backward\tCtrl+Down"},
                       {LayerFront, L"Bring to front"},
                       {LayerBottom, L"Send to back"},
                       {DeleteObjectTool, L"Delete object"},
                       {0, L""},
                       {DopeCopy, L"Copy timeline selection"},
                       {DopePaste, L"Paste timeline selection"},
                       {ShortcutSettings, L"Keyboard shortcuts..."}});
    section(L"&Animation", {{Play, L"Play / pause"},
                            {ExtendTimeline, L"Add one second"},
                            {Apply, L"Apply timeline settings"},
                            {PlaceTool, L"Pose tool"},
                            {Stop, L"Stop"},
                            {PrevFrame, L"Previous frame"},
                            {NextFrame, L"Next frame"},
                            {SetKey, L"Set key"},
                            {DeleteKey, L"Delete key\tShift+Del"},
                            {CleanBakedKeys, L"Clean redundant keyframes"},
                            {0, L""},
                            {NewClip, L"New clip"},
                            {DuplicateClip, L"Clone clip"},
                            {MirrorClip, L"Mirror clip"},
                            {Retarget, L"Retarget animation..."}});
    section(L"&Assets", {{ImportSheet, L"Import PNG from any folder..."},
                         {RelinkAtlas, L"Relink selected texture..."},
                         {RefreshAssets, L"Reload textures"}});
    section(L"&View", {{ApplyStage, L"Apply stage size"},
                       {ResetZoom, L"Fit views"},
                       {TimelineFit, L"Fit time"},
                       {DopeToggle, L"Toggle dope sheet"},
                       {ShowSheet, L"Toggle sprite sheet"},
                       {PanelPose, L"Pose inspector"},
                       {PanelCurve, L"Easing inspector"},
                       {PanelRig, L"Rig inspector"},
                       {PanelMesh, L"Mesh inspector"},
                       {PanelClip, L"Clip settings"},
                       {PanelSetup, L"Setup & audio"},
                       {DarkTheme, L"Toggle dark theme"}});
    section(L"&Help", {{HelpUsage, L"Quick guide"},
                       {CheckUpdates, L"Check for updates"},
                       {AboutApp, L"About MonsterAnimatorG"}});
    SetMenu(mainWindow, menu);
}
void setupTooltips() {
    tooltipWindow = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
                                    WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT,
                                    CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, mainWindow,
                                    nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!tooltipWindow) {
        return;
    }
    SendMessageW(tooltipWindow, TTM_SETMAXTIPWIDTH, 0, 350);
    const std::pair<int, const wchar_t*> tips[] = {
        {ImportBin, L"Open current MAGX BIN projects. Older formats are unsupported."},
        {ExportBin, L"Export one BIN for all clips, including local PNG source filenames. No "
                    L"texture or audio bytes."},
        {ApplyStage,
         L"Apply stage width and height (1-8192 pixels); existing poses stay in place."},
        {ImportSheet, L"Import a PNG from any folder; exported path is gfx/<parent>/<filename>."},
        {RelinkAtlas, L"Select a texture path and locate a replacement with matching dimensions."},
        {CropTool, L"Drag a rectangle on the sprite sheet to create a sprite."},
        {Recrop, L"Replace the selected sprite crop without changing its animation keys."},
        {BoneTool, L"Click the rig viewport to create a joint under the selected parent."},
        {Attach, L"Bind selected sprite to selected bone; choose No parent to unbind."},
        {SpriteList,
         L"Sprites are sorted front to back. Select one and use the layer buttons below."},
        {LayerFront, L"Move selected sprite to the front of all other sprites."},
        {LayerBottom, L"Move selected sprite behind all other sprites."},
        {LayerForward, L"Move sprite one layer forward (Ctrl+Up)."},
        {LayerBack, L"Move sprite one layer backward (Ctrl+Down)."},
        {DeleteObjectTool,
         L"Delete selected sprite or bone. Delete on the timeline removes keys instead."},
        {DeleteKey, L"Delete timeline selection or current animation key (Shift+Delete)."},
        {ExtendTimeline, L"Add one second of frames and move the playhead to the end."},
        {Apply, L"Apply total frames and FPS. Enter also applies these fields."},
        {ConnectRoots, L"Select the main body root. Connect every other root while retaining the "
                       L"current pose. Undoable."},
        {QuickBind,
         L"Select <no bone> to detach, or a bone to attach. Keeps the current world pose."},
        {UnbindSprite,
         L"Detach the selected sprite from its bone without moving its current pose."},
        {PlaceTool, L"Return to normal posing (V or Escape); drag to record a transform key."},
        {BoneParentSelect,
         L"Choose the parent for subsequent new bones. New joints do not change this selection."},
        {FollowBind, L"Select shadow sprite, then body bone. Follows translation only; X-only "
                     L"keeps shadow on ground."},
        {FollowClear, L"Remove translation follow while retaining the current position."},
        {MeshFirst, L"First influencing bone index (1-based)."},
        {MeshSecond, L"Second influencing bone index (1-based)."},
        {MeshBind, L"Bind a two-bone strip at the current reference pose."},
        {MeshEdit, L"Move vertices or paint weights directly in the rig viewport."},
        {MeshWeight, L"Brush target: 0 = first bone; 1 = second bone."},
        {MeshReset, L"Reset geometry and weights to the original gradient."},
        {IKTool, L"Select end joint (two ancestors), then click a world-space target."},
        {PinFoot, L"Pin the selected foot end joint at its current stage position. Drag gold "
                  L"targets to key them."},
        {IKRelease, L"Release persistent IK at this frame."},
        {DopeToggle, L"Drag-select keys. Shift-drag to move; Ctrl-wheel zoom; Shift-wheel pan."},
        {SelectionFilter, L"Choose whether viewport clicks select sprites, bones, or both."},
        {AudioImport, L"Session-only PCM WAV. Audio and path are never saved."},
        {LinkRig, L"Share rig definitions with other linked clips."},
        {SpeedSelect, L"Preview speed; authored FPS is unchanged."},
        {ShortcutSettings, L"Change keyboard shortcuts; settings saved locally."},
        {LimitApply, L"Bake rotation limits into authored keys (not live constraints)."},
        {Recover, L"Open the latest autosaved recovery BIN."},
        {ExportPNG, L"Export current clip as transparent numbered PNG frames."},
        {ExportGIF, L"Export current clip as an animated GIF with limited palette."}};
    for (auto [id, text] : tips) {
        auto control = GetDlgItem(mainWindow, id);
        if (!control) {
            continue;
        }
        TOOLINFOW info{};
        info.cbSize = sizeof(info);
        info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        info.hwnd = mainWindow;
        info.uId = reinterpret_cast<UINT_PTR>(control);
        info.lpszText = const_cast<wchar_t*>(text);
        SendMessageW(tooltipWindow, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
    }
}
INT_PTR CALLBACK shortcutDialog(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    constexpr int action = 10, key = 11, apply = 12, reset = 13;
    auto sync = [&] {
        auto i = SendDlgItemMessageW(w, action, CB_GETCURSEL, 0, 0);
        if (i >= 0 && i < static_cast<LRESULT>(std::size(shortcuts))) {
            SendDlgItemMessageW(w, key, HKM_SETHOTKEY, shortcuts[i].key, 0);
        }
    };
    if (msg == WM_INITDIALOG) {
        SetWindowTextW(w, L"Keyboard shortcuts");
        auto addControl = [&](const wchar_t* cls, const wchar_t* title, DWORD style, int x, int y,
                              int width, int height, int id) {
            auto child =
                CreateWindowExW(0, cls, title, WS_CHILD | WS_VISIBLE | style, x, y, width, height,
                                w, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                GetModuleHandleW(nullptr), nullptr);
            SendMessageW(child, WM_SETFONT,
                         reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
            return child;
        };
        addControl(L"STATIC", L"Choose an action, press a new shortcut, then Apply.", 0, 12, 12,
                   370, 24, 0);
        addControl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 12, 40, 350, 250,
                   action);
        for (const auto& k : shortcuts) {
            SendDlgItemMessageW(w, action, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(k.name));
        }
        SendDlgItemMessageW(w, action, CB_SETCURSEL, 0, 0);
        addControl(HOTKEY_CLASSW, L"", WS_TABSTOP | WS_BORDER, 12, 78, 205, 26, key);
        addControl(L"BUTTON", L"Apply", WS_TABSTOP | BS_PUSHBUTTON, 230, 78, 132, 26, apply);
        addControl(L"STATIC", L"Backspace clears the shortcut. Escape cancels the dialog.", 0, 12,
                   112, 370, 24, 0);
        addControl(L"BUTTON", L"Reset all", WS_TABSTOP | BS_PUSHBUTTON, 12, 145, 110, 28, reset);
        addControl(L"BUTTON", L"Close", WS_TABSTOP | BS_DEFPUSHBUTTON, 252, 145, 110, 28, IDCANCEL);
        sync();
        return TRUE;
    }
    if (msg == WM_COMMAND) {
        if (LOWORD(wp) == action && HIWORD(wp) == CBN_SELCHANGE) {
            sync();
            return TRUE;
        }
        if (LOWORD(wp) == apply) {
            auto i = SendDlgItemMessageW(w, action, CB_GETCURSEL, 0, 0);
            WORD value =
                static_cast<WORD>(SendDlgItemMessageW(w, key, HKM_GETHOTKEY, 0, 0)) & 0x07ff;
            if (i < 0 || i >= static_cast<LRESULT>(std::size(shortcuts))) {
                return TRUE;
            }
            if (LOBYTE(value) == VK_ESCAPE) {
                MessageBoxW(w, L"Escape is reserved for cancelling gestures.", L"Shortcut", MB_OK);
                return TRUE;
            }
            for (std::size_t j = 0; j < std::size(shortcuts); ++j) {
                if (j != static_cast<std::size_t>(i) && value && shortcuts[j].key == value) {
                    MessageBoxW(w, L"That shortcut is already assigned.", L"Shortcut",
                                MB_OK | MB_ICONWARNING);
                    return TRUE;
                }
            }
            shortcuts[i].key = value;
            savePreferences();
            sync();
            return TRUE;
        }
        if (LOWORD(wp) == reset) {
            for (auto& k : shortcuts) {
                k.key = k.initial;
            }
            savePreferences();
            sync();
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) {
            EndDialog(w, 0);
            return TRUE;
        }
    }
    if (msg == WM_CLOSE) {
        EndDialog(w, 0);
        return TRUE;
    }
    return FALSE;
}
void configureShortcuts() {
    // A zero-control dialog template; create native controls at initialization.
    struct alignas(4) Template {
        DLGTEMPLATE dialog;
        WORD menu = 0, windowClass = 0, title = 0;
    } t{};
    t.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    t.dialog.cdit = 0;
    t.dialog.x = 20;
    t.dialog.y = 20;
    t.dialog.cx = 220;
    t.dialog.cy = 110;
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &t.dialog, mainWindow, shortcutDialog, 0);
}
void createUI() {
    button(NewFile, L"New");
    for (auto [id, title] : {std::pair{SceneTextures, L"Textures"},
                             std::pair{SceneSprites, L"Sprites"}, std::pair{SceneBones, L"Bones"},
                             std::pair{PanelPose, L"Pose"}, std::pair{PanelCurve, L"Easing"},
                             std::pair{PanelRig, L"Rig"}, std::pair{PanelMesh, L"Mesh"},
                             std::pair{PanelClip, L"Clip"}, std::pair{PanelSetup, L"Setup"}}) {
        button(id, title);
    }
    add(InspectorScroll, L"SCROLLBAR", L"", SBS_VERT);
    label(PanelTitle, L"INSPECTOR");
    label(ToolLabel, L"Clip");
    label(SceneTitle, L"SCENE");
    button(ShowSheet, L"Hide sheet");
    label(MeshBonesLabel, L"Influencing bones (1-based)");
    label(RangeLabel, L"Key range / swap sprite index");
    label(ParentLabel, L"Parent bone (0 = root)");
    label(ClipSettingsTitle, L"CLIP SETTINGS");
    label(AudioSection, L"REFERENCE AUDIO");
    label(AssetSection, L"RECENT PROJECTS");
    label(ViewSection, L"WORKSPACE");
    label(ExpressionSection, L"EXPRESSION GROUP");
    for (int id : {PanelTitle, SceneTitle, ClipSettingsTitle, AudioSection, AssetSection,
                   ViewSection, ExpressionSection}) {
        SendDlgItemMessageW(mainWindow, id, WM_SETFONT, reinterpret_cast<WPARAM>(headingFont),
                            TRUE);
    }
    button(ImportBin, L"Open BIN");
    button(ExportBin, L"Save BIN");
    button(ImportSheet, L"Import PNG");
    button(CropTool, L"Crop");
    button(BoneTool, L"Add bone");
    button(PlaceTool, L"Pose (V)");
    button(Undo, L"Undo");
    button(Redo, L"Redo");
    button(ResetZoom, L"Fit views");
    label(ClipLabel, L"Animation workspace");
    add(ClipSelect, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL);
    edit(ClipName, L"idle");
    button(NewClip, L"New clip");
    button(DuplicateClip, L"Clone clip");
    button(RenameClip, L"Rename");
    button(RemoveClip, L"Delete clip");
    button(ImportClips, L"Add BIN clips");
    button(AudioImport, L"Import WAV");
    button(AudioClear, L"Clear WAV");
    label(AudioLabel, L"No WAV");
    label(TempoLabel, L"BPM");
    edit(Tempo, L"120");
    button(ApplyTempo, L"Set BPM");
    add(BeatSnap, L"BUTTON", L"Snap beats", WS_TABSTOP | BS_AUTOCHECKBOX);
    button(IKTool, L"IK target");
    add(IKFlip, L"BUTTON", L"Flip bend", WS_TABSTOP | BS_AUTOCHECKBOX);
    edit(RangeFirst, L"1", true);
    edit(RangeLast, L"1", true);
    button(CopyRange, L"Copy range");
    button(SwapSprite, L"Swap to #");
    button(DeleteObjectTool, L"Delete object");
    button(ReparentTool, L"Reparent");
    button(ConnectRoots, L"Connect other roots");
    edit(ParentField, L"0", true);
    add(PreviewMode, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    for (auto n : {L"Edit view", L"Clean preview", L"Skeleton only"}) {
        SendDlgItemMessageW(mainWindow, PreviewMode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(n));
    }
    SendDlgItemMessageW(mainWindow, PreviewMode, CB_SETCURSEL, 0, 0);
    button(TimelineFit, L"Fit time");
    button(Recover, L"Recover");
    edit(MeshFirst, L"1", true);
    edit(MeshSecond, L"2", true);
    add(MeshAxis, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    for (auto n : {L"Smooth vertical", L"Smooth horizontal", L"Rigid vertical (knee)",
                   L"Rigid horizontal (elbow)"}) {
        SendDlgItemMessageW(mainWindow, MeshAxis, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(n));
    }
    SendDlgItemMessageW(mainWindow, MeshAxis, CB_SETCURSEL, 2, 0);
    label(RigidSplitLabel, L"Rigid split (auto or 0.01-0.99)");
    edit(RigidSplit, L"auto");
    button(MeshBind, L"Bind bend");
    button(MeshClear, L"Clear mesh");
    add(MeshEdit, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    for (auto n : {L"Mesh editing off", L"Move vertices", L"Paint weights"}) {
        SendDlgItemMessageW(mainWindow, MeshEdit, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(n));
    }
    SendDlgItemMessageW(mainWindow, MeshEdit, CB_SETCURSEL, 0, 0);
    label(MeshWeightLabel, L"Bone 2 weight");
    edit(MeshWeight, L"0.5");
    button(MeshReset, L"Reset mesh");
    add(SelectionFilter, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    for (auto n : {L"Select all", L"Sprites only", L"Bones only"}) {
        SendDlgItemMessageW(mainWindow, SelectionFilter, CB_ADDSTRING, 0,
                            reinterpret_cast<LPARAM>(n));
    }
    SendDlgItemMessageW(mainWindow, SelectionFilter, CB_SETCURSEL, 0, 0);
    button(RelinkAtlas, L"Relink texture");
    button(RefreshAssets, L"Reload textures");
    button(ShortcutSettings, L"Shortcuts");
    button(MirrorClip, L"Mirror clip");
    button(Retarget, L"Retarget BIN");
    button(ExportPNG, L"PNG sequence");
    button(ExportGIF, L"Export GIF");
    add(RecentSelect, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL);
    button(OpenRecent, L"Open recent");
    refreshRecent();
    button(Recrop, L"Re-crop");
    button(TrimExisting, L"Trim crop");
    label(LimitLabel, L"Rotation limits (deg)");
    edit(RotationMin, L"-90");
    edit(RotationMax, L"90");
    button(LimitApply, L"Bake limits");
    label(SpeedLabel, L"Speed");
    add(SpeedSelect, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    for (auto n : {L"0.25x", L"0.5x", L"1x", L"1.5x", L"2x"}) {
        SendDlgItemMessageW(mainWindow, SpeedSelect, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(n));
    }
    SendDlgItemMessageW(mainWindow, SpeedSelect, CB_SETCURSEL, 2, 0);
    add(DockSelect, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    for (auto n : {L"Browser left", L"Browser right", L"Canvas focus"}) {
        SendDlgItemMessageW(mainWindow, DockSelect, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(n));
    }
    SendDlgItemMessageW(mainWindow, DockSelect, CB_SETCURSEL, 0, 0);
    add(DarkTheme, L"BUTTON", L"Dark theme", WS_TABSTOP | BS_AUTOCHECKBOX);
    CheckDlgButton(mainWindow, DarkTheme, darkTheme ? BST_CHECKED : BST_UNCHECKED);
    SendDlgItemMessageW(mainWindow, DockSelect, CB_SETCURSEL, dockMode, 0);
    add(LinkRig, L"BUTTON", L"Link rig", WS_TABSTOP | BS_AUTOCHECKBOX);
    button(SyncRig, L"Sync rig");
    button(IKRelease, L"Release IK");
    button(PinFoot, L"Pin foot / IK");
    label(FootHint, L"Drag gold foot target");
    button(DopeToggle, dopeMode ? (dockMode == 2 ? L"Hide dope" : L"Sprite sheet") : L"Dope sheet");
    button(DopeCopy, L"Copy range");
    button(DopePaste, L"Paste range");
    add(TimelineScroll, L"SCROLLBAR", L"", SBS_HORZ);
    label(SquashLabel, L"Global squash / stretch (80-125%)");
    add(SquashSlider, TRACKBAR_CLASSW, L"", WS_TABSTOP | TBS_HORZ | TBS_NOTICKS);
    SendDlgItemMessageW(mainWindow, SquashSlider, TBM_SETRANGE, TRUE, MAKELPARAM(80, 125));
    SendDlgItemMessageW(mainWindow, SquashSlider, TBM_SETPOS, TRUE, 100);
    add(GizmoMode, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    for (auto n : {L"Pose", L"Rotate", L"Scale", L"Rig offsets"}) {
        SendDlgItemMessageW(mainWindow, GizmoMode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(n));
    }
    SendDlgItemMessageW(mainWindow, GizmoMode, CB_SETCURSEL, 0, 0);
    add(GroupSelect, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL);
    button(GroupApply, L"Set expression");
    label(RootLabel, L"Asset root");
    label(AtlasTitle, L"SPRITE SHEET / DRAG TO CROP");
    label(RigTitle, L"RIG / CLICK TO PLACE BONE");
    label(AtlasLabel, L"Texture paths");
    list(AtlasList);
    label(SpriteLabel, L"Sprites (back to front)");
    list(SpriteList);
    label(BoneLabel, L"Bone hierarchy");
    list(BoneList);
    add(BoneParentSelect, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    add(FollowAxis, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    for (auto title : {L"Follow X only (ground shadow)", L"Follow X and Y"}) {
        SendDlgItemMessageW(mainWindow, FollowAxis, CB_ADDSTRING, 0,
                            reinterpret_cast<LPARAM>(title));
    }
    SendDlgItemMessageW(mainWindow, FollowAxis, CB_SETCURSEL, 0, 0);
    label(QuickBindLabel, L"Attach to bone");
    add(QuickBind, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    button(UnbindSprite, L"Unbind");
    label(FollowLabel, L"Translation-only follow");
    button(FollowBind, L"Follow bone");
    button(FollowClear, L"Clear follow");
    label(NameLabel, L"Selected name");
    edit(NameField, L"");
    button(Rename, L"Rename");
    button(Attach, L"Bind / unbind");
    label(BindingLabel, L"");
    label(TimelineLabel, L"TIMELINE");
    label(FrameLabel, L"Frame 1 / 1");
    add(Timeline, TRACKBAR_CLASSW, L"", WS_TABSTOP | TBS_HORZ);
    label(FramesLabel, L"Frames");
    edit(FrameCount, L"1", true);
    label(FPSLabel, L"FPS");
    edit(FPS, L"24", true);
    label(CanvasLabel, L"Stage");
    button(ApplyStage, L"Set size");
    edit(CanvasW, L"512", true);
    edit(CanvasH, L"512", true);
    add(Loop, L"BUTTON", L"Loop", WS_TABSTOP | BS_AUTOCHECKBOX);
    button(Apply, L"Apply");
    button(ExtendTimeline, L"+1 sec");
    button(Play, L"Play (K)");
    button(Stop, L"Stop");
    button(PrevKey, L"Prev key");
    button(NextKey, L"Next key");
    button(SetKey, L"Set key");
    button(DeleteKey, L"Delete key");
    button(HideKey, L"Hide sprite");
    button(CopyKey, L"Copy key");
    button(CopyTrack, L"Copy track");
    button(PasteKeys, L"Paste");
    button(DuplicateSprite, L"Duplicate sprite");
    button(SceneDuplicate, L"Duplicate sprite  (Ctrl+D)");
    button(FlipHorizontal, L"Flip horizontal");
    button(FlipVertical, L"Flip vertical");
    button(LayerBack, L"Down");
    button(LayerForward, L"Up");
    button(LayerFront, L"To front");
    button(LayerBottom, L"To back");
    add(OnionPrev, L"BUTTON", L"Onion -", WS_TABSTOP | BS_AUTOCHECKBOX);
    add(OnionNext, L"BUTTON", L"Onion +", WS_TABSTOP | BS_AUTOCHECKBOX);
    label(OnionLabel, L"Step");
    edit(OnionStep, L"1", true);
    label(InspectorLabel, L"");
    label(PosXLabel, L"X");
    label(PosYLabel, L"Y");
    label(AngleLabel, L"Rotation (deg)");
    label(ScaleXLabel, L"Scale X");
    label(ScaleYLabel, L"Scale Y");
    label(OpacityLabel, L"Opacity (0-1)");
    edit(PosX, L"0");
    edit(PosY, L"0");
    edit(Angle, L"0");
    edit(ScaleX, L"1");
    edit(ScaleY, L"1");
    edit(Opacity, L"1");
    label(CurveLabel, L"Interpolation");
    add(CurveType, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL);
    SendDlgItemMessageW(mainWindow, CurveType, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"Bezier (smooth)"));
    label(DirectionLabel, L"Direction");
    add(CurveDir, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    for (auto name : {L"In", L"Out", L"InOut", L"OutIn"}) {
        SendDlgItemMessageW(mainWindow, CurveDir, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
    }
    label(BezierLabel, L"Custom segment handles: X1 / Y1 / X2 / Y2");
    button(SmoothTrack, L"Rebuild track");
    button(SmoothClip, L"Rebuild clip");
    add(SmoothChannel, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    for (auto name : {L"Graph: X position", L"Graph: Y position", L"Graph: Rotation",
                      L"Graph: Scale X", L"Graph: Scale Y", L"Graph: Opacity"}) {
        SendDlgItemMessageW(mainWindow, SmoothChannel, CB_ADDSTRING, 0,
                            reinterpret_cast<LPARAM>(name));
    }
    SendDlgItemMessageW(mainWindow, SmoothChannel, CB_SETCURSEL, 2, 0);
    edit(BezierX1, L"0.25");
    edit(BezierY1, L"0.1");
    edit(BezierX2, L"0.25");
    edit(BezierY2, L"1");
    button(ApplyCurve, L"Apply curve");
    label(PivotLabel, L"Sprite pivot X / Y (pixels)");
    edit(PivotX, L"0");
    edit(PivotY, L"0");
    button(ApplyPivot, L"Apply pivot");
    label(Status, L"");
    reset();
    setupMenus();
    setupTooltips();
}
void launchUpdater(bool manual) {
    wchar_t path[32768]{};
    DWORD n = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    if (!n || n >= std::size(path)) {
        return;
    }
    auto folder = fs::path(path).parent_path();
    auto updater = folder / L"MonsterAnimatorGUpdater.exe";
    auto pending = folder / L"MonsterAnimatorGUpdater.next";
    std::error_code ec;
    if (fs::exists(pending, ec)) {
        MoveFileExW(pending.c_str(), updater.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
    if (!fs::exists(updater, ec)) {
        if (manual) {
            MessageBoxW(mainWindow, L"Updater missing. Extract the complete official ZIP first.",
                        L"MonsterAnimatorG", MB_OK | MB_ICONWARNING);
        }
        return;
    }
    std::wstring cmd = L"\"" + updater.wstring() + L"\" " + std::to_wstring(GetCurrentProcessId()) +
                       (manual ? L" manual" : L" auto");
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(updater.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                       folder.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else if (manual) {
        MessageBoxW(mainWindow, L"Could not start the updater.", L"MonsterAnimatorG",
                    MB_OK | MB_ICONERROR);
    }
}
LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    try {
        switch (msg) {
        case WM_CREATE:
            mainWindow = w;
            createUI();
            DragAcceptFiles(w, TRUE);
            applyTheme();
            return 0;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {1120, 740};
            return 0;
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) {
                layout(LOWORD(lp), HIWORD(lp));
            }
            return 0;
        case WM_ERASEBKGND:
            return 1; // WM_PAINT presents a complete double-buffered frame.
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            if (!darkTheme) {
                break;
            }
            auto dc = reinterpret_cast<HDC>(wp);
            auto input = msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX;
            SetTextColor(dc, uiText(IsWindowEnabled(reinterpret_cast<HWND>(lp)) != FALSE));
            SetBkColor(dc, input ? RGB(37, 42, 51) : uiBackground());
            if (!input) {
                SetBkMode(dc, TRANSPARENT);
            }
            return reinterpret_cast<LRESULT>(input ? darkInput : darkBackground);
        }
        case WM_MEASUREITEM: {
            auto item = reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
            if (item->CtlType == ODT_COMBOBOX || item->CtlType == ODT_LISTBOX) {
                item->itemHeight = 25;
                return TRUE;
            }
            break;
        }
        case WM_DRAWITEM: {
            auto item = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            if (item->CtlType == ODT_BUTTON) {
                wchar_t title[256]{};
                GetWindowTextW(item->hwndItem, title, 256);
                UINT state = item->itemState;
                int id = GetDlgCtrlID(item->hwndItem);
                if (isWorkspaceTab(id)) {
                    state =
                        (state & ~(controlActive | controlPrimary | ODS_SELECTED | ODS_HOTLIGHT)) |
                        controlTab;
                    if (isActiveTab(id)) {
                        state |= controlActive;
                    }
                }
                if (id == ExportBin || id == SetKey || id == Play) {
                    state |= controlPrimary;
                }
                if ((id == BoneTool && boneMode) || (id == IKTool && ikMode) ||
                    (id == PlaceTool && !boneMode && !ikMode &&
                     (inspectorPage != 3 ||
                      SendDlgItemMessageW(w, MeshEdit, CB_GETCURSEL, 0, 0) <= 0))) {
                    state |= controlActive;
                }
                POINT mouse{};
                GetCursorPos(&mouse);
                if (!isWorkspaceTab(id) && WindowFromPoint(mouse) == item->hwndItem) {
                    state |= ODS_HOTLIGHT;
                }
                SelectObject(item->hDC, uiFont);
                paintControl(item->hDC, item->rcItem, title, state);
                return TRUE;
            }
            if (item->CtlType == ODT_LISTBOX) {
                RECT r = item->rcItem;
                bool selected = (item->itemState & ODS_SELECTED) != 0;
                HBRUSH bg = CreateSolidBrush(
                    darkTheme ? (selected ? RGB(35, 93, 104) : RGB(37, 42, 51))
                              : (selected ? RGB(199, 231, 237) : RGB(245, 247, 250)));
                FillRect(item->hDC, &r, bg);
                DeleteObject(bg);
                std::wstring title;
                if (item->itemID != static_cast<UINT>(-1)) {
                    auto n = SendMessageW(item->hwndItem, LB_GETTEXTLEN, item->itemID, 0);
                    if (n >= 0) {
                        title.resize(n + 1);
                        SendMessageW(item->hwndItem, LB_GETTEXT, item->itemID,
                                     reinterpret_cast<LPARAM>(title.data()));
                        title.resize(n);
                    }
                }
                SetBkMode(item->hDC, TRANSPARENT);
                SetTextColor(item->hDC, uiText());
                SelectObject(item->hDC, uiFont);
                r.left += 8;
                r.right -= 5;
                DrawTextW(item->hDC, title.c_str(), -1, &r,
                          DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
                return TRUE;
            }
            if (item->CtlType == ODT_COMBOBOX) {
                std::wstring title;
                if (item->itemID != static_cast<UINT>(-1)) {
                    auto len = SendMessageW(item->hwndItem, CB_GETLBTEXTLEN, item->itemID, 0);
                    if (len >= 0) {
                        title.resize(static_cast<std::size_t>(len) + 1);
                        SendMessageW(item->hwndItem, CB_GETLBTEXT, item->itemID,
                                     reinterpret_cast<LPARAM>(title.data()));
                        title.resize(len);
                    }
                }
                SelectObject(item->hDC, uiFont);
                paintControl(item->hDC, item->rcItem, title, item->itemState);
                return TRUE;
            }
            break;
        }
        case WM_DROPFILES: {
            auto drop = reinterpret_cast<HDROP>(wp);
            std::vector<fs::path> paths;
            auto count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
            for (unsigned i = 0; i < count; ++i) {
                auto n = DragQueryFileW(drop, i, nullptr, 0);
                std::wstring path(n + 1, L'\0');
                DragQueryFileW(drop, i, path.data(), n + 1);
                path.resize(n);
                paths.emplace_back(path);
            }
            DragFinish(drop);
            pausePlayback();
            for (const auto& p : paths) {
                importDropped(p);
            }
            return 0;
        }
        case WM_COMMAND: {
            const auto id = LOWORD(wp), code = HIWORD(wp);
            if (code == BN_CLICKED && id >= SceneTextures && id <= PanelSetup) {
                if (id <= SceneBones) {
                    scenePage = id - SceneTextures;
                } else {
                    inspectorPage = id - PanelPose;
                    inspectorOffset = 0;
                    if (inspectorPage == 0 || inspectorPage == 1) {
                        enterPoseMode();
                    }
                    if (inspectorPage != 3) {
                        SendDlgItemMessageW(w, MeshEdit, CB_SETCURSEL, 0, 0);
                    }
                }
                relayout();
                return 0;
            }
            if (id == ShowSheet && code == BN_CLICKED) {
                showSheet = !showSheet;
                relayout();
                return 0;
            }
            if (id == BoneParentSelect && code == CBN_SELCHANGE) {
                auto i = SendDlgItemMessageW(w, BoneParentSelect, CB_GETCURSEL, 0, 0);
                placementParent = i > 0 && i <= static_cast<LRESULT>(model.bones.size())
                                      ? model.bones[i - 1].name
                                      : std::string{};
                status(L"Placement parent: " + (placementParent.empty()
                                                    ? std::wstring(L"None (root)")
                                                    : wide(placementParent)));
                return 0;
            }
            if (id == DockSelect && code == CBN_SELCHANGE) {
                dockMode = static_cast<int>(SendDlgItemMessageW(w, DockSelect, CB_GETCURSEL, 0, 0));
                splitRatio = 0.27f;
                showSheet = dockMode != 2;
                RECT r{};
                GetClientRect(w, &r);
                layout(r.right, r.bottom);
                return 0;
            }
            if (id == SpeedSelect && code == CBN_SELCHANGE) {
                bool was = playing;
                pausePlayback();
                const float speeds[] = {0.25f, 0.5f, 1, 1.5f, 2};
                auto i = std::clamp<LRESULT>(
                    SendDlgItemMessageW(w, SpeedSelect, CB_GETCURSEL, 0, 0), 0, 4);
                previewSpeed = speeds[i];
                if (was) {
                    startPlayback();
                }
                return 0;
            }
            if (id == QuickBind && code == CBN_SELCHANGE) {
                auto target = selectedTarget();
                if (target && !target->bone) {
                    auto i = SendDlgItemMessageW(w, QuickBind, CB_GETCURSEL, 0, 0);
                    if (i >= 0 && i <= static_cast<LRESULT>(model.bones.size())) {
                        boneIndex = static_cast<int>(i) - 1;
                        attachSprite();
                        enterPoseMode();
                    }
                }
                return 0;
            }
            if (id == GizmoMode && code == CBN_SELCHANGE) {
                enterPoseMode();
                refreshInspector();
                status(
                    rigOffsets()
                        ? L"Rig offsets: freely reposition joints and attached sprites. Switch to "
                          L"Pose to animate."
                        : L"Pose: drag limb endpoints to rotate; attached artwork follows bones.");
                return 0;
            }
            if (id == MeshEdit && code == CBN_SELCHANGE) {
                ikMode = boneMode = placeMode = false;
                repaint();
                return 0;
            }
            if (id == PreviewMode && code == CBN_SELCHANGE) {
                repaint();
                return 0;
            }
            if (id == ClipSelect && code == CBN_SELCHANGE) {
                auto index = SendDlgItemMessageW(w, ClipSelect, CB_GETCURSEL, 0, 0);
                if (index >= 0) {
                    switchClip(static_cast<std::uint32_t>(index));
                }
                return 0;
            }
            if ((id == CurveType || id == CurveDir) && code == CBN_SELCHANGE) {
                if (!playing) {
                    setCurve();
                }
                return 0;
            }
            if (id == SmoothChannel && code == CBN_SELCHANGE) {
                repaint();
                return 0;
            }
            if ((id == BezierX1 || id == BezierY1 || id == BezierX2 || id == BezierY2 ||
                 id == OnionStep) &&
                code == EN_CHANGE) {
                repaint();
                return 0;
            }
            if (code == LBN_SELCHANGE && (id == AtlasList || id == SpriteList || id == BoneList)) {
                pausePlayback();
                clearTimelineSelection();
                if (id == AtlasList) {
                    atlasIndex = selection(AtlasList);
                }
                if (id == SpriteList) {
                    enterPoseMode();
                    auto row = selection(SpriteList);
                    spriteIndex = row < 0 ? -1 : static_cast<int>(model.sprites.size()) - 1 - row;
                    renameBone = false;
                    if (spriteIndex >= 0) {
                        auto& s = model.sprites[spriteIndex];
                        atlasIndex = static_cast<int>(s.atlas);
                        set(NameField, wide(s.name));
                        SendDlgItemMessageW(w, AtlasList, LB_SETCURSEL, atlasIndex, 0);
                    }
                }
                if (id == BoneList) {
                    boneIndex = selection(BoneList) - 1;
                    if (boneMode) {
                        placementParent =
                            boneIndex >= 0 ? model.bones[boneIndex].name : std::string{};
                        SendDlgItemMessageW(w, BoneParentSelect, CB_SETCURSEL, boneIndex + 1, 0);
                    }
                    renameBone = true;
                    set(NameField, boneIndex >= 0 ? wide(model.bones[boneIndex].name) : L"");
                }
                refreshTimeline();
                return 0;
            }
            if (code != BN_CLICKED) {
                return 0;
            }
            if (!lp) {
                auto child = GetDlgItem(w, id);
                if (child && !IsWindowEnabled(child)) {
                    return 0;
                }
            }
            if (id != Play && id != Loop) {
                pausePlayback();
            }
            switch (id) {
            case DarkTheme:
                if (!lp) {
                    CheckDlgButton(w, DarkTheme, darkTheme ? BST_UNCHECKED : BST_CHECKED);
                }
                darkTheme = IsDlgButtonChecked(w, DarkTheme) == BST_CHECKED;
                applyTheme();
                break;
            case Recrop:
                if (spriteIndex >= 0) {
                    showSheet = true;
                    scenePage = 1;
                    atlasIndex = model.sprites[spriteIndex].atlas;
                    recropMode = true;
                    boneMode = placeMode = ikMode = false;
                    refreshLists();
                    RECT r{};
                    GetClientRect(w, &r);
                    layout(r.right, r.bottom);
                    status(L"Drag a replacement crop on the current sheet.");
                }
                break;
            case TrimExisting:
                trimExisting();
                break;
            case LimitApply:
                applyRotationLimits();
                break;
            case ShortcutSettings:
                configureShortcuts();
                break;
            case HelpUsage:
                MessageBoxW(w,
                            L"1. Set the stage size; import any PNG and crop sprites.\n2. Create "
                            L"bones, select sprites and bind them.\n3. Set FPS and frames, then "
                            L"author keys and easing.\n4. Use clips, IK, dope sheet and mesh tools "
                            L"as needed.\n5. Export a single BIN for Godot.\n\nMouse wheel zooms; "
                            L"middle drag pans; Alt selects sprites through joints. Shift/Ctrl "
                            L"drag rotates/scales. Hover controls for tips.",
                            L"Quick guide", MB_OK);
                break;
            case CheckUpdates:
                launchUpdater(true);
                break;
            case AboutApp:
                MessageBoxW(w,
                            L"MonsterAnimatorG 1.2.0\nNative Windows animation studio\nMAGX only / "
                            L"MAGX export\nExternal texture paths; reference audio never saved.",
                            L"About", MB_OK);
                break;
            case PrevFrame:
                --frameIndex;
                showFrame();
                break;
            case NextFrame:
                ++frameIndex;
                showFrame();
                break;
            case MeshReset:
                resetMeshWeights();
                break;
            case RelinkAtlas:
                relinkAtlas();
                break;
            case RefreshAssets:
                reloadSheets();
                break;
            case MeshBind:
                bindSelectedMesh();
                break;
            case MeshClear:
                clearSelectedMesh();
                break;
            case MirrorClip:
                mirrorCurrent();
                break;
            case Retarget:
                retargetCurrent();
                break;
            case ExportPNG:
                exportImages(false);
                break;
            case ExportGIF:
                exportImages(true);
                break;
            case OpenRecent: {
                auto i = SendDlgItemMessageW(w, RecentSelect, CB_GETCURSEL, 0, 0);
                if (i >= 0 && static_cast<std::size_t>(i) < recentProjects.size()) {
                    auto path = fs::path(recentProjects[i]);
                    openProjectPath(path);
                }
                break;
            }
            case FollowBind:
                setFollow(false);
                break;
            case FollowClear:
                setFollow(true);
                break;
            case DeleteObjectTool:
                applyStructure(false);
                break;
            case UnbindSprite:
                if (auto t = selectedTarget(); t && !t->bone) {
                    boneIndex = -1;
                    attachSprite();
                    enterPoseMode();
                }
                break;
            case ConnectRoots:
                connectSelectedRoots();
                break;
            case ReparentTool:
                applyStructure(true);
                break;
            case TimelineFit:
                dopeStart = 0;
                dopeSpan = -1;
                syncTimelineScroll();
                repaint();
                break;
            case Recover:
                recoverProject();
                break;
            case LinkRig:
                toggleLink();
                break;
            case SyncRig:
                syncRig();
                break;
            case IKRelease:
                releaseIK();
                break;
            case DopeToggle:
                dopeMode = !dopeMode;
                set(DopeToggle, dopeMode ? L"Hide tracks" : L"Show tracks");
                {
                    RECT r{};
                    GetClientRect(w, &r);
                    layout(r.right, r.bottom);
                }
                break;
            case DopeCopy:
                copyDope();
                break;
            case DopePaste:
                pasteDope();
                break;
            case GroupApply:
                applyGroup();
                break;
            case NewClip:
                addClip(false);
                break;
            case DuplicateClip:
                addClip(true);
                break;
            case RenameClip:
                renameClip();
                break;
            case RemoveClip:
                removeClip();
                break;
            case ImportClips:
                appendClips();
                break;
            case AudioImport:
                importAudio();
                break;
            case AudioClear:
                audioPath.clear();
                loadClipAudio();
                break;
            case ApplyTempo:
                setTempo();
                break;
            case BeatSnap:
                repaint();
                break;
            case IKTool:
                scenePage = 2;
                inspectorPage = 2;
                inspectorOffset = 0;
                relayout();
                SendDlgItemMessageW(w, MeshEdit, CB_SETCURSEL, 0, 0);
                ikMode = true;
                boneMode = placeMode = false;
                status(L"Select foot end joint, click Pin foot or click a target position. Drag "
                       L"gold targets to animate.");
                break;
            case PinFoot:
                pinSelectedFoot();
                break;
            case IKFlip:
                flipFootBend();
                break;
            case CopyRange:
                copyRange();
                break;
            case SwapSprite:
                swapSprite();
                break;
            case CopyKey:
                copySelection(false);
                break;
            case CopyTrack:
                copySelection(true);
                break;
            case PasteKeys:
                pasteSelection();
                break;
            case FlipHorizontal:
                flipSelected(true);
                break;
            case FlipVertical:
                flipSelected(false);
                break;
            case DuplicateSprite:
            case SceneDuplicate:
                duplicateSelected();
                break;
            case LayerFront:
                reorderSelected(true, true);
                break;
            case LayerBottom:
                reorderSelected(false, true);
                break;
            case LayerBack:
                reorderSelected(false);
                break;
            case LayerForward:
                reorderSelected(true);
                break;
            case OnionPrev:
            case OnionNext:
                repaint();
                break;
            case Undo:
                restoreHistory(false);
                break;
            case Redo:
                restoreHistory(true);
                break;
            case SmoothTrack:
                smoothAnimation(false);
                break;
            case SmoothClip:
                smoothAnimation(true);
                break;
            case CleanBakedKeys:
                cleanBakedKeys();
                break;
            case ApplyCurve:
                setCurve();
                break;
            case ApplyPivot:
                setPivot();
                break;
            case ResetZoom:
                atlasZoom = {};
                rigZoom = {};
                repaint();
                break;
            case Play:
                startPlayback();
                break;
            case Stop:
                frameIndex = 0;
                showFrame();
                break;
            case PrevKey:
                seekKey(false);
                break;
            case NextKey:
                seekKey(true);
                break;
            case SetKey:
                setKey();
                break;
            case DeleteKey:
                deleteTimelineKeys();
                break;
            case HideKey:
                if (auto target = selectedTarget(); target && !target->bone) {
                    writeKey(*target, std::nullopt);
                }
                break;
            case NewFile:
                if (discard()) {
                    reset();
                }
                break;
            case ImportBin:
                importBin();
                break;
            case ExportBin:
                exportBin();
                break;
            case ImportSheet:
                importSheet();
                break;
            case ApplyStage:
                applyStageSize();
                break;
            case CropTool:
                showSheet = true;
                scenePage = 0;
                relayout();
                recropMode = false;
                ikMode = false;
                boneMode = false;
                placeMode = false;
                status(L"Drag over the sprite sheet to crop a sprite.");
                break;
            case BoneTool:
                scenePage = 2;
                relayout();
                SendDlgItemMessageW(w, MeshEdit, CB_SETCURSEL, 0, 0);
                ikMode = false;
                if (!boneMode) {
                    placementParent =
                        renameBone && boneIndex >= 0 ? model.bones[boneIndex].name : std::string{};
                }
                boneMode = true;
                placeMode = false;
                refreshLists();
                status(L"Choose placement parent below Bones, or click an existing joint. New "
                       L"bones do not change the parent.");
                break;
            case PlaceTool:
                SendDlgItemMessageW(w, GizmoMode, CB_SETCURSEL, 0, 0);
                enterPoseMode();
                SendDlgItemMessageW(w, PreviewMode, CB_SETCURSEL, 0, 0);
                inspectorPage = 0;
                inspectorOffset = 0;
                relayout();
                SetFocus(w);
                status(L"Pose mode: drag a joint or sprite, or its transform handles. Every edit "
                       L"records a key.");
                break;
            case Rename:
                renameSelected();
                break;
            case Attach:
                attachSprite();
                break;
            case ExtendTimeline:
                extendTimeline();
                break;
            case Apply:
                applySettings();
                break;
            case Loop:
                remember();
                model.loop = IsDlgButtonChecked(w, Loop) == BST_CHECKED;
                dirty = true;
                refreshHistory();
                break;
            }
            return 0;
        }
        case WM_TIMER:
            if (wp == autosaveTimer) {
                autoSave();
                return 0;
            }
            if (wp == playbackTimer) {
                tickPlayback();
            }
            return 0;
        case WM_VSCROLL:
            if (reinterpret_cast<HWND>(lp) == GetDlgItem(w, InspectorScroll)) {
                SCROLLINFO info{sizeof(info), SIF_TRACKPOS};
                GetScrollInfo(GetDlgItem(w, InspectorScroll), SB_CTL, &info);
                int next = inspectorOffset;
                switch (LOWORD(wp)) {
                case SB_LINEUP:
                    next -= 32;
                    break;
                case SB_LINEDOWN:
                    next += 32;
                    break;
                case SB_PAGEUP:
                    next -= 160;
                    break;
                case SB_PAGEDOWN:
                    next += 160;
                    break;
                case SB_THUMBTRACK:
                case SB_THUMBPOSITION:
                    next = info.nTrackPos;
                    break;
                case SB_TOP:
                    next = 0;
                    break;
                case SB_BOTTOM:
                    next = inspectorMax;
                    break;
                }
                inspectorOffset = std::clamp(next, 0, inspectorMax);
                relayout();
                return 0;
            }
            break;
        case WM_HSCROLL:
            if (reinterpret_cast<HWND>(lp) == GetDlgItem(w, TimelineScroll)) {
                SCROLLINFO si{sizeof(SCROLLINFO), SIF_ALL};
                GetScrollInfo(GetDlgItem(w, TimelineScroll), SB_CTL, &si);
                switch (LOWORD(wp)) {
                case SB_LINELEFT:
                    --dopeStart;
                    break;
                case SB_LINERIGHT:
                    ++dopeStart;
                    break;
                case SB_PAGELEFT:
                    dopeStart -= visibleSpan();
                    break;
                case SB_PAGERIGHT:
                    dopeStart += visibleSpan();
                    break;
                case SB_THUMBTRACK:
                case SB_THUMBPOSITION:
                    dopeStart = si.nTrackPos;
                    break;
                case SB_LEFT:
                    dopeStart = 0;
                    break;
                case SB_RIGHT:
                    dopeStart = static_cast<int>(model.frames.size());
                    break;
                }
                syncTimelineScroll();
                repaint();
            } else if (reinterpret_cast<HWND>(lp) == GetDlgItem(w, SquashSlider)) {
                if (LOWORD(wp) == TB_ENDTRACK || LOWORD(wp) == TB_LINEUP ||
                    LOWORD(wp) == TB_LINEDOWN || LOWORD(wp) == TB_PAGEUP ||
                    LOWORD(wp) == TB_PAGEDOWN || LOWORD(wp) == TB_TOP || LOWORD(wp) == TB_BOTTOM) {
                    float factor =
                        static_cast<float>(SendDlgItemMessageW(w, SquashSlider, TBM_GETPOS, 0, 0)) /
                        100.0f;
                    if (!model.bones.empty() || !model.sprites.empty()) {
                        pausePlayback();
                        PointF pivot(model.width * 0.5f, model.height * 0.5f);
                        std::optional<mag::Pose> reference;
                        for (std::uint32_t i = 0; i < model.bones.size(); ++i) {
                            if (model.bones[i].parent == mag::noBone) {
                                reference = model.frames[frameIndex].bones[i];
                                break;
                            }
                        }
                        if (!reference) {
                            for (std::uint32_t i = 0; i < model.sprites.size(); ++i) {
                                if (model.sprites[i].bone == mag::noBone) {
                                    reference = mag::poseAt(model, {false, i}, frameIndex);
                                    if (reference) {
                                        break;
                                    }
                                }
                            }
                        }
                        if (!reference || std::abs(reference->scaleX) < 1e-6f ||
                            std::abs(reference->scaleY) < 1e-6f) {
                            return 0;
                        }
                        pivot = {reference->x, reference->y};
                        const float current =
                            std::sqrt(std::abs(reference->scaleY / reference->scaleX));
                        factor = std::clamp(factor / current, 0.5f, 2.0f);
                        if (std::abs(factor - 1.0f) < 0.001f) {
                            return 0;
                        }
                        remember();
                        auto apply = [&](mag::Target t) {
                            auto p = mag::poseAt(model, t, frameIndex);
                            if (!p) {
                                return;
                            }
                            p->x = pivot.X + (p->x - pivot.X) / factor;
                            p->y = pivot.Y + (p->y - pivot.Y) * factor;
                            p->scaleX /= factor;
                            p->scaleY *= factor;
                            auto& keys = track(t);
                            if (!keys.contains(frameIndex)) {
                                auto prev = keys.upper_bound(frameIndex);
                                keys.curves[frameIndex] = prev == keys.begin()
                                                              ? mag::Curve{mag::Ease::SmoothBezier}
                                                              : keys.curve(std::prev(prev)->first);
                            }
                            keys[frameIndex] = p;
                            mag::bakeTrack(model, t, keys);
                        };
                        for (std::uint32_t i = 0; i < model.bones.size(); ++i) {
                            if (model.bones[i].parent == mag::noBone) {
                                apply({true, i});
                            }
                        }
                        for (std::uint32_t i = 0; i < model.sprites.size(); ++i) {
                            if (model.sprites[i].bone == mag::noBone &&
                                std::none_of(follows.begin(), follows.end(), [&](const auto& f) {
                                    return f.sprite == model.sprites[i].name;
                                })) {
                                apply({false, i});
                            }
                        }
                        dirty = true;
                        refreshTimeline();
                        status(L"Global squash/stretch keyed (absolute aspect).");
                    }
                }
            } else if (reinterpret_cast<HWND>(lp) == GetDlgItem(w, Timeline)) {
                pausePlayback();
                enterPoseMode();
                timelineContext = true;
                dopeFirstRow = dopeLastRow = -1;
                frameIndex =
                    snapFrame(static_cast<int>(SendDlgItemMessageW(w, Timeline, TBM_GETPOS, 0, 0)));
                showFrame();
            }
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT && !playing) {
                POINT p{};
                GetCursorPos(&p);
                ScreenToClient(w, &p);
                if (PtInRect(&rigView, p)) {
                    if (auto box = transformBox(previewFrame(frameIndex), rigRect())) {
                        int hit = hitTransform(*box, p);
                        if (hit >= 0) {
                            LPCWSTR cursor = IDC_SIZEALL;
                            if (hit == 9) {
                                cursor = IDC_CROSS;
                            } else if (hit < 8) {
                                auto h = box->handles[hit];
                                float angle = std::atan2(h.Y - box->center.Y, h.X - box->center.X);
                                int sector = (int(std::lround(angle / (pi / 4))) + 8) % 4;
                                const LPCWSTR cursors[] = {IDC_SIZEWE, IDC_SIZENWSE, IDC_SIZENS,
                                                           IDC_SIZENESW};
                                cursor = cursors[sector];
                            }
                            SetCursor(LoadCursorW(nullptr, cursor));
                            return TRUE;
                        }
                    }
                }
            }
            break;
        case WM_LBUTTONDOWN: {
            SetFocus(w);
            pausePlayback();
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (PtInRect(&splitter, p) || PtInRect(&timelineDivider, p)) {
                splitKind = PtInRect(&timelineDivider, p) ? 2 : 1;
                splitting = true;
                SetCapture(w);
                return 0;
            }
            if (dopeMode && PtInRect(&dopeView, p)) {
                beginDope(p);
                return 0;
            }
            if (PtInRect(&waveView, p)) {
                timelineContext = true;
                dopeFirstRow = dopeLastRow = -1;
                frameIndex = snapFrame(static_cast<int>(double(p.x - waveView.left) /
                                                        (waveView.right - waveView.left) *
                                                        model.frames.size()));
                showFrame();
                return 0;
            }
            if (PtInRect(&rigView, p) || PtInRect(&atlasView, p)) {
                clearTimelineSelection();
            }
            if (PtInRect(&rigView, p) && beginFootDrag(p)) {
                return 0;
            }
            if (PtInRect(&rigView, p) && beginMeshEdit(p)) {
                return 0;
            }
            if (ikMode && PtInRect(&rigView, p)) {
                applyIK(p);
                return 0;
            }
            if (PtInRect(&graphView, p)) {
                beginCurveDrag(p);
                return 0;
            }
            if (showSheet && !boneMode && !placeMode && canCrop() && PtInRect(&atlasView, p) &&
                contains(atlasRect(), p)) {
                dragStart = dragEnd = p;
                dragging = true;
                SetCapture(w);
            } else if (boneMode && PtInRect(&rigView, p)) {
                auto r = rigRect();
                auto joints = worldBones(previewFrame(frameIndex));
                int nearest = -1;
                float d = 10;
                for (int i = 0; i < static_cast<int>(joints.size()); ++i) {
                    float distance =
                        std::hypot(p.x - (r.X + joints[i].x * r.Width / model.width),
                                   p.y - (r.Y + joints[i].y * r.Height / model.height));
                    if (distance < d) {
                        d = distance;
                        nearest = i;
                    }
                }
                if (nearest >= 0) {
                    boneIndex = nearest;
                    renameBone = true;
                    placementParent = model.bones[nearest].name;
                    refreshLists();
                    refreshTimeline();
                    set(NameField, wide(placementParent));
                    status(L"Placement parent: " + wide(placementParent));
                } else {
                    createBone(p);
                }
            } else if (PtInRect(&rigView, p)) {
                if (!beginDrag(p)) {
                    if (placeMode) {
                        placeSprite(p);
                    } else {
                        clearObjectSelection();
                    }
                }
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(w, &p);
            if (PtInRect(&inspectorPane, p)) {
                inspectorOffset =
                    std::clamp(inspectorOffset - GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA * 56, 0,
                               inspectorMax);
                relayout();
                return 0;
            }
            const bool atlas = PtInRect(&atlasView, p) != FALSE;
            if (dopeMode && PtInRect(&dopeView, p)) {
                int wheel = GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
                if (GetKeyState(VK_CONTROL) & 0x8000) {
                    int anchor = dopeFrame(p), old = visibleSpan();
                    dopeSpan = std::clamp(static_cast<int>(std::round(old * std::pow(0.75, wheel))),
                                          std::min(2, static_cast<int>(model.frames.size())),
                                          static_cast<int>(model.frames.size()));
                    double fraction =
                        std::clamp(double(p.x - dopeView.left - 122) /
                                       std::max(1L, dopeView.right - dopeView.left - 132),
                                   0.0, 1.0);
                    dopeStart =
                        std::clamp(anchor - static_cast<int>(fraction * (visibleSpan() - 1)), 0,
                                   static_cast<int>(model.frames.size()) - visibleSpan());
                } else if (GetKeyState(VK_SHIFT) & 0x8000) {
                    dopeStart = std::clamp(dopeStart - wheel * std::max(1, visibleSpan() / 5), 0,
                                           static_cast<int>(model.frames.size()) - visibleSpan());
                } else {
                    dopeScroll = std::clamp(dopeScroll - wheel * 3, 0,
                                            std::max(0, dopeRows() - dopeVisible()));
                }
                syncTimelineScroll();
                repaint();
                return 0;
            }
            if (!atlas && !PtInRect(&rigView, p)) {
                return 0;
            }
            if (atlas && !canCrop()) {
                return 0;
            }
            auto& z = atlas ? atlasZoom : rigZoom;
            auto before = atlas ? atlasRect() : rigRect();
            float old = z.zoom;
            z.zoom = std::clamp(
                old * std::pow(1.2f, float(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA), 0.25f, 8.0f);
            auto after = atlas ? atlasRect() : rigRect();
            z.x += p.x - (after.X + (p.x - before.X) * after.Width / before.Width);
            z.y += p.y - (after.Y + (p.y - before.Y) * after.Height / before.Height);
            repaint();
            return 0;
        }
        case WM_MBUTTONDOWN: {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (PtInRect(&atlasView, p) || PtInRect(&rigView, p)) {
                panning = true;
                panAtlas = PtInRect(&atlasView, p) != FALSE;
                panLast = p;
                SetCapture(w);
            }
            return 0;
        }
        case WM_MBUTTONUP:
            if (panning) {
                panning = false;
                ReleaseCapture();
            }
            return 0;
        case WM_MOUSEMOVE:
            if (footDrag >= 0) {
                moveFootDrag({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            } else if (scrubbingTimeline) {
                frameIndex = snapFrame(dopeFrame({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}));
                showFrame();
            } else if (meshDrag >= 0) {
                moveMeshEdit({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            } else if (splitting) {
                RECT r{};
                GetClientRect(w, &r);
                if (splitKind == 2) {
                    timelineHeight = std::clamp(int(r.bottom - 32 - GET_Y_LPARAM(lp)), 145, 390);
                } else if (dockMode != 2) {
                    int workspace = inspectorPane.left - 18;
                    float width = dockMode == 1 ? float(inspectorPane.left - GET_X_LPARAM(lp))
                                                : float(GET_X_LPARAM(lp) - 10);
                    splitRatio = std::clamp(width / std::max(1, workspace), 0.20f, 0.48f);
                }
                layout(r.right, r.bottom);
            } else if (dopeDrag) {
                moveDope({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            } else if (graphHandle) {
                moveCurveDrag({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            } else if (panning) {
                POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                auto& z = panAtlas ? atlasZoom : rigZoom;
                z.x += p.x - panLast.x;
                z.y += p.y - panLast.y;
                panLast = p;
                repaint();
            } else if (dragTarget) {
                moveDrag({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            } else if (dragging) {
                dragEnd = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                repaint();
            }
            return 0;
        case WM_LBUTTONUP:
            if (footDrag >= 0) {
                try {
                    moveFootDrag({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
                    finishFootDrag(true);
                } catch (...) {
                    ReleaseCapture();
                    throw;
                }
                ReleaseCapture();
            } else if (scrubbingTimeline) {
                scrubbingTimeline = false;
                ReleaseCapture();
            } else if (meshDrag >= 0) {
                try {
                    finishMeshEdit(true);
                } catch (...) {
                    ReleaseCapture();
                    throw;
                }
                ReleaseCapture();
            } else if (splitting) {
                splitting = false;
                ReleaseCapture();
            } else if (dopeDrag) {
                try {
                    finishDope();
                } catch (...) {
                    ReleaseCapture();
                    throw;
                }
                ReleaseCapture();
            } else if (graphHandle) {
                finishCurveDrag(true);
                ReleaseCapture();
            } else if (dragTarget) {
                try {
                    moveDrag({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
                    finishDrag(true);
                } catch (...) {
                    ReleaseCapture();
                    throw;
                }
                ReleaseCapture();
            } else if (dragging) {
                dragging = false;
                dragEnd = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                ReleaseCapture();
                createSprite();
                renameBone = false;
                repaint();
            }
            return 0;
        case WM_CAPTURECHANGED:
            finishFootDrag(false);
            scrubbingTimeline = false;
            finishMeshEdit(false);
            splitting = false;
            dopeDrag = false;
            dopeMoving = false;
            dopeDelta = 0;
            finishCurveDrag(false);
            finishDrag(false);
            panning = false;
            dragging = false;
            repaint();
            return 0;
        case WM_PAINT: {
            HRGN invalid = CreateRectRgn(0, 0, 0, 0);
            if (invalid && GetUpdateRgn(w, invalid, FALSE) == ERROR) {
                DeleteObject(invalid);
                invalid = nullptr;
            }
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(w, &ps);
            // Double buffer the two viewports, then present them without touching child controls.
            RECT client{};
            GetClientRect(w, &client);
            static HDC mem = nullptr;
            static HBITMAP bmp = nullptr;
            static SIZE buffer{};
            if (!mem) {
                mem = CreateCompatibleDC(dc);
            }
            if (!bmp || buffer.cx != client.right || buffer.cy != client.bottom) {
                if (bmp) {
                    DeleteObject(bmp);
                }
                bmp = CreateCompatibleBitmap(dc, client.right, client.bottom);
                buffer = {client.right, client.bottom};
            }
            if (mem && bmp) {
                HGDIOBJ old = SelectObject(mem, bmp);
                draw(mem, invalid);
                BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left,
                       ps.rcPaint.bottom - ps.rcPaint.top, mem, ps.rcPaint.left, ps.rcPaint.top,
                       SRCCOPY);
                SelectObject(mem, old);
            }
            if (invalid) {
                DeleteObject(invalid);
            }
            EndPaint(w, &ps);
            return 0;
        }
        case WM_CLOSE:
            pausePlayback();
            if (discard()) {
                savePreferences();
                DestroyWindow(w);
            }
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
    } catch (const std::exception& e) {
        MessageBoxA(w, e.what(), "MonsterAnimatorG", MB_OK | MB_ICONERROR);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}
int smokeTest(HWND w, const fs::path& fixture) {
    // Exercise the same controls, project decoder, image renderer and export paths as the
    // application.
    auto folder = fixture.parent_path() / L"smoke_assets";
    auto sheet = folder / L"gfx" / L"monsters" / L"1_sheet.png";
    fs::create_directories(sheet.parent_path());
    CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    Bitmap image(2, 1, PixelFormat32bppARGB);
    image.SetPixel(0, 0, Color(255, 255, 0, 0));
    image.SetPixel(1, 0, Color(255, 0, 255, 0));
    if (image.Save(sheet.c_str(), &png) != Ok) {
        return 71;
    }
    // Imported PNG outside the game's directory must map by parent folder.
    preferencesPath = folder / L"smoke_editor.ini";
    knownTextures.clear();
    localTextures.clear();
    auto external = folder / L"arbitrary_source" / L"monsters" / L"1_sheet.png";
    fs::create_directories(external.parent_path());
    fs::copy_file(sheet, external, fs::copy_options::overwrite_existing);
    importSheetPath(external);
    if (model.atlases.size() != 1 || model.atlases[0].path != "gfx/monsters/1_sheet.png" ||
        resolveTexture(model.atlases[0].path) != fs::weakly_canonical(external)) {
        return 92;
    }
    auto sourceProject = savedProject();
    if (sourceProject.textureSources.at("gfx/monsters/1_sheet.png") !=
        utf8(fs::weakly_canonical(external).wstring())) {
        return 107;
    }
    auto sourceBytes = mag::encodeProject(sourceProject);
    auto imported = mag::decodeProject(sourceBytes);
    if (imported.textureSources != sourceProject.textureSources) {
        return 108;
    }
    knownTextures.clear();
    localTextures.clear();
    project.textureSources = imported.textureSources;
    if (resolveTexture("gfx/monsters/1_sheet.png") != fs::weakly_canonical(external)) {
        return 109;
    }
    project.textureSources.clear();
    knownTextures.clear();
    localTextures.clear();
    loadTextureRegistry();
    if (resolveTexture("gfx/monsters/1_sheet.png") != fs::weakly_canonical(external)) {
        return 93;
    }
    if (model.width != 2 || model.height != 1 || textOf(CanvasW) != L"2" ||
        textOf(CanvasH) != L"1") {
        return 96;
    }
    auto second = external.parent_path() / L"second.png";
    Bitmap different(8, 4, PixelFormat32bppARGB);
    if (different.Save(second.c_str(), &png) != Ok) {
        return 97;
    }
    importSheetPath(second);
    if (model.atlases.size() != 2 || model.width != 2 || model.height != 1) {
        return 98;
    }
    set(CanvasW, L"640");
    set(CanvasH, L"360");
    applyStageSize();
    if (model.width != 640 || model.height != 360) {
        return 94;
    }
    restoreHistory(false);
    if (model.width != 2 || model.height != 1) {
        return 95;
    }
    restoreHistory(false);
    if (model.atlases.size() != 1 || model.width != 2 || model.height != 1) {
        return 99;
    }
    restoreHistory(false);
    if (!model.atlases.empty() || model.width != 512 || model.height != 512) {
        return 100;
    }
    reset();
    projectDirectory = folder;
    project = mag::importProject(fixture);
    activateClip(project.active);
    if (!GetMenu(w) || !GetDlgItem(w, MeshEdit) || !GetDlgItem(w, ShortcutSettings) ||
        sheets.empty() || !sheets[0].bitmap) {
        return 72;
    }
    RECT client{};
    GetClientRect(w, &client);
    layout(client.right, client.bottom);
    Bitmap rendered(model.width, model.height, PixelFormat32bppARGB);
    {
        Graphics g(&rendered);
        g.Clear(Color(0, 0, 0, 0));
        renderClean(g, previewFrame(0));
    }
    Color pixel;
    if (rendered.GetPixel(0, 0, &pixel) != Ok || pixel.GetA() == 0) {
        return 73;
    }
    exportImagesTo(folder / L"preview.png", false);
    exportImagesTo(folder / L"preview.gif", true);
    Bitmap exported((folder / L"preview_00001.png").c_str());
    if (exported.GetLastStatus() != Ok || exported.GetWidth() != model.width) {
        return 74;
    }
    switchClip(1);
    if (meshes.size() != 1) {
        return 75;
    }
    // Paint and undo an authored mesh vertex through the actual project history.
    remember();
    meshes[0].vertices[0].weight = 0.75f;
    restoreHistory(false);
    if (meshes.empty() || std::abs(meshes[0].vertices[0].weight - 0.75f) < 1e-5f) {
        return 76;
    }
    spriteIndex = 1;
    renameBone = false;
    frameIndex = 1;
    auto originalPose = mag::poseAt(model, {false, 1}, 1).value();
    flipSelected(true);
    auto flipped = mag::poseAt(model, {false, 1}, 1).value();
    if (flipped.scaleX != -originalPose.scaleX || flipped.scaleY != originalPose.scaleY ||
        flipped.x != originalPose.x || flipped.y != originalPose.y) {
        return 104;
    }
    flipSelected(false);
    flipped = mag::poseAt(model, {false, 1}, 1).value();
    if (flipped.scaleY != -originalPose.scaleY || flipped.scaleX != -originalPose.scaleX) {
        return 105;
    }
    restoreHistory(false);
    restoreHistory(false);
    spriteIndex = 1;
    renameBone = false;
    frameIndex = 1;
    if (mag::poseAt(model, {false, 1}, 1)->scaleX != originalPose.scaleX ||
        mag::poseAt(model, {false, 1}, 1)->scaleY != originalPose.scaleY) {
        return 106;
    }
    auto originalName = model.sprites[1].name;
    auto originalKeys = spriteKeys[1];
    duplicateSelected();
    if (model.sprites.size() != 3 || spriteIndex != 2 || meshes.size() != 2 ||
        meshes.back().sprite != model.sprites[2].name || model.sprites[2].name == originalName ||
        spriteKeys[2].size() != originalKeys.size()) {
        return 101;
    }
    restoreHistory(false);
    if (model.sprites.size() != 2 || meshes.size() != 1) {
        return 102;
    }
    spriteIndex = 1;
    renameBone = false;
    frameIndex = 1;
    auto nameBefore = model.sprites[1].name;
    reorderSelected(false, true);
    if (spriteIndex != 0 || model.sprites[0].name != nameBefore || selection(SpriteList) != 1) {
        return 113;
    }
    reorderSelected(true, true);
    if (spriteIndex != 1 || model.sprites[1].name != nameBefore || selection(SpriteList) != 0) {
        return 114;
    }
    // Exercise the same command dispatched by the Delete shortcut.
    refreshTimeline();
    SendMessageW(w, WM_COMMAND, MAKEWPARAM(DeleteObjectTool, BN_CLICKED), 0);
    if (model.sprites.size() != 1 || !meshes.empty() || spriteIndex != -1) {
        return 115;
    }
    restoreHistory(false);
    if (model.sprites.size() != 2 || meshes.size() != 1) {
        return 116;
    }
    spriteIndex = 1;
    renameBone = false;
    SendDlgItemMessageW(w, MeshEdit, CB_SETCURSEL, 1, 0);
    for (int mode = 0; mode < 3; ++mode) {
        dockMode = mode;
        dopeMode = mode == 2;
        layout(client.right, client.bottom);
        auto screen = GetDC(w);
        auto dc = CreateCompatibleDC(screen);
        auto canvas = CreateCompatibleBitmap(screen, client.right, client.bottom);
        auto old = SelectObject(dc, canvas);
        draw(dc);
        SelectObject(dc, old);
        DeleteObject(canvas);
        DeleteDC(dc);
        ReleaseDC(w, screen);
    }
    mag::Pose original{20, 30, 0.8f, -2, 3, 1};
    PointF handle{10, 8}, anchor{-5, -3};
    auto fixed = transform(original).apply(anchor.X, anchor.Y);
    auto resized = resizePose(original, handle, anchor, 1, 1, {15, -8}, false);
    auto fixedAfter = transform(resized).apply(anchor.X, anchor.Y);
    if (std::hypot(fixed.X - fixedAfter.X, fixed.Y - fixedAfter.Y) > 0.001f ||
        resized.scaleX >= 0 || resized.scaleY <= 0) {
        return 86;
    }
    auto uniform = resizePose(original, handle, anchor, 1, 1, {15, -8}, true);
    if (std::abs(uniform.scaleX / original.scaleX - uniform.scaleY / original.scaleY) > 0.0001f) {
        return 87;
    }
    auto side = resizePose(original, handle, anchor, 1, 0, {15, -8}, false);
    if (side.scaleY != original.scaleY) {
        return 88;
    }
    SendDlgItemMessageW(w, MeshEdit, CB_SETCURSEL, 0, 0);
    frameIndex = 1;
    spriteIndex = 1;
    renameBone = false;
    boneMode = ikMode = false;
    layout(client.right, client.bottom);
    SendDlgItemMessageW(w, GizmoMode, CB_SETCURSEL, 3, 0);
    if (auto box = transformBox(previewFrame(1), rigRect())) {
        auto c = box->handles[2];
        if (hitTransform(*box, {LONG(std::lround(c.X)), LONG(std::lround(c.Y))}) != 2) {
            return 89;
        }
    } else {
        return 90;
    }
    SendDlgItemMessageW(w, GizmoMode, CB_SETCURSEL, 0, 0);
    // Geometry regression: the screenshot complaint was a cramped workspace.
    for (auto size : {std::pair{1120, 680}, std::pair{1600, 815}, std::pair{1920, 1040}}) {
        dockMode = 0;
        splitRatio = 0.27f;
        showSheet = true;
        dopeMode = true;
        timelineHeight = 232;
        for (int page = 0; page < 6; ++page) {
            inspectorPage = page;
            int active = 0;
            for (int id = PanelPose; id <= PanelSetup; ++id) {
                active += isActiveTab(id) ? 1 : 0;
            }
            if (active != 1 || !isActiveTab(PanelPose + page)) {
                return 91;
            }
            inspectorOffset = 0;
            layout(size.first, size.second);
            if (rigView.right - rigView.left < 325 || rigView.bottom - rigView.top < 225 ||
                atlasView.bottom - atlasView.top < 85 || dopeView.top < rigView.bottom) {
                return 81;
            }
            for (int id : {FrameCount, FPS, Apply, ExtendTimeline}) {
                if (!(GetWindowLongPtrW(GetDlgItem(w, id), GWL_STYLE) & WS_VISIBLE)) {
                    return 127;
                }
            }
            if (!(GetWindowLongPtrW(GetDlgItem(w, PanelPose), GWL_STYLE) & WS_VISIBLE)) {
                return 82;
            }
            if (page == 0 && !(GetWindowLongPtrW(GetDlgItem(w, PosX), GWL_STYLE) & WS_VISIBLE)) {
                return 83;
            }
            if (page != 0 && (GetWindowLongPtrW(GetDlgItem(w, PosX), GWL_STYLE) & WS_VISIBLE)) {
                return 84;
            }
            inspectorOffset = inspectorMax;
            layout(size.first, size.second);
            for (int id : {PanelPose, PanelCurve, PanelRig, PanelMesh, PanelClip, PanelSetup}) {
                if (!(GetWindowLongPtrW(GetDlgItem(w, id), GWL_STYLE) & WS_VISIBLE)) {
                    return 85;
                }
            }
        }
    }
    reset();
    if (model.frames.size() != 60 || model.fps != 24) {
        return 128;
    }
    dockMode = 0;
    scenePage = 2;
    boneMode = true;
    layout(1440, 880);
    auto stage = rigRect();
    auto at = [&](float x, float y) {
        return POINT{LONG(std::lround(stage.X + x * stage.Width)),
                     LONG(std::lround(stage.Y + y * stage.Height))};
    };
    createBone(at(0.3f, 0.3f));
    createBone(at(0.6f, 0.3f));
    if (model.bones.size() != 2 || model.bones[1].parent != mag::noBone) {
        return 119;
    }
    placementParent = model.bones[0].name;
    createBone(at(0.3f, 0.6f));
    createBone(at(0.6f, 0.6f));
    if (model.bones[2].parent != 0 || model.bones[3].parent != 0) {
        return 120;
    }
    rigZoom.zoom = 1.75f;
    rigZoom.x = 17;
    restoreHistory(false);
    if (model.bones.size() != 3 || !boneMode || placementParent != model.bones[0].name ||
        rigZoom.zoom != 1.75f || rigZoom.x != 17) {
        return 121;
    }
    stage = rigRect();
    createBone(at(0.5f, 0.5f));
    if (model.bones.size() != 4 || model.bones.back().parent != 0) {
        return 122;
    }
    // Actual canvas gesture at a later frame: attached artwork follows its moved parent,
    // creates a key, and undo restores the original pose.
    model.atlases.push_back({"gfx/monsters/1_sheet.png", 2, 1});
    model.sprites.push_back({"artwork", 0, 2, {0, 0, 1, 1}, 0, 0});
    spriteKeys.push_back({{0, mag::Pose{}}});
    for (auto& frame : model.frames) {
        frame.sprites.push_back({0, mag::Pose{}});
    }
    reloadSheets();
    enterPoseMode();
    inspectorPage = 0;
    inspectorOffset = 0;
    scenePage = 2;
    rigZoom = {};
    layout(1440, 880);
    frameIndex = 30;
    boneIndex = 0;
    renameBone = true;
    refreshTimeline();
    auto base = model.frames[0].bones[0];
    auto childBefore = worldBones(model.frames[30])[2];
    auto artBefore = compose(childBefore, transform(model.frames[30].sprites[0].pose));
    auto box = transformBox(previewFrame(30), rigRect());
    if (!box) {
        return 129;
    }
    POINT from{LONG(std::lround(box->center.X)), LONG(std::lround(box->center.Y))};
    POINT to{from.x + 24, from.y + 12};
    if (!beginDrag(from)) {
        return 130;
    }
    moveDrag(to);
    finishDrag(true);
    ReleaseCapture();
    auto moved = model.frames[30].bones[0];
    auto childAfter = worldBones(model.frames[30])[2];
    auto artAfter = compose(childAfter, transform(model.frames[30].sprites[0].pose));
    if (std::abs(artAfter.x - artBefore.x) < 1) {
        return 135;
    }
    if (std::abs(moved.x - base.x) < 1 || std::abs(childAfter.x - childBefore.x) < 1 ||
        !boneKeys[0].contains(30) || model.frames[0].bones[0].x != base.x) {
        return 131;
    }
    if (std::abs(model.frames[15].bones[0].x - (base.x + moved.x) / 2) > 0.01f) {
        return 132;
    }
    restoreHistory(false);
    if (std::abs(model.frames[30].bones[0].x - base.x) > 0.001f || frameIndex != 30) {
        return 133;
    }
    // Drag a child joint: its own rotation changes, without rotating the master.
    auto r = rigRect();
    auto oldWorld = worldBones(model.frames[30]);
    auto oldChild = model.frames[30].bones[2];
    auto oldArt = model.frames[30].sprites[0].pose;
    float scale = r.Width / model.width;
    POINT joint{LONG(std::lround(r.X + oldWorld[2].x * scale)),
                LONG(std::lround(r.Y + oldWorld[2].y * scale))};
    POINT rotated{joint.x + 40, joint.y};
    boneIndex = 2;
    renameBone = true;
    refreshTimeline();
    if (!beginDrag(joint) || !dragTarget || !dragTarget->bone || dragTarget->index != 2 ||
        dragTransform != 5 || !selectedTarget() || !selectedTarget()->bone ||
        selectedTarget()->index != 2) {
        return 136;
    }
    moveDrag(rotated);
    finishDrag(true);
    ReleaseCapture();
    auto newWorld = worldBones(model.frames[30]);
    auto newChild = model.frames[30].bones[2];
    if (std::abs(model.frames[30].bones[0].rotation - base.rotation) > 0.001f ||
        std::abs(newChild.rotation - oldChild.rotation) < 0.5f || oldChild.x != newChild.x ||
        oldChild.y != newChild.y) {
        return 137;
    }
    auto newArt = model.frames[30].sprites[0].pose;
    if (newArt.x != oldArt.x || newArt.y != oldArt.y || newArt.rotation != oldArt.rotation ||
        std::abs(newWorld[2].a - oldWorld[2].a) < 0.25f) {
        return 138;
    }
    if (std::abs(std::hypot(newWorld[2].x - newWorld[0].x, newWorld[2].y - newWorld[0].y) -
                 std::hypot(oldWorld[2].x - oldWorld[0].x, oldWorld[2].y - oldWorld[0].y)) >
        0.01f) {
        return 139;
    }
    restoreHistory(false);
    boneIndex = 0;
    renameBone = true;
    refreshTimeline();
    auto connectedBefore = worldBones(model.frames[30]);
    std::map<std::string, PointF> positions;
    for (std::size_t i = 0; i < model.bones.size(); ++i) {
        positions[model.bones[i].name] = {connectedBefore[i].x, connectedBefore[i].y};
    }
    connectSelectedRoots();
    auto connectedAfter = worldBones(model.frames[30]);
    if (std::count_if(model.bones.begin(), model.bones.end(),
                      [](const auto& b) { return b.parent == mag::noBone; }) != 1) {
        return 140;
    }
    for (std::size_t i = 0; i < model.bones.size(); ++i) {
        auto at = positions.at(model.bones[i].name);
        if (std::hypot(at.X - connectedAfter[i].x, at.Y - connectedAfter[i].y) > 0.01f) {
            return 141;
        }
    }
    restoreHistory(false);
    // Select attached artwork: its outline remains visible in Pose mode.
    spriteIndex = 0;
    renameBone = false;
    frameIndex = 30;
    refreshTimeline();
    auto attachedBox = transformBox(previewFrame(30), rigRect());
    if (!attachedBox || !attachedBox->offsetLocked) {
        return 142;
    }
    // Click opaque attached artwork away from its joint; retain the sprite as
    // the selection even though subsequent drags rotate the bone.
    spriteKeys[0][0] = mag::Pose{40, -30, 0, 80, 80, 1};
    mag::bakeTrack(model, {false, 0}, spriteKeys[0]);
    attachedBox = transformBox(previewFrame(30), rigRect());
    if (!attachedBox) {
        return 146;
    }
    POINT artPoint{LONG(std::lround(attachedBox->center.X)),
                   LONG(std::lround(attachedBox->center.Y))};
    clearObjectSelection();
    if (!beginDrag(artPoint) || !dragTarget || !dragTarget->bone || dragTarget->index != 2 ||
        !selectedTarget() || selectedTarget()->bone || selectedTarget()->index != 0) {
        return 147;
    }
    finishDrag(false);
    ReleaseCapture();
    // The first dropdown entry detaches a sprite without moving it in world space.
    auto bound =
        compose(worldBones(model.frames[30])[2], transform(model.frames[30].sprites[0].pose));
    wchar_t noBoneLabel[64]{};
    SendDlgItemMessageW(w, QuickBind, CB_GETLBTEXT, 0, reinterpret_cast<LPARAM>(noBoneLabel));
    if (std::wstring(noBoneLabel) != L"<no bone>") {
        return 148;
    }
    SendDlgItemMessageW(w, QuickBind, CB_SETCURSEL, 0, 0);
    SendMessageW(w, WM_COMMAND, MAKEWPARAM(QuickBind, CBN_SELCHANGE),
                 reinterpret_cast<LPARAM>(GetDlgItem(w, QuickBind)));
    auto unbound = transform(model.frames[30].sprites[0].pose);
    if (model.sprites[0].bone != mag::noBone ||
        std::hypot(bound.x - unbound.x, bound.y - unbound.y) > 0.01f ||
        std::abs(bound.a - unbound.a) > 0.01f) {
        return 149;
    }
    restoreHistory(false);
    if (model.sprites[0].bone != 2) {
        return 150;
    }
    POINT empty{rigView.left + 4, rigView.top + 4};
    SendMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(empty.x, empty.y));
    if (selectedTarget() || spriteIndex != -1 || boneIndex != -1 ||
        transformBox(previewFrame(30), rigRect())) {
        return 143;
    }
    // A neck endpoint must drive the body, not the head, while retaining neck
    // selection. Test with a separate body sprite and a head descendant.
    {
        auto original = model;
        auto originalBoneKeys = boneKeys, originalSpriteKeys = spriteKeys;
        auto originalMeshes = meshes;
        auto originalIK = ikTracks;
        model.bones = {{"body", mag::noBone}, {"neck", 0}, {"head", 1}, {"hip", 0},
                       {"knee", 3},           {"foot", 4}};
        model.sprites = {{"body art", 0, 0, {0, 0, 1, 1}, 0, 0},
                         {"head art", 0, 2, {0, 0, 1, 1}, 0, 0}};
        for (auto& f : model.frames) {
            f.bones = {mag::Pose{256, 256}, mag::Pose{0, -110}, mag::Pose{0, -70},
                       mag::Pose{0, 30},    mag::Pose{0, 55},   mag::Pose{0, 55}};
            f.sprites = {{0, mag::Pose{}}, {1, mag::Pose{}}};
        }
        meshes.clear();
        ikTracks.clear();
        captureKeys();
        clearObjectSelection();
        auto world = worldBones(model.frames[frameIndex]);
        auto area = rigRect();
        auto pt = [&](std::uint32_t i) {
            return POINT{LONG(std::lround(area.X + world[i].x * area.Width / model.width)),
                         LONG(std::lround(area.Y + world[i].y * area.Height / model.height))};
        };
        auto neck = pt(1);
        if (!beginDrag(neck) || !dragTarget || dragTarget->index != 0 || !selectedTarget() ||
            selectedTarget()->index != 1 || dragTransform != 1) {
            return 191;
        }
        moveDrag({neck.x + 35, neck.y});
        if (std::abs(dragPreview.rotation - dragOriginal.rotation) < 0.1f) {
            return 192;
        }
        finishDrag(false);
        ReleaseCapture();
        // Head tip must rotate its connector at the neck, not the master or its own top pivot.
        auto head = pt(2);
        if (!terminalArtworkEndpoint(2) || !beginDrag(head) || !dragTarget ||
            dragTarget->index != 1 || !selectedTarget() || selectedTarget()->index != 2 ||
            dragTransform != 1) {
            return 194;
        }
        auto rootBefore = model.frames[frameIndex].bones[0];
        auto headBefore = model.frames[frameIndex].bones[2];
        moveDrag({head.x + 35, head.y});
        if (std::abs(dragPreview.rotation - dragOriginal.rotation) < 0.1f ||
            model.frames[frameIndex].bones[0].rotation != rootBefore.rotation ||
            model.frames[frameIndex].bones[2].rotation != headBefore.rotation) {
            return 195;
        }
        finishDrag(false);
        ReleaseCapture();
        // The explicit Rotate mode still operates on the selected head joint locally.
        SendDlgItemMessageW(w, GizmoMode, CB_SETCURSEL, 1, 0);
        if (!beginDrag(head) || !dragTarget || dragTarget->index != 2 || dragTransform != 5) {
            return 196;
        }
        finishDrag(false);
        ReleaseCapture();
        SendDlgItemMessageW(w, GizmoMode, CB_SETCURSEL, 0, 0);
        // The IK chain's knee is still independent, even with a child foot.
        ikTracks[5][0] = mag::footTarget(model, model.frames[frameIndex], 5);
        if (bodyEndpoint(4) || !independentLimbJoint(4)) {
            return 193;
        }
        model = std::move(original);
        boneKeys = std::move(originalBoneKeys);
        spriteKeys = std::move(originalSpriteKeys);
        meshes = std::move(originalMeshes);
        ikTracks = std::move(originalIK);
        clearObjectSelection();
    }
    // Range deletion affects keys, never the rig definitions.
    boneIndex = 0;
    renameBone = true;
    frameIndex = 20;
    auto key = model.frames[20].bones[0];
    key.rotation = 0.5f;
    writeKey({true, 0}, key);
    frameIndex = 30;
    key.rotation = 1.0f;
    writeKey({true, 0}, key);
    key = model.frames[30].bones[1];
    key.rotation = 0.3f;
    writeKey({true, 1}, key);
    auto boneCount = model.bones.size(), spriteCount = model.sprites.size();
    timelineContext = true;
    dopeFirstRow = 0;
    dopeLastRow = 1;
    dopeFirstFrame = 20;
    dopeLastFrame = 30;
    deleteTimelineKeys();
    if (model.bones.size() != boneCount || model.sprites.size() != spriteCount ||
        boneKeys[0].contains(20) || boneKeys[0].contains(30) || boneKeys[1].contains(30) ||
        !boneKeys[0].contains(0)) {
        return 144;
    }
    restoreHistory(false);
    if (!boneKeys[0].contains(20) || !boneKeys[0].contains(30) || !boneKeys[1].contains(30) ||
        !timelineContext) {
        return 145;
    }
    boneIndex = 0;
    renameBone = true;
    frameIndex = 0;
    refreshTimeline();
    SendDlgItemMessageW(w, CurveType, CB_SETCURSEL, 0, 0);
    SendMessageW(w, WM_COMMAND, MAKEWPARAM(CurveType, CBN_SELCHANGE),
                 reinterpret_cast<LPARAM>(GetDlgItem(w, CurveType)));
    if (boneKeys[0].curve(0).ease != mag::Ease::SmoothBezier) {
        return 151;
    }
    frameIndex = 10;
    showFrame();
    if (SendDlgItemMessageW(w, CurveType, CB_GETCURSEL, 0, 0) != 0) {
        return 152;
    }
    smoothAnimation(true);
    if (boneKeys[0].curve(20).ease != mag::Ease::SmoothBezier) {
        return 153;
    }
    auto roundtrip = mag::decodeProject(mag::encodeProject(savedProject()));
    if (roundtrip.clips[roundtrip.active].animation.boneKeys[0].curve(20).ease !=
        mag::Ease::SmoothBezier) {
        return 154;
    }
    extendTimeline();
    if (model.frames.size() != 84 || frameIndex != 83) {
        return 134;
    }
    dopeMode = true;
    layout(1440, 880);
    beginDope({dopeView.left + 8, dopeView.top + 35});
    if (!timelineContext || dopeFirstRow != 0 || dopeLastRow != dopeRows() - 1 ||
        dopeFirstFrame != 0 || dopeLastFrame != 83) {
        return 157;
    }
    dopeStart = 0;
    dopeSpan = -1;
    syncTimelineScroll();
    beginDope({dopeView.left + 122, dopeView.top + 35});
    if (!dopeAllDrag || dopeFirstRow != 0 || dopeLastRow != dopeRows() - 1 || dopeFirstFrame != 0 ||
        dopeLastFrame != 0) {
        return 158;
    }
    moveDope({dopeView.right - 10, dopeView.top + 35});
    finishDope();
    ReleaseCapture();
    if (dopeLastRow != dopeRows() - 1 || dopeLastFrame != 83) {
        return 159;
    }
    // Copy a range across multiple tracks using the standard clipboard path.
    dopeFirstRow = 0;
    dopeLastRow = 1;
    dopeFirstFrame = dopeLastFrame = 20;
    frameIndex = 20;
    copySelection(false);
    if (dopeClipboard.size() != 2) {
        return 181;
    }
    frameIndex = 55;
    clearTimelineSelection();
    pasteSelection();
    if (!boneKeys[0].contains(55) || !boneKeys[1].contains(55) ||
        boneKeys[0].curve(55).ease != boneKeys[0].curve(20).ease) {
        return 182;
    }
    // Move the pasted key with a normal drag and keep its curve.
    frameIndex = 55;
    dopeFirstRow = dopeLastRow = 0;
    dopeFirstFrame = dopeLastFrame = 55;
    auto txAt = [&](int frame) {
        return dopeView.left + 122 +
               static_cast<int>(std::lround(double(frame) / (visibleSpan() - 1) *
                                            (dopeView.right - dopeView.left - 132)));
    };
    beginDope({txAt(55), dopeView.top + 57});
    if (!dopeMoving) {
        return 183;
    }
    moveDope({txAt(58), dopeView.top + 57});
    finishDope();
    ReleaseCapture();
    if (boneKeys[0].contains(55) || !boneKeys[0].contains(58)) {
        return 184;
    }
    // Long clips do not automatically compress the entire timeline to fit.
    dopeSpan = 0;
    model.frames.resize(600, model.frames.back());
    frameIndex = 599;
    syncTimelineScroll(true);
    if (visibleSpan() >= 600 || dopeStart <= 0) {
        return 185;
    }
    reset();
    model.bones = {{"master", mag::noBone}, {"hip", 0}, {"knee", 1}, {"foot", 2}};
    for (auto& f : model.frames) {
        f.bones = {mag::Pose{256, 130}, mag::Pose{}, mag::Pose{0, 70}, mag::Pose{0, 70}};
    }
    captureKeys();
    boneIndex = 3;
    renameBone = true;
    refreshLists();
    refreshTimeline();
    pinSelectedFoot();
    auto foot = sampledFoot(ikTracks.at(3), 0).value();
    frameIndex = 30;
    auto master = model.frames[30].bones[0];
    master.y += 25;
    writeKey({true, 0}, master);
    auto planted = mag::footTarget(model, previewFrame(30), 3);
    if (std::hypot(planted.x - foot.x, planted.y - foot.y) > 0.01f) {
        return 167;
    }
    auto stageRect = rigRect();
    float sc = stageRect.Width / model.width;
    POINT pin{LONG(std::lround(stageRect.X + foot.x * sc)),
              LONG(std::lround(stageRect.Y + foot.y * sc))};
    if (!beginFootDrag(pin)) {
        return 168;
    }
    moveFootDrag({pin.x + 8, pin.y});
    finishFootDrag(true);
    ReleaseCapture();
    if (!ikTracks.at(3).contains(30) || ikTracks.at(3).at(30)->x <= foot.x) {
        return 169;
    }
    restoreHistory(false);
    if (ikTracks.at(3).contains(30)) {
        return 170;
    }
    return 0;
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDPIAware();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX cc{sizeof(cc), ICC_BAR_CLASSES | ICC_HOTKEY_CLASS | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&cc);
    GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (GdiplusStartup(&token, &input, nullptr) != Ok) {
        return 1;
    }
    wchar_t appdata[32768]{};
    auto len = GetEnvironmentVariableW(L"LOCALAPPDATA", appdata, 32768);
    if (len > 0 && len < 32768) {
        std::error_code ec;
        auto folder = fs::path(appdata) / L"MonsterAnimatorG";
        fs::create_directories(folder, ec);
        if (!ec) {
            recoveryPath = folder / L"recovery.bin";
            preferencesPath = folder / L"editor.ini";
        }
    }
    loadPreferences();
    loadTextureRegistry();
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    darkBackground = CreateSolidBrush(RGB(29, 32, 39));
    darkInput = CreateSolidBrush(RGB(37, 42, 51));
    uiFont = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                         L"Segoe UI");
    headingFont = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH, L"Segoe UI");
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"MonsterAnimatorGWindow";
    if (!RegisterClassW(&wc)) {
        GdiplusShutdown(token);
        CoUninitialize();
        return 1;
    }
    HWND w = CreateWindowExW(0, wc.lpszClassName, L"MonsterAnimatorG 1.2 - Animation Studio",
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                             1440, 880, nullptr, nullptr, instance, nullptr);
    if (!w) {
        GdiplusShutdown(token);
        CoUninitialize();
        return 1;
    }
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args && argc == 3 && std::wstring_view(args[1]) == L"--smoke-test") {
        int code = 77;
        try {
            code = smokeTest(w, fs::path(args[2]));
        } catch (...) {
        }
        LocalFree(args);
        DestroyWindow(w);
        closeAudio();
        sheets.clear();
        DeleteObject(darkBackground);
        DeleteObject(darkInput);
        DeleteObject(uiFont);
        DeleteObject(headingFont);
        GdiplusShutdown(token);
        CoUninitialize();
        return code;
    }
    if (args) {
        LocalFree(args);
    }
    SetTimer(w, autosaveTimer, 60000, nullptr);
    ShowWindow(w, show == SW_SHOWNORMAL ? SW_SHOWMAXIMIZED : show);
    UpdateWindow(w);
    // Separate native process keeps network checks off the editor UI thread.
    launchUpdater(false);
    MSG msg{};
    BOOL result;
    while ((result = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
        if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) {
            wchar_t cls[32]{};
            GetClassNameW(GetFocus(), cls, 32);
            bool editing = lstrcmpiW(cls, L"Edit") == 0 || lstrcmpiW(cls, L"ComboBox") == 0 ||
                           lstrcmpiW(cls, L"ComboLBox") == 0;
            if (msg.wParam == VK_ESCAPE &&
                (footDrag >= 0 || meshDrag >= 0 || graphHandle || dragTarget || dragging ||
                 panning || dopeDrag || splitting || scrubbingTimeline)) {
                finishFootDrag(false);
                finishMeshEdit(false);
                finishCurveDrag(false);
                finishDrag(false);
                dragging = panning = dopeDrag = dopeMoving = splitting = scrubbingTimeline = false;
                dopeDelta = 0;
                ReleaseCapture();
                repaint();
                continue;
            }
            if (msg.wParam == VK_ESCAPE && !editing) {
                enterPoseMode();
                continue;
            }
            if (msg.wParam == VK_RETURN && editing) {
                int id = GetDlgCtrlID(GetFocus());
                int command = id == FrameCount || id == FPS ? Apply
                              : id == BezierX1 || id == BezierY1 || id == BezierX2 || id == BezierY2
                                  ? ApplyCurve
                              : id == CanvasW || id == CanvasH ? ApplyStage
                              : id == PosX || id == PosY || id == Angle || id == ScaleX ||
                                      id == ScaleY || id == Opacity
                                  ? SetKey
                                  : 0;
                if (command) {
                    SendMessageW(w, WM_COMMAND, MAKEWPARAM(command, BN_CLICKED), 0);
                    SetFocus(w);
                    continue;
                }
            }
            unsigned mods = ((GetKeyState(VK_CONTROL) & 0x8000) ? HOTKEYF_CONTROL : 0) |
                            ((GetKeyState(VK_SHIFT) & 0x8000) ? HOTKEYF_SHIFT : 0) |
                            ((GetKeyState(VK_MENU) & 0x8000) ? HOTKEYF_ALT : 0);
            if (!editing) {
                WORD value = hot(static_cast<unsigned>(msg.wParam), mods);
                int command = 0;
                for (const auto& k : shortcuts) {
                    if (k.key && k.key == value) {
                        command = k.command;
                        break;
                    }
                }
                if (!command && value == hot(VK_SPACE)) {
                    command = Play;
                }
                if (!command && value == hot('Z', HOTKEYF_CONTROL | HOTKEYF_SHIFT)) {
                    command = Redo;
                }
                if (command == DeleteObjectTool && timelineContext) {
                    // Never fall back to deleting a rig object when the timeline has focus.
                    if (!(msg.lParam & (1LL << 30))) {
                        SendMessageW(w, WM_COMMAND, MAKEWPARAM(DeleteKey, BN_CLICKED), 0);
                    }
                    continue;
                }
                if (command) {
                    if ((command == DeleteObjectTool || command == Play) &&
                        (msg.lParam & (1LL << 30))) {
                        continue;
                    }
                    auto child = GetDlgItem(w, command);
                    if (!child || IsWindowEnabled(child)) {
                        SendMessageW(w, WM_COMMAND, MAKEWPARAM(command, BN_CLICKED), 0);
                    }
                    continue;
                }
            }
        }
        if (!IsDialogMessageW(w, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    closeAudio();
    sheets.clear();
    DeleteObject(darkBackground);
    DeleteObject(darkInput);
    DeleteObject(uiFont);
    DeleteObject(headingFont);
    GdiplusShutdown(token);
    CoUninitialize();
    return result < 0 ? 1 : static_cast<int>(msg.wParam);
}
