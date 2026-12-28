#include "editor_internal.hpp"

namespace magwin {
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
    auto p = fs::absolute(path).lexically_normal().wstring();
    std::erase(recentProjects, p);
    recentProjects.insert(recentProjects.begin(), p);
    if (recentProjects.size() > 8) {
        recentProjects.resize(8);
    }
    refreshRecent();
    savePreferences();
}
void showRecentMenu() {
    auto menu = CreatePopupMenu();
    if (!menu) {
        return;
    }
    if (recentProjects.empty()) {
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 1, L"No recently opened projects");
    } else {
        for (std::size_t i = 0; i < recentProjects.size(); ++i) {
            auto path = fs::path(recentProjects[i]);
            auto label = path.filename().wstring() + L"  (" + path.parent_path().wstring() + L")";
            // Escape ampersands so filenames are displayed literally.
            for (std::size_t at = 0; (at = label.find(L'&', at)) != std::wstring::npos; at += 2) {
                label.insert(at, 1, L'&');
            }
            AppendMenuW(menu, MF_STRING, static_cast<UINT_PTR>(i + 1), label.c_str());
        }
    }
    RECT r{};
    GetWindowRect(GetDlgItem(mainWindow, LastOpened), &r);
    auto choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN, r.left,
                                 r.bottom, 0, mainWindow, nullptr);
    DestroyMenu(menu);
    if (choice > 0 && static_cast<std::size_t>(choice) <= recentProjects.size()) {
        auto path = fs::path(recentProjects[choice - 1]);
        std::error_code ec;
        if (!fs::is_regular_file(path, ec)) {
            recentProjects.erase(recentProjects.begin() + choice - 1);
            refreshRecent();
            savePreferences();
            status(L"Recent project is missing; removed from Last opened.");
            return;
        }
        openProjectPath(path);
    }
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
    put(L"last_bin", currentBinPath.wstring());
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
    // Older builds saved recent files but did not track the active document.
    const auto last = get(L"last_bin", L"<unset>");
    if (last == L"<unset>") {
        currentBinPath = recentProjects.empty() ? fs::path{} : fs::path(recentProjects.front());
    } else {
        currentBinPath = fs::path(last);
    }
}
void refreshClips() {
    std::vector<std::wstring> names;
    for (const auto& c : project.clips) {
        names.push_back(c.name == mag::defaultPoseName ? L"Default pose" : wide(c.name));
    }
    updateList(ClipSelect, names, project.active, true);
    set(ClipName, wide(project.clips.at(project.active).name));
    const bool rest = project.clips.at(project.active).name == mag::defaultPoseName;
    set(DefaultPose, rest ? L"Back to anim" : L"Default pose");
    EnableWindow(
        GetDlgItem(mainWindow, RemoveClip),
        !rest && std::count_if(project.clips.begin(), project.clips.end(),
                               [](const auto& c) { return c.name != mag::defaultPoseName; }) > 1);
    EnableWindow(GetDlgItem(mainWindow, RenameClip), !rest);
    EnableWindow(GetDlgItem(mainWindow, ClipName), !rest);
    EnableWindow(GetDlgItem(mainWindow, FrameCount), !rest);
    EnableWindow(GetDlgItem(mainWindow, ExtendTimeline), !rest);
    set(Tempo, decimal(bpm));
    if (!audioImportPending()) {
        set(AudioLabel, audioPath.empty() ? L"No audio (session only)"
                                          : fs::path(wide(audioPath)).filename().wstring());
    }
    CheckDlgButton(mainWindow, LinkRig,
                   project.clips[project.active].sharedRig ? BST_CHECKED : BST_UNCHECKED);
}
void reset() {
    clearSmartPreview();
    projectDirectory.clear();
    currentBinPath.clear();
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
    project.clips.front().animation = model;
    project.clips.front().sharedRig = true;
    mag::ensureDefaultPose(project);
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
    status(L"Import a sprite sheet to begin.");
    relayout();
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
    currentBinPath.clear();
    project = std::move(p);
    activateClip(project.active);
    dirty = true;
    status(L"Recovered unsaved animation project. Export to save.");
}

} // namespace magwin
