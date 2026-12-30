#pragma once
// Shared internal editor state and interfaces. No runtime rig presets.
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

namespace magwin {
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
    ExportFrame,
    ExportPNG,
    ExportGIF,
    MeshEdit,
    MeshWeight,
    MeshWeightLabel,
    MeshReset,
    SelectionFilter,
    RelinkAtlas,
    EditMAAssetIds,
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
    PanelSprite,
    PanelBone,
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
    BoneAutoConnect,
    FollowBind,
    FollowClear,
    FollowAxis,
    FollowSource,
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
    ExportMA,
    SquashLabel,
    SmartTitle,
    SmartSelect,
    SmartName,
    SmartPreset,
    SmartParams,
    SmartX,
    SmartY,
    SmartAngle,
    SmartScaleX,
    SmartScaleY,
    SmartOpacity,
    SmartXLabel,
    SmartYLabel,
    SmartAngleLabel,
    SmartScaleXLabel,
    SmartScaleYLabel,
    SmartOpacityLabel,
    SmartHint,
    SmartNew,
    SmartLink,
    SmartValue,
    SmartValueLabel,
    SmartKey,
    SmartDeleteKey,
    SmartRemove,
    SmartDriverAxis,
    SmartDriverSpan,
    SmartDriverLabel,
    SmartDriverBind,
    SmartDriverClear,
    LastOpened,
    DefaultPose,
    BoundsLabel,
    BoundsX,
    BoundsY,
    BoundsW,
    BoundsH,
    BoundsApply,
    BoundsReset,
    SquashSlider,
    CheckUpdates,
    CleanBakedKeys,
    FrameJump,
    ResetTint,
    ParticleSettings,
    SpriteTint,
    RemoveTint,
    SpringPhysics,
    ExportMP4,
    ExportMedia,
    ImportMoho,
    ImportMsm,
    ExportMsm,
    GoToFrame,
    ClipBelow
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
struct Shortcut {
    int command;
    const wchar_t* name;
    WORD initial, key;
};
constexpr WORD hot(unsigned key, unsigned mods = 0) {
    return MAKEWORD(key, mods);
}
struct DopeEntry {
    mag::Target target;
    mag::KeyTrack keys;
    std::string name;
    mag::KeyTrack ik;
    std::map<std::size_t, std::vector<mag::MeshVertex>> deform;
    std::optional<PointF> spriteSize;
    std::map<std::size_t, float> dialKeys; // Nonempty for virtual smart-dial tracks.
};
struct ViewZoom {
    float zoom = 1, x = 0, y = 0;
};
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
struct TransformBox {
    mag::Target target;
    Affine parent, poseWorld;
    std::array<PointF, 8> handles, localHandles;
    PointF center, rotation, pivot;
};
inline constexpr UINT controlActive = 0x10000, controlPrimary = 0x20000, controlTab = 0x40000;

extern mag::Animation model;
extern mag::Project project;
extern mag::Waveform wave;
extern bool ikMode, audioOpen;
extern int dragTransform;
extern RECT waveView;
extern float bpm;
extern std::string audioPath;
extern std::map<std::uint32_t, mag::KeyTrack> ikTracks;
extern int footDrag;
extern mag::KeyTrack footBefore;
extern mag::Pose footStart, footPreview;
extern PointF footMouse;
extern std::vector<mag::MeshBinding> meshes;
extern std::vector<mag::FollowBinding> follows;
extern std::string placementParent;
extern bool scrubbingTimeline;
extern int meshDrag, meshVertex;
extern float meshBrush;
extern bool meshChanged;
extern mag::MeshBinding meshOriginal;
extern HWND tooltipWindow;
extern fs::path preferencesPath;
extern std::vector<std::wstring> recentProjects;
extern bool dopeMode, dopeDrag;
extern bool timelineContext, dopeAllDrag;
extern int dopeScroll, dopeFirstRow, dopeLastRow, dopeFirstFrame, dopeLastFrame;
extern int dopeStart, dopeSpan, dopeDelta;
extern bool dopeMoving;
inline constexpr UINT_PTR autosaveTimer = 2;
extern std::vector<std::uint8_t> lastRecovery;
extern fs::path recoveryPath;
extern std::vector<DopeEntry> dopeClipboard;
extern bool clipboardSingleRow;
extern std::vector<std::uint32_t> groupVariants;
extern std::vector<Sheet> sheets;
extern fs::path projectDirectory, currentBinPath;
extern std::map<std::string, fs::path> localTextures, knownTextures;
extern int atlasIndex, spriteIndex, boneIndex, frameIndex;
extern bool boneMode, placeMode, dragging, dirty;
extern POINT dragStart, dragEnd;
extern RECT atlasView, rigView, graphView, dopeView, splitter;
extern float splitRatio, previewSpeed;
extern int inspectorPage, scenePage, timelineHeight, splitKind;
extern int inspectorOffset, inspectorMax;
extern bool layoutBusy, poseLayoutBone;
extern RECT timelineDivider, scenePane, inspectorPane, timelinePane;
extern bool showSheet;
extern HFONT uiFont, headingFont;
extern int dockMode;
extern bool splitting, recropMode, darkTheme;
extern HBRUSH darkBackground, darkInput;
extern HWND mainWindow;
extern bool renameBone, playing;
extern std::vector<mag::KeyTrack> boneKeys, spriteKeys;
extern std::chrono::steady_clock::time_point playbackStart;
extern int playbackFrame;
inline constexpr UINT_PTR playbackTimer = 1;
inline constexpr UINT_PTR audioImportTimer = 3;
inline constexpr float pi = 3.14159265358979323846f;
extern ViewZoom atlasZoom, rigZoom;
extern std::vector<std::vector<std::uint8_t>> undoStack, redoStack;
extern std::optional<mag::Target> dragTarget;
extern mag::Pose dragOriginal, dragPreview;
extern PointF dragLocal;
extern Affine dragParent;
extern PointF dragHandleLocal, dragAnchorLocal, dragCenterLocal;
extern int dragAxisX, dragAxisY;
extern float dragLastAngle, dragAngleSum;
extern bool panning, panAtlas;
extern POINT panLast;
extern mag::KeyTrack keyClipboard;
extern std::optional<PointF> clipboardSpriteSize;
std::optional<PointF> spriteVisualSize(mag::Target target, std::size_t frame,
                                       const std::optional<mag::Pose>& pose);
void preserveSpriteSize(mag::Target target, std::size_t frame, mag::KeyTrack& copied,
                        const std::optional<PointF>& size);
extern bool clipboardBone;
extern int graphHandle;
extern GraphMap dragGraph;
extern mag::Curve graphOriginal;
extern bool graphChanged;
extern Shortcut shortcuts[23];

void enterPoseMode();
mag::Frame previewFrame(std::size_t frame);
void layout(int w, int h);
void syncTimelineScroll(bool follow = false);
int visibleSpan();
void copyDope(bool singleFrame = false);
void pasteDope();
void relayout();
PointF canvasPoint(POINT point);

bool rigOffsets();
Affine compose(const Affine& p, const Affine& q);
Affine transform(const mag::Pose& p);
std::wstring wide(const std::string& str);
std::string utf8(const std::wstring& str);
std::wstring textOf(int id);
void set(int id, const std::wstring& text);
void status(const std::wstring& text);
COLORREF uiBackground();
COLORREF uiText(bool enabled = true);
void paintControl(HDC dc, RECT r, const std::wstring& text, UINT state, bool checkbox = false,
                  bool checked = false);
LRESULT CALLBACK hoverProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR);
LRESULT CALLBACK checkProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR);
LRESULT CALLBACK darkSliderProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR kind);
void applyTheme();
bool isWorkspaceTab(int id);
bool isActiveTab(int id);
void refreshTabPaint();
void repaint();
HWND add(int id, const wchar_t* cls, const wchar_t* title, DWORD style = 0, DWORD ex = 0);
void move(int id, int x, int y, int w, int h);
void label(int id, const wchar_t* text);
void button(int id, const wchar_t* text);
void edit(int id, const wchar_t* text, bool numeric = false);
void list(int id);
void listAdd(int id, const std::wstring& s);
int selection(int id);
std::vector<mag::Target> selectedSpriteTargets();
void hideSelectedSprites();
void writeSpriteBatch(const std::vector<std::pair<mag::Target, mag::Pose>>& poses);
std::vector<std::pair<mag::Target, mag::Pose>> groupSpriteTransform(float angle, float sx,
                                                                    float sy);
