#include "editor_internal.hpp"

namespace magwin {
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
                if (WindowFromPoint(mouse) == item->hwndItem) {
                    state |= ODS_HOTLIGHT;
                }
                SelectObject(item->hDC, uiFont);
                auto rect = item->rcItem;
                const bool swatch = id == SpriteTint && !(state & ODS_DISABLED) &&
                                    spriteIndex >= 0 && spriteIndex < int(model.sprites.size()) &&
                                    selectedSpriteTargets().size() == 1;
                if (swatch) {
                    rect.left += 16;
                }
                paintControl(item->hDC, rect, title, state);
                if (swatch) {
                    auto rgb = mag::tintAt(model, model.sprites[spriteIndex].name, frameIndex);
                    auto brush = CreateSolidBrush(RGB(rgb >> 16, rgb >> 8, rgb));
                    RECT chip = item->rcItem;
                    chip.right = rect.left;
                    FillRect(item->hDC, &chip, brush);
                    DeleteObject(brush);
                    FrameRect(item->hDC, &chip, GetSysColorBrush(COLOR_GRAYTEXT));
                }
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
                if (item->CtlID == BoneList && item->itemID > 0 &&
                    item->itemID <= model.bones.size() &&
                    model.emitters.contains(model.bones[item->itemID - 1].name)) {
                    RECT badge = r;
                    badge.left = badge.right - 26;
                    SetTextColor(item->hDC, darkTheme ? RGB(114, 218, 211) : RGB(0, 100, 101));
                    DrawTextW(item->hDC, L"FX", 2, &badge, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
                    r.right -= 30;
                    SetTextColor(item->hDC, uiText());
                }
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
                // Use list alignment and a flat background for dropdown entries.
                auto rect = item->rcItem;
                bool highlight =
                    (item->itemState & ODS_SELECTED) && !(item->itemState & ODS_COMBOBOXEDIT);
                auto brush = CreateSolidBrush(
                    darkTheme ? (highlight ? RGB(35, 93, 104) : RGB(37, 42, 51))
                              : (highlight ? RGB(199, 231, 237) : GetSysColor(COLOR_WINDOW)));
                FillRect(item->hDC, &rect, brush);
                DeleteObject(brush);
                SetTextColor(item->hDC, uiText(!(item->itemState & ODS_DISABLED)));
                SetBkMode(item->hDC, TRANSPARENT);
                rect.left += 6;
                rect.right -= 3;
                DrawTextW(item->hDC, title.c_str(), -1, &rect,
                          DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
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
            if (id == FrameJump) {
                if (code == EN_SETFOCUS) {
                    pausePlayback();
                }
                if (code == EN_KILLFOCUS) {
                    set(FrameJump, std::to_wstring(frameIndex + 1));
                }
                return 0;
            }
            // Commit an edited pose field on focus loss, not on every keystroke.
            // Capture the original text so merely visiting a field never creates a key.
            if (id == PosX || id == PosY || id == Angle || id == ScaleX || id == ScaleY ||
                id == Opacity) {
                static int focusedPoseField = -1;
                static std::wstring originalText;
                if (code == EN_SETFOCUS) {
                    focusedPoseField = id;
                    originalText = textOf(id);
                } else if (code == EN_KILLFOCUS && focusedPoseField == id) {
                    focusedPoseField = -1;
                    if (inspectorPage == 0 && !playing && selectedTarget() &&
                        IsWindowEnabled(GetDlgItem(w, id)) && textOf(id) != originalText) {
                        setKey();
                    }
                }
                return 0;
            }
            if (code == BN_CLICKED && id >= SceneTextures && id <= PanelBone) {
                if (id <= SceneBones) {
                    scenePage = id - SceneTextures;
                } else {
                    inspectorPage = id - PanelPose;
                    inspectorOffset = 0;
                    if (inspectorPage == 0 || inspectorPage == 1) {
                        enterPoseMode();
                    }
                    if (inspectorPage == 2) {
                        refreshSmartUI();
                    }
                    if (id == PanelSprite || id == PanelBone) {
                        renameBone = id == PanelBone;
                        scenePage = renameBone ? 2 : 1;
                        clearTimelineSelection();
                        refreshInspector();
                        refreshTicks();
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
            if (id == SmartDriverAxis && code == CBN_SELCHANGE) {
                set(SmartDriverSpan,
                    SendDlgItemMessageW(w, SmartDriverAxis, CB_GETCURSEL, 0, 0) == 2 ? L"45"
                                                                                     : L"100");
                return 0;
            }
            if (id == SmartSelect && code == CBN_SELCHANGE) {
                clearSmartPreview();
                refreshSmartUI();
                repaint();
                return 0;
            }
            if (id == SmartPreset && code == CBN_SELCHANGE) {
                smartPresetChanged();
                relayout();
                return 0;
            }
            if (id >= SmartX && id <= SmartOpacity) {
                if (code == EN_CHANGE) {
                    smartFieldsChanged();
                } else if (code == EN_KILLFOCUS) {
                    smartAutoEdit();
                }
                return 0;
            }
            if (id == FollowSource && code == CBN_SELCHANGE) {
                auto target = selectedTarget();
                EnableWindow(GetDlgItem(w, FollowBind),
                             !playing && target && !target->bone &&
                                 model.sprites[target->index].bone == mag::noBone &&
                                 SendDlgItemMessageW(w, FollowSource, CB_GETCURSEL, 0, 0) > 0);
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
                status(textOf(RigTitle));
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
                    switchClip(static_cast<std::uint32_t>(index), true);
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
                    if (inspectorPage == 7) {
                        inspectorPage = 6;
                        inspectorOffset = 0;
                        relayout();
                    }
                    if (spriteIndex >= 0) {
                        auto& s = model.sprites[spriteIndex];
                        atlasIndex = static_cast<int>(s.atlas);
                        set(NameField, wide(s.name));
                        SendDlgItemMessageW(w, AtlasList, LB_SETCURSEL, atlasIndex, 0);
                    }
                }
                if (id == BoneList) {
                    // Keep the primary sprite available for binding, not the old batch.
                    auto list = GetDlgItem(w, SpriteList);
                    SendMessageW(list, LB_SETSEL, FALSE, -1);
                    if (spriteIndex >= 0) {
                        const int row = static_cast<int>(model.sprites.size()) - 1 - spriteIndex;
                        SendMessageW(list, LB_SETSEL, TRUE, row);
                        SendMessageW(list, LB_SETCARETINDEX, row, FALSE);
                    }
                    boneIndex = selection(BoneList) - 1;
                    if (boneMode && autoConnectBones()) {
                        placementParent =
                            boneIndex >= 0 ? model.bones[boneIndex].name : std::string{};
                        SendDlgItemMessageW(w, BoneParentSelect, CB_SETCURSEL, boneIndex + 1, 0);
                    }
                    renameBone = true;
                    if (inspectorPage == 6) {
                        inspectorPage = 7;
                        inspectorOffset = 0;
                        relayout();
                    }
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
                if (child && !IsWindowEnabled(child) &&
                    (playing || (id != CopyKey && id != CopyTrack))) {
                    return 0;
                }
            }
            const bool resumeTempo = id == ApplyTempo && playing;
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
            case BoneAutoConnect:
                placementParent.clear();
                refreshLists();
                repaint();
                status(autoConnectBones() ? L"Auto-connect on." : L"Auto-connect off.");
                break;
            case SmartNew:
                smartNew(false);
                break;
            case SmartLink:
                smartNew(true);
                break;
            case SmartKey:
                smartKey();
                break;
            case SmartDeleteKey:
                smartDeleteKey();
                break;
            case SmartRemove:
                smartRemove();
                break;
            case SmartDriverBind:
                smartBindDriver(false);
                break;
            case SmartDriverClear:
                smartBindDriver(true);
                break;
            case DefaultPose:
                toggleDefaultPose();
                break;
            case BoundsApply:
            case BoundsReset: {
                auto target = selectedTarget();
                if (!target || target->bone) {
                    break;
                }
                const auto name = model.sprites[target->index].name;
                mag::SpriteBounds rect{};
                if (id == BoundsApply) {
                    rect = {fieldFloat(BoundsX, -1000000, 1000000),
                            fieldFloat(BoundsY, -1000000, 1000000),
                            fieldFloat(BoundsW, .01f, 1000000), fieldFloat(BoundsH, .01f, 1000000)};
                }
                remember();
                if (id == BoundsReset) {
                    project.spriteBounds.erase(name);
                } else {
                    project.spriteBounds[name] = rect;
                }
                dirty = true;
                refreshInspector();
                repaint();
                status(id == BoundsReset ? L"Automatic sprite bounds." : L"Sprite bounds updated.");
                break;
            }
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
                    const auto& c = model.sprites[spriteIndex].crop;
                    const auto& sheet = model.atlases[atlasIndex];
                    atlasZoom = {};
                    const auto base = atlasRect();
                    const float width = float(atlasView.right - atlasView.left);
                    const float height = float(atlasView.bottom - atlasView.top);
                    if (base.Width > 0 && base.Height > 0) {
                        atlasZoom.zoom = std::clamp(
                            0.7f * std::min(width * sheet.width / (base.Width * c.width),
                                            height * sheet.height / (base.Height * c.height)),
                            0.5f, 8.0f);
                        atlasZoom.x = (0.5f - (c.x + c.width * 0.5f) / sheet.width) * base.Width *
                                      atlasZoom.zoom;
                        atlasZoom.y = (0.5f - (c.y + c.height * 0.5f) / sheet.height) *
                                      base.Height * atlasZoom.zoom;
                    }
                    SetFocus(w);
                    repaint();
                    status(
                        L"Drag edges or corners to resize. Drag elsewhere to redraw. Esc exits.");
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
            case GoToFrame:
                if (!GetCapture()) {
                    SetFocus(GetDlgItem(w, FrameJump));
                    SendDlgItemMessageW(w, FrameJump, EM_SETSEL, 0, -1);
                }
                break;
            case PrevFrame:
                clearTimelineSelection();
                --frameIndex;
                showFrame();
                break;
            case NextFrame:
                clearTimelineSelection();
                ++frameIndex;
                showFrame();
                break;
            case MeshReset:
                resetMeshWeights();
                break;
            case RelinkAtlas:
                relinkAtlas();
                break;
            case EditMAAssetIds:
                editMAAssetIds();
                break;
            case RefreshAssets:
                reloadSheets(true);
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
            case ExportMA:
                exportMA();
                break;
            case ExportFrame:
            case ExportPNG:
            case ExportGIF:
            case ExportMP4:
            case ExportMedia:
                showExportSettings();
                break;
            case LastOpened:
                showRecentMenu();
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
                if (spriteIndex >= 0 && !renameBone) {
                    boneIndex = -1;
                    attachSprite();
                    enterPoseMode();
                    clearTimelineSelection();
                    refreshInspector();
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
                if (!dopeMode) {
                    clearTimelineSelection();
                    refreshInspector();
                }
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
                if (resumeTempo) {
                    startPlayback();
                }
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
                status(L"Select an end joint or drag a target.");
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
            case ParticleSettings:
            case SpriteTint:
            case ResetTint:
            case RemoveTint:
                editFX(id);
                break;
            case ClipBelow:
                addClipGuide();
                break;
            case SpringPhysics:
                editSpringPhysics();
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
                clearTimelineSelection();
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
                hideSelectedSprites();
                break;
            case NewFile:
                if (discard()) {
                    reset();
                }
                break;
            case ImportBin:
                importBin();
                break;
            case ImportMoho:
                importMoho();
                break;
            case ImportMsm:
                importMsm();
                break;
            case ExportMsm:
                exportMsmBin();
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
                enterPoseMode();
                status(L"Drag over the sprite sheet to crop a sprite.");
                break;
            case BoneTool:
                scenePage = 2;
                relayout();
                SendDlgItemMessageW(w, MeshEdit, CB_SETCURSEL, 0, 0);
                ikMode = false;
                if (!autoConnectBones()) {
                    placementParent.clear();
                } else if (!boneMode) {
                    placementParent =
                        renameBone && boneIndex >= 0 ? model.bones[boneIndex].name : std::string{};
                }
                boneMode = true;
                placeMode = false;
                refreshLists();
                status(L"Click to place bones.");
                break;
            case PlaceTool:
                SendDlgItemMessageW(w, GizmoMode, CB_SETCURSEL, 0, 0);
                enterPoseMode();
                SendDlgItemMessageW(w, PreviewMode, CB_SETCURSEL, 0, 0);
                inspectorPage = 0;
                inspectorOffset = 0;
                relayout();
                SetFocus(w);
                status(L"Pose mode.");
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
            if (wp == audioImportTimer) {
                pollAudioImport();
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
            } else if (reinterpret_cast<HWND>(lp) == GetDlgItem(w, SmartValue)) {
                smartSlider(LOWORD(wp), HIWORD(wp));
                return 0;
            } else if (reinterpret_cast<HWND>(lp) == GetDlgItem(w, SquashSlider)) {
                if (LOWORD(wp) == TB_ENDTRACK || LOWORD(wp) == TB_LINEUP ||
                    LOWORD(wp) == TB_LINEDOWN || LOWORD(wp) == TB_PAGEUP ||
                    LOWORD(wp) == TB_PAGEDOWN || LOWORD(wp) == TB_TOP || LOWORD(wp) == TB_BOTTOM) {
                    if (!model.bones.empty() || !model.sprites.empty()) {
                        pausePlayback();
                        const float value = mag::globalSquashValue(static_cast<float>(
                            SendDlgItemMessageW(w, SquashSlider, TBM_GETPOS, 0, 0)));
                        auto& controls = smartControls();
                        auto it =
                            std::find_if(controls.begin(), controls.end(), mag::isGlobalSquash);
                        if (it != controls.end() && it->keys.contains(frameIndex) &&
                            std::abs(it->keys.at(frameIndex) - value) < 1e-6f) {
                            return 0;
                        }
                        if (it == controls.end() && controls.size() >= 128) {
                            throw std::runtime_error("Dial limit reached.");
                        }
                        remember();
                        clearSmartPreview();
                        if (it == controls.end()) {
                            mag::SmartControl control;
                            control.name = mag::globalSquashName;
                            control.keys = {{0, mag::globalSquashNeutral}};
                            controls.push_back(std::move(control));
                            it = std::prev(controls.end());
                        }
                        it->keys[frameIndex] = value;
                        dirty = true;
                        refreshTimeline();
                        refreshHistory();
                        status(L"Squash/stretch keyed.");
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
            const bool manualBoneMove = (GetKeyState('Q') & 0x8000) != 0;
            if (!manualBoneMove && PtInRect(&rigView, p) && beginFootDrag(p)) {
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
                (contains(atlasRect(), p) || recropMode)) {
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
                const bool independent = (wp & MK_CONTROL) != 0;
                if (nearest >= 0 && !independent) {
                    boneIndex = nearest;
                    renameBone = true;
                    placementParent =
                        autoConnectBones() ? model.bones[nearest].name : std::string{};
                    refreshLists();
                    refreshTimeline();
                    set(NameField, wide(model.bones[nearest].name));
                    status(autoConnectBones() ? L"Placement parent: " + wide(placementParent)
                                              : L"Joint selected. Auto-connect is off.");
                } else {
                    createBone(p, independent);
                }
            } else if (PtInRect(&rigView, p)) {
                if (!beginDrag(p, manualBoneMove)) {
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

} // namespace magwin
