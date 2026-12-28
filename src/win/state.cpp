#include "editor_internal.hpp"

namespace magwin {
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
std::string audioPath; // Session-only absolute WAV or MP3 path.
std::map<std::uint32_t, mag::KeyTrack> ikTracks;
int footDrag = -1;
mag::KeyTrack footBefore;
mag::Pose footStart, footPreview;
PointF footMouse{};
std::vector<mag::MeshBinding> meshes;
std::vector<mag::FollowBinding> follows;
std::string placementParent;
bool scrubbingTimeline = false;
int meshDrag = -1, meshVertex = -1;
float meshBrush = 0.5f;
bool meshChanged = false;
mag::MeshBinding meshOriginal;
HWND tooltipWindow = nullptr;
fs::path preferencesPath;
std::vector<std::wstring> recentProjects;
bool dopeMode = true, dopeDrag = false;
bool timelineContext = false, dopeAllDrag = false;
int dopeScroll = 0, dopeFirstRow = -1, dopeLastRow = -1, dopeFirstFrame = 0, dopeLastFrame = 0;
int dopeStart = 0, dopeSpan = 0, dopeDelta = 0;
bool dopeMoving = false;
std::vector<std::uint8_t> lastRecovery;
fs::path recoveryPath;
std::vector<DopeEntry> dopeClipboard;
bool clipboardSingleRow = false;
std::vector<std::uint32_t> groupVariants;
std::vector<Sheet> sheets;
fs::path projectDirectory, currentBinPath;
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
int dockMode = 0;
bool splitting = false, recropMode = false, darkTheme = true;
HBRUSH darkBackground = nullptr, darkInput = nullptr;
HWND mainWindow = nullptr;
bool renameBone = false, playing = false;
std::vector<mag::KeyTrack> boneKeys, spriteKeys;
std::chrono::steady_clock::time_point playbackStart;
int playbackFrame = 0;
ViewZoom atlasZoom, rigZoom;
std::vector<std::vector<std::uint8_t>> undoStack, redoStack;
std::optional<mag::Target> dragTarget;
mag::Pose dragOriginal, dragPreview;
PointF dragLocal;
Affine dragParent;
PointF dragHandleLocal{}, dragAnchorLocal{}, dragCenterLocal{};
int dragAxisX = 0, dragAxisY = 0;
float dragLastAngle = 0, dragAngleSum = 0;
bool panning = false, panAtlas = false;
POINT panLast{};
mag::KeyTrack keyClipboard;
std::optional<PointF> clipboardSpriteSize;
bool clipboardBone = false;
int graphHandle = 0;
GraphMap dragGraph;
mag::Curve graphOriginal;
bool graphChanged = false;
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
    {NextFrame, L"Next frame", hot(VK_RIGHT), hot(VK_RIGHT)},
    {GoToFrame, L"Go to frame", hot('G', HOTKEYF_CONTROL), hot('G', HOTKEYF_CONTROL)}};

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

} // namespace magwin