void updateList(int id, const std::vector<std::wstring>& entries, int selected, bool combo = false);
void refreshLists();
std::optional<mag::Target> selectedTarget();
mag::KeyTrack& track(mag::Target target);
void captureKeys();
std::size_t repairImportedKeys(mag::Project& p);
mag::Project savedProject();
std::vector<std::uint8_t> snapshot();
void pushHistory(std::vector<std::vector<std::uint8_t>>& stack, std::vector<std::uint8_t> data);
void remember();
void clearHistory();
void refreshHistory();
std::wstring decimal(float v);
void closeAudio();
void shutdownAudio();
void pollAudioImport();
bool audioImportPending();
fs::path preparedAudioPath();
void playAudio();
void refreshInspector();
std::vector<mag::SmartControl>& smartControls();
void refreshSmartUI();
void smartPresetChanged();
void smartNew(bool link);
void smartKey();
void smartDeleteKey();
void smartRemove();
void smartBindDriver(bool clear);
bool smartTranslationDriver(std::uint32_t bone);
bool smartPhysicalDriver(std::uint32_t bone);
void smartSlider(UINT code, UINT position);
void smartAutoEdit();
void smartFieldsChanged();
bool smartTransformMode();
void clearSmartPreview();
mag::Frame smartPreviewFrame(std::size_t frame);
void refreshTicks();
void enterPoseMode();
void updateCanvasTitle();
void showFrame();
void pausePlayback();
void startPlayback();
void tickPlayback();
void refreshTimeline();
void refreshSettings();
bool discard();
void refreshRecent();
void showRecentMenu();
void addRecent(const fs::path& path);
void savePreferences();
void loadPreferences();
void refreshClips();
void reset();
bool pick(wchar_t (&path)[32768], const wchar_t* filter, const wchar_t* ext, bool save);
std::string texturePath(const fs::path& path);
fs::path textureRegistry();
void loadTextureRegistry();
void rememberTexture(const std::string& name, const fs::path& file);
fs::path findTextureNear(const fs::path& folder, const std::string& name);
fs::path embeddedTexture(const std::string& path);
fs::path resolveTexture(const std::string& name);
Sheet readSheet(const fs::path& path);
void reloadSheets(bool promptMissing = false);
enum class TextureRepair { Ask, Cancel, ScaleImage, ResizeCanvas, Browse };
bool relinkAtlasPath(std::size_t index, const fs::path& path,
                     TextureRepair repair = TextureRepair::Ask, const fs::path& destination = {});
