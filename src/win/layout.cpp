#include "editor_internal.hpp"

namespace magwin {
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
    bool visible[ExportMedia - NewFile + 1]{};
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
        if (id >= NewFile && id <= ExportMedia) {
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
    // Leave room for the ruler, All row, one complete track, scrollbar and optional audio.
    int minimum = wave.peaks.empty() ? 186 : 219;
    int timeline = std::clamp(timelineHeight, minimum, std::max(minimum, h - top - 308));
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
    // Heading, tabs, footer and at least one selectable list row.
    int sceneReserve = scenePage == 1 ? 191 : 157;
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
    tool(LastOpened, 94);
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
    x += 6;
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
    updateCanvasTitle();
    set(ShowSheet, showSheet ? L"Hide sheet" : L"Show sheet");
    int sy = top + 26 + sheetHeight + (showSheet ? 8 : 0), bw = (browser - 8) / 3;
    p(SceneTextures, bx, sy, bw, 26);
    p(SceneSprites, bx + bw + 4, sy, bw, 26);
    p(SceneBones, bx + 2 * bw + 8, sy, browser - 2 * bw - 8, 26);
    int ly = sy + 32, foot = scenePage == 1 ? 94 : 60;
    int lh = std::max(24, bottom - ly - foot);
    p(scenePage == 0 ? AtlasList : scenePage == 1 ? SpriteList : BoneList, bx, ly, browser, lh);
    if (scenePage == 0) {
        p(EditMAAssetIds, bx, bottom - 58, browser, 27);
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
        p(BoneAutoConnect, bx, bottom - 55, browser, 24);
        p(BoneParentSelect, bx, bottom - 27, browser, 220);
    }
    // Inspector pages. The scene lists remain available on the other side.
    int ix = right + 8, iw = side - 34, half = (iw - 6) / 2;
    p(PanelTitle, ix, top - 2, iw, 24);
    const int tabs[] = {PanelPose,  PanelSprite, PanelBone, PanelRig,
                        PanelCurve, PanelMesh,   PanelClip, PanelSetup};
    const int tabWidth = (iw - 12) / 4;
    for (int i = 0; i < 8; ++i) {
        p(tabs[i], ix + (i % 4) * (tabWidth + 4), top + 25 + (i / 4) * 29,
          i % 4 == 3 ? iw - 3 * (tabWidth + 4) : tabWidth, 25);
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
        if (renameBone) {
            pair(ParticleSettings, SpringPhysics);
        } else {
            pair(SpriteTint, RemoveTint);
        }
        lab(SquashLabel);
        one(SquashSlider);
        if (!renameBone) {
            pair(FlipHorizontal, FlipVertical);
            lab(QuickBindLabel);
            p(QuickBind, ix, y, iw - 81, 320);
            p(UnbindSprite, ix + iw - 75, y, 75, 27);
            y += 34;
            pair(HideKey, DuplicateSprite);
        } else {
            one(PinFoot);
        }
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
        one(CopyRange);
        break;
    case 2: // Dials
        lab(SmartTitle);
        combo(SmartSelect);
        lab(SmartValueLabel);
        one(SmartValue);
        one(SmartDeleteKey);
        one(SmartName);
        combo(SmartPreset);
        lab(SmartHint, 38);
        if (smartTransformMode()) {
            twoFields(SmartX, SmartY, SmartXLabel, SmartYLabel);
            twoFields(SmartAngle, SmartOpacity, SmartAngleLabel, SmartOpacityLabel);
            twoFields(SmartScaleX, SmartScaleY, SmartScaleXLabel, SmartScaleYLabel);
        } else {
            one(SmartParams);
        }
        pair(SmartNew, SmartLink);
        one(SmartRemove);
        lab(SmartDriverLabel, 38);
        combo(SmartDriverAxis);
        one(SmartDriverSpan);
        pair(SmartDriverBind, SmartDriverClear);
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
        pair(LinkRig, SyncRig);
        one(ExportMA);
        one(ExportMedia);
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
    case 6: // Sprites
        pair(SpriteTint, RemoveTint);
        lab(BindingLabel, 35);
        lab(QuickBindLabel);
        p(QuickBind, ix, y, iw - 81, 320);
        p(UnbindSprite, ix + iw - 75, y, 75, 27);
        y += 34;
        lab(FollowLabel, 35);
        combo(FollowSource);
        combo(FollowAxis);
        pair(FollowBind, FollowClear);
        pair(FlipHorizontal, FlipVertical);
        pair(HideKey, DuplicateSprite);
        lab(PivotLabel);
        pair(PivotX, PivotY);
        one(ApplyPivot);
        pair(Recrop, TrimExisting);
        lab(BoundsLabel);
        pair(BoundsX, BoundsY);
        pair(BoundsW, BoundsH);
        pair(BoundsApply, BoundsReset);
        lab(ExpressionSection);
        combo(GroupSelect);
        one(GroupApply);
        lab(RangeLabel);
        pair(RangeFirst, RangeLast);
        one(SwapSprite);
        one(DeleteObjectTool);
        break;
    case 7: // Bones
        lab(ParentLabel);
        pair(ParentField, ReparentTool);
        one(ConnectRoots);
        lab(FootHint, 38);
        pair(ParticleSettings, SpringPhysics);
        one(PinFoot);
        pair(IKFlip, IKRelease);
        lab(LimitLabel);
        pair(RotationMin, RotationMax);
        one(LimitApply);
        one(DeleteObjectTool);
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
    tx += 6;
    t(PrevKey, 68);
    t(NextKey, 68);
    tx += 6;
    t(DopeToggle, 92);
    if (dopeMode) {
        t(TimelineFit, 68);
    }
    int settingsX = std::max(tx + 8, right - 335);
    p(FramesLabel, settingsX, ty + 3, 45, 24);
    p(FrameCount, settingsX + 47, ty, 59, 28);
    p(FPSLabel, settingsX + 113, ty + 3, 30, 24);
    p(FPS, settingsX + 145, ty, 43, 28);
    p(Apply, settingsX + 194, ty, 58, 28);
    p(ExtendTimeline, settingsX + 258, ty, 67, 28);
    int line = ty + 34;
    p(CopyKey, margin, line, 72, 24);
    p(CopyTrack, margin + 76, line, 82, 24);
    p(PasteKeys, margin + 162, line, 60, 24);
    int ox = margin + 234;
    if (dopeMode) {
        p(DopeCopy, ox, line, 88, 24);
        p(DopePaste, ox + 92, line, 88, 24);
        ox += 192;
    }
    p(OnionPrev, ox, line, 71, 24);
    p(OnionNext, ox + 74, line, 71, 24);
    p(OnionLabel, ox + 148, line + 2, 33, 20);
    p(OnionStep, ox + 182, line, 39, 24);
    p(FrameJump, right - 145, line, 66, 24);
    p(FrameLabel, right - 75, line + 2, 68, 22);
    int content = line + 29;
    int tail = h - 36;
    waveView = {};
    if (!wave.peaks.empty()) {
        waveView = {margin, tail - 29, right - 8, tail};
        tail -= 33;
    }
    dopeView = {};
    if (dopeMode) {
        p(DefaultPose, margin, content, 118, 22);
        p(Timeline, margin + 122, content, right - margin - 130, 22);
        dopeView = {margin, content + 23, right - 8, std::max(content + 49, tail - 18)};
        p(TimelineScroll, margin + 122, dopeView.bottom, right - margin - 130, 17);
        syncTimelineScroll();
    } else {
        p(DefaultPose, margin, content, 118, 28);
        p(Timeline, margin + 122, content, right - margin - 130, 28);
    }
    set(DopeToggle, dopeMode ? L"Hide tracks" : L"Show tracks");
    p(Status, margin, h - 27, w - 20, 24);
    for (int id = NewFile; id <= ExportMedia; ++id) {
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
                       {LastOpened, L"Last opened..."},
                       {ExportBin, L"&Save BIN..."},
                       {ExportMA, L"Export to MA..."},
                       {ExportMsm, L"Export My Singing Monsters BIN..."},
                       {0, L""},
                       {ImportSheet, L"Import &PNG..."},
                       {ImportMoho, L"Import Moho project..."},
                       {ImportMsm, L"Import My Singing Monsters BIN..."},
                       {ImportClips, L"Add BIN clips..."},
                       {AudioImport, L"Import audio..."},
                       {0, L""},
                       {ExportMedia, L"&Export..."},
                       {Recover, L"Recover project"}});
    section(L"&Edit", {{Undo, L"Undo"},
                       {Redo, L"Redo"},
                       {0, L""},
                       {CopyKey, L"Copy key"},
                       {CopyTrack, L"Copy track"},
                       {PasteKeys, L"Paste keys"},
                       {0, L""},
                       {DuplicateSprite, L"Duplicate sprite"},
                       {FlipHorizontal, L"Flip sprite horizontally"},
                       {FlipVertical, L"Flip sprite vertically"},
                       {0, L""},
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
                            {Stop, L"Stop"},
                            {0, L""},
                            {PlaceTool, L"Pose tool"},
                            {PrevFrame, L"Previous frame"},
                            {NextFrame, L"Next frame"},
                            {GoToFrame, L"Go to frame..."},
                            {0, L""},
                            {ExtendTimeline, L"Add one second"},
                            {Apply, L"Apply timeline settings"},
                            {0, L""},
                            {SetKey, L"Set key"},
                            {DeleteKey, L"Delete key\tShift+Del"},
                            {CleanBakedKeys, L"Clean redundant keyframes"},

                            {0, L""},
                            {NewClip, L"New clip"},
                            {DuplicateClip, L"Clone clip"},
                            {MirrorClip, L"Mirror clip"},
                            {Retarget, L"Retarget animation..."}});
    section(L"E&ffects", {{ParticleSettings, L"Bone particles..."},
                          {SpringPhysics, L"Spring physics..."},
                          {ClipBelow, L"Clip below selected bone"},
                          {0, L""},
                          {SpriteTint, L"Set sprite color..."},
                          {ResetTint, L"Key white (reset tint)"},
                          {RemoveTint, L"Delete color key"}});
    section(L"&Assets", {{ImportSheet, L"Import PNG from any folder..."},
                         {RelinkAtlas, L"Relink selected texture..."},
                         {EditMAAssetIds, L"Roblox texture IDs..."},
                         {RefreshAssets, L"Reload textures"}});
    section(L"&View", {{ApplyStage, L"Apply stage size"},
                       {ResetZoom, L"Fit views"},
                       {TimelineFit, L"Fit time"},
                       {DopeToggle, L"Toggle dope sheet"},
                       {ShowSheet, L"Toggle sprite sheet"},
                       {PanelPose, L"Pose inspector"},
                       {PanelCurve, L"Easing inspector"},
                       {PanelRig, L"Dials inspector"},
                       {PanelSprite, L"Sprite inspector"},
                       {PanelBone, L"Bone inspector"},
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
        {RelinkAtlas, L"Select a texture and locate its PNG. If dimensions differ, resize the "
                      L"image or canvas in MAG."},
        {CropTool, L"Drag a rectangle on the sprite sheet to create a sprite."},
        {Recrop, L"Drag an edge or corner on the sheet to adjust the crop. Esc exits."},
        {BoneTool, L"Click successive points to extend a bone chain. Click an existing joint "
                   L"to branch or choose None (root) to start a separate chain."},
        {Attach, L"Bind selected sprite to selected bone; choose No parent to unbind."},
        {SpriteList,
         L"Ctrl-click to toggle sprites; Shift-click to select a range. Use Hide Key or "
         L"Opacity + Set Key to edit all selected sprites."},
        {LayerFront, L"Move selected sprite to the front of all other sprites."},
        {LayerBottom, L"Move selected sprite behind all other sprites."},
        {LayerForward, L"Move sprite one layer forward (Ctrl+Up)."},
        {LayerBack, L"Move sprite one layer backward (Ctrl+Down)."},
        {DeleteObjectTool,
         L"Delete selected sprite or bone. Delete on the timeline removes keys instead."},
        {FrameJump, L"Enter jumps to this frame. Escape cancels."},
        {ParticleSettings,
         L"Emit copies of a sprite from this bone. Hidden source sprites work too."},
        {SpriteTint, L"Key the color of all selected sprites. White preserves original colors."},
        {RemoveTint, L"Delete color keys at this frame without changing pose keys."},
        {PrevKey, L"Previous pose or color key."},
        {NextKey, L"Next pose or color key."},
        {DeleteKey, L"Delete timeline selection or current animation key (Shift+Delete)."},
        {ExtendTimeline, L"Add one second of frames and move the playhead to the end."},
        {Apply, L"Apply total frames and FPS. Enter also applies these fields."},
        {ConnectRoots, L"Select the main body root. Connect every other root while retaining the "
                       L"current pose. Undoable."},
        {SmartNew, L"Create a generic action dial for the selected bone or multiple sprites."},
        {SmartLink, L"Add or replace actions for all selected objects on the current dial."},
        {SmartValue, L"0 = neutral, 100 = full action. Changes automatically record a key."},
        {SmartParams, L"Transform: X,Y,degrees,scale X/Y,opacity. Capture: two frame numbers. "
                      L"Visible interval: start/end percentages. Sequence: no values needed."},
        {QuickBind,
         L"Select <no bone> to detach, or a bone to attach. Keeps the current world pose."},
        {UnbindSprite,
         L"Detach the selected sprite from its bone without moving its current pose."},
        {PlaceTool, L"Return to normal posing (V or Escape). Drag to key transforms; Ctrl-resize "
                    L"from the center, Shift-resize proportionally."},
        {BoneParentSelect,
         L"Choose a chain's starting parent. With Auto-connect on, new joints advance it."},
        {FollowBind, L"Choose a source bone and axis; X-only keeps the shadow on the ground."},
        {FollowClear, L"Remove translation follow while retaining the current position."},
        {MeshFirst, L"First influencing bone index (1-based). For a manual smooth warp both "
                    L"indices may match."},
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
        {SelectionFilter, L"Sprites only: edit artwork independently of its bone. Bones only: pose "
                          L"the rig. Select all: joints take priority when overlapping."},
        {AudioImport, L"Reference audio (session only)."},
        {LinkRig, L"Share rig definitions with other linked clips."},
        {SpeedSelect,
         L"Additional preview speed multiplier, on top of BPM / 120. Authored FPS is unchanged."},
        {ApplyTempo, L"Set target BPM. 120 = 1x playback, 60 = 0.5x, 180 = 1.5x."},
        {ShortcutSettings, L"Change keyboard shortcuts; settings saved locally."},
        {LimitApply, L"Bake rotation limits into authored keys (not live constraints)."},
        {Recover, L"Open the latest autosaved recovery BIN."},
        {ExportMA, L"Copy the current clip as Roblox Monster Animator JSON. Bakes IK and follows."},
        {ExportMedia, L"Export MP4, GIF, PNG, PNG sequence or BIN with format settings."}};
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
                             std::pair{PanelRig, L"Dials"}, std::pair{PanelMesh, L"Mesh"},
                             std::pair{PanelClip, L"Clip"}, std::pair{PanelSetup, L"Setup"},
                             std::pair{PanelSprite, L"Sprites"}, std::pair{PanelBone, L"Bones"}}) {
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
    label(SmartTitle, L"SMART BONES / ACTION DIALS");
    add(SmartSelect, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL);
    edit(SmartName, L"");
    add(SmartPreset, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    for (auto name : {L"Transform offsets", L"Capture poses", L"Show sprite", L"Hide sprite",
                      L"Visible interval", L"Sprite sequence"}) {
        SendDlgItemMessageW(mainWindow, SmartPreset, CB_ADDSTRING, 0,
                            reinterpret_cast<LPARAM>(name));
    }
    SendDlgItemMessageW(mainWindow, SmartPreset, CB_SETCURSEL, 0, 0);
    label(SmartHint, L"Select a sprite or bone. New creates a dial; Link adds a target.");
    edit(SmartParams, L"");
    label(SmartXLabel, L"X offset");
    label(SmartYLabel, L"Y offset");
    label(SmartAngleLabel, L"Rotation (deg)");
    label(SmartOpacityLabel, L"Opacity offset");
    label(SmartScaleXLabel, L"Width multiplier");
    label(SmartScaleYLabel, L"Height multiplier");
    edit(SmartX, L"0");
    edit(SmartY, L"0");
    edit(SmartAngle, L"0");
    edit(SmartOpacity, L"0");
    edit(SmartScaleX, L"1");
    edit(SmartScaleY, L"1");
    button(SmartNew, L"New dial");
    button(SmartLink, L"Link selected");
    label(SmartValueLabel, L"Action: 0%");
    add(SmartValue, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP);
    SendDlgItemMessageW(mainWindow, SmartValue, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    button(SmartDeleteKey, L"Delete key");
    button(SmartRemove, L"Remove dial");
    label(SmartDriverLabel, L"Bone driver (optional)");
    add(SmartDriverAxis, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
    for (auto name : {L"Local X movement", L"Local Y movement", L"Local rotation (degrees)"}) {
        SendDlgItemMessageW(mainWindow, SmartDriverAxis, CB_ADDSTRING, 0,
                            reinterpret_cast<LPARAM>(name));
    }
    SendDlgItemMessageW(mainWindow, SmartDriverAxis, CB_SETCURSEL, 0, 0);
    edit(SmartDriverSpan, L"100");
    button(SmartDriverBind, L"Use selected bone");
    button(SmartDriverClear, L"Unlink driver");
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
    button(AudioImport, L"Import audio");
    button(AudioClear, L"Clear audio");
    label(AudioLabel, L"No audio");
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
    for (auto n : {L"Mesh editing off", L"Move vertices", L"Paint weights", L"Animate vertices"}) {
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
    button(EditMAAssetIds, L"Roblox IDs...");
    button(RefreshAssets, L"Reload textures");
    button(ShortcutSettings, L"Shortcuts");
    button(MirrorClip, L"Mirror clip");
    button(Retarget, L"Retarget BIN");
    button(ExportMA, L"Export to MA");
    button(ExportMedia, L"Export...");
    add(RecentSelect, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL);
    button(OpenRecent, L"Open recent");
    button(LastOpened, L"Recent...");
    refreshRecent();
    button(Recrop, L"Edit crop");
    label(BoundsLabel, L"Bounds X / Y, width / height (pivot-local)");
    edit(BoundsX, L"0");
    edit(BoundsY, L"0");
    edit(BoundsW, L"1");
    edit(BoundsH, L"1");
    button(BoundsApply, L"Set bounds");
    button(BoundsReset, L"Auto bounds");
    button(DefaultPose, L"Default pose");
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
    for (auto n : {L"Pose", L"Rotate", L"Scale", L"Rig offsets", L"Move"}) {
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
    add(BoneAutoConnect, L"BUTTON", L"Auto-connect bones", WS_TABSTOP | BS_AUTOCHECKBOX);
    CheckDlgButton(mainWindow, BoneAutoConnect, BST_CHECKED);
    add(FollowSource, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP);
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
    button(FollowBind, L"Apply follow");
    button(FollowClear, L"Clear follow");
    label(NameLabel, L"Selected name");
    edit(NameField, L"");
    button(Rename, L"Rename");
    button(Attach, L"Bind / unbind");
    label(BindingLabel, L"");
    label(TimelineLabel, L"TIMELINE");
    edit(FrameJump, L"1", true);
    label(FrameLabel, L"/ 1");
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
    button(ParticleSettings, L"Particles...");
    button(SpriteTint, L"Color...");
    button(RemoveTint, L"Clear color key");
    button(SpringPhysics, L"Spring...");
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

} // namespace magwin