void importSheetPath(const fs::path& input);
void relinkAtlas();
void importSheet();
void loadClipAudio();
void activateClip(std::uint32_t index, bool keepWorkspace = false, bool promptMissing = false);
void switchClip(std::uint32_t index, bool promptMissing = false);
void addClip(bool duplicate);
void toggleDefaultPose();
void renameClip();
void removeClip();
void appendClips();
void openProjectPath(const fs::path& path);
void importBin();
void importMoho();
void importMsm();
void exportMsmBin();
void openMsmPath(const fs::path& path, bool interactive = true);
void openMohoPath(const fs::path& path, bool interactive = true);
std::uint32_t number(int id, std::uint32_t limit);
void applyStageSize();
void applySettings();
void extendTimeline();
void exportBin();
void exportMA();
void editMAAssetIds();
RectF fitted(const RECT& r, float w, float h);
RectF zoomed(RectF r, const ViewZoom& z);
RectF rigRect();
RectF atlasRect();
PointF atlasPoint(POINT p);
bool contains(const RectF& r, POINT p);
bool canCrop();
std::optional<mag::Crop> resizedCrop();
void trimExisting();
void createSprite();
std::vector<Affine> worldBones(const mag::Frame& f);
bool autoConnectBones();
void editFX(int id);
void editSpringPhysics();
void invalidateSpringPreview();
void addClipGuide();
void createBone(POINT point, bool independent = false);
void writeKey(mag::Target target, std::optional<mag::Pose> pose);
void flipSelected(bool horizontal);
float fieldFloat(int id, float lower, float upper);
void applyRotationLimits();
mag::Curve readCurve();
mag::Curve graphCurve();
GraphMap graphMap(const mag::Curve& curve);
bool beginCurveDrag(POINT point);
void moveCurveDrag(POINT point);
void importAudioPath(const fs::path& path);
void importAudio();
void importDropped(const fs::path& path);
float tempoMultiplier();
void setTempo();
int snapFrame(int index);
void setCurve();
void smoothAnimation(bool wholeClip);
void cleanBakedKeys();
void finishCurveDrag(bool commit);
void copyRange();
void swapSprite();
void applyGroup();
void copySelection(bool all);
void pasteSelection();
void duplicateSelected();
void reorderSelected(bool forward, bool extreme = false);
void setPivot();
void setKey();
void deleteKey();
void seekKey(bool forward);
void setFollow(bool clear);
void attachSprite();
std::optional<mag::Pose> sampledFoot(const mag::KeyTrack& keys, std::size_t frame);
void pinSelectedFoot(std::optional<PointF> position = {});
void applyIK(POINT point);
bool beginFootDrag(POINT p);
void moveFootDrag(POINT point);
void finishFootDrag(bool commit);
void flipFootBend();
void releaseIK();
mag::Frame previewFrame(std::size_t frame);
void syncRig();
void toggleLink();
void placeSprite(POINT point);
void bindSelectedMesh();
void clearSelectedMesh();
PointF canvasPoint(POINT point);
int selectedMesh();
int selectedMesh();
const mag::SpritePose* visibleSprite(const mag::Frame& f, std::uint32_t id);
void moveMeshEdit(POINT p);
bool beginMeshEdit(POINT p);
void finishMeshEdit(bool commit);
void resetMeshWeights();
void mirrorCurrent();
void retargetCurrent();
void connectSelectedRoots();
void applyStructure(bool reparent);
void renameSelected();
void restoreHistory(bool redo);
PointF canvasPoint(POINT p);
PointF localPoint(mag::Target target, POINT p);
void setPreviewPose(mag::Target target, const mag::Pose& p);
bool opaqueAt(const mag::Sprite& s, float u, float v);
bool hitMesh(const mag::Frame& frame, const mag::SpritePose& entry, const mag::MeshBinding& mesh,
             PointF p);
std::optional<TransformBox> transformBox(const mag::Frame& frame, const RectF& r);
int hitTransform(const TransformBox& box, POINT point);
mag::Pose resizePose(const mag::Pose& original, PointF handle, PointF anchor, int axisX, int axisY,
                     PointF delta, bool uniform);
void drawTransformBox(Graphics& g, const TransformBox& box);
bool independentLimbJoint(std::uint32_t joint);
bool bodyEndpoint(std::uint32_t joint);
bool terminalArtworkEndpoint(std::uint32_t joint);
bool beginDrag(POINT point, bool manualBoneMove = false);
void moveDrag(POINT point);
void finishDrag(bool commit);
void checker(Graphics& g, const RectF& r);
int dopeRows();
int transformRows();
mag::Target rowTarget(int row);
int dopeVisible();
int dopeRow(POINT p);
int visibleSpan();
void syncTimelineScroll(bool follow);
int dopeFrame(POINT p);
void clearTimelineSelection();
void clearObjectSelection();
void beginDope(POINT p, bool additive = false);
void moveDope(POINT p);
void finishDope();
void deleteTimelineKeys();
void copyDope(bool singleFrame);
void pasteDope();
void drawDope(Graphics& g);
void drawGraph(Graphics& g);
void drawWave(Graphics& g);
const mag::MeshBinding* meshFor(const mag::Sprite& s);
void drawWeighted(Graphics& g, const mag::Frame& frame, const mag::SpritePose& entry,
                  const mag::MeshBinding& mesh, Bitmap* bitmap, ImageAttributes& attr, float x,
                  float y, float scale);
void renderClean(Graphics& g, const mag::Frame& frame, std::size_t sampleIndex = 0);
fs::path sequenceFile(const fs::path& output, std::size_t frame);
void exportFrameTo(const fs::path& output, std::size_t sampleIndex, unsigned resolution = 0);
void exportImagesTo(const fs::path& output, bool gif);
void exportMp4To(const fs::path& output, unsigned resolution = 0, unsigned quality = 0,
                 bool audio = true);
void showExportSettings();
void drawMeshOverlay(Graphics& g, const mag::Frame& frame, RectF r, float scale);
void draw(HDC dc, HRGN invalid = nullptr);
void layout(int w, int h);
void autoSave();
void recoverProject();
void setupMenus();
void setupTooltips();
INT_PTR CALLBACK shortcutDialog(HWND w, UINT msg, WPARAM wp, LPARAM lp);
void configureShortcuts();
void createUI();
void launchUpdater(bool manual);
LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp);
int smokeTest(HWND w, const fs::path& fixture);
} // namespace magwin
