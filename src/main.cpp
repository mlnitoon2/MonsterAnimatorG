#include "win/editor_internal.hpp"
#include <fstream>

using namespace magwin;

namespace {
// Register the portable editor for this Windows user, without elevation or
// replacing an existing handler for unrelated .bin files.
void registerBinFileType() {
    wchar_t exe[32768]{};
    const DWORD count = GetModuleFileNameW(nullptr, exe, 32768);
    if (!count || count >= 32768) {
        return;
    }
    const std::wstring classes = L"Software\\Classes\\";
    const std::wstring prog = L"MonsterAnimatorG.Animation";
    const std::wstring app = L"Applications\\MonsterAnimatorG.exe";
    const std::wstring command = L"\"" + std::wstring(exe, count) + L"\" \"%1\"";
    auto put = [&](const std::wstring& key, const wchar_t* name, const std::wstring& value) {
        HKEY handle = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, (classes + key).c_str(), 0, nullptr, 0,
                            KEY_SET_VALUE, nullptr, &handle, nullptr) != ERROR_SUCCESS) {
            return false;
        }
        auto result =
            RegSetValueExW(handle, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                           static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(handle);
        return result == ERROR_SUCCESS;
    };
    if (!put(prog, nullptr, L"MonsterAnimatorG animation") ||
        !put(prog + L"\\shell\\open\\command", nullptr, command)) {
        return;
    }
    put(prog + L"\\DefaultIcon", nullptr, L"\"" + std::wstring(exe, count) + L"\",0");
    put(app, L"FriendlyAppName", L"MonsterAnimatorG");
    put(app + L"\\shell\\open\\command", nullptr, command);
    put(app + L"\\SupportedTypes", L".bin", L"");
    put(L".bin\\OpenWithProgids", prog.c_str(), L"");
    wchar_t existing[1024]{};
    DWORD bytes = sizeof(existing);
    const auto result =
        RegGetValueW(HKEY_CLASSES_ROOT, L".bin", nullptr, RRF_RT_REG_SZ, nullptr, existing, &bytes);
    if (result == ERROR_FILE_NOT_FOUND ||
        (result == ERROR_SUCCESS && (!existing[0] || prog == existing))) {
        put(L".bin", nullptr, prog);
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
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
    // Creating the initial blank workspace resets the active project path.
    const auto lastProject = currentBinPath;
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
        } catch (const std::exception& error) {
            std::ofstream("smoke-error.txt") << error.what();
        } catch (...) {
            std::ofstream("smoke-error.txt") << "Unknown C++ exception";
        }
        LocalFree(args);
        DestroyWindow(w);
        shutdownAudio();
        sheets.clear();
        DeleteObject(darkBackground);
        DeleteObject(darkInput);
        DeleteObject(uiFont);
        DeleteObject(headingFont);
        GdiplusShutdown(token);
        CoUninitialize();
        return code;
    }
    if (args && argc == 3 && std::wstring_view(args[1]) == L"--after-update") {
        try {
            std::size_t used = 0;
            const auto id = std::stoul(args[2], &used);
            if (id && used == std::wstring_view(args[2]).size()) {
                if (auto updater = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(id))) {
                    WaitForSingleObject(updater, 3000);
                    CloseHandle(updater);
                }
            }
        } catch (...) {
        }
    }
    fs::path startupProject;
    const bool explicitProject = args && argc == 2 && args[1][0] != L'-';
    if (explicitProject) {
        startupProject = fs::path(args[1]);
    } else {
        std::error_code ec;
        if (!lastProject.empty() && fs::is_regular_file(lastProject, ec)) {
            startupProject = lastProject;
        }
    }
    if (args) {
        LocalFree(args);
    }
    registerBinFileType();
    SetTimer(w, autosaveTimer, 60000, nullptr);
    ShowWindow(w, show == SW_SHOWNORMAL ? SW_SHOWMAXIMIZED : show);
    UpdateWindow(w);
    if (!startupProject.empty()) {
        try {
            openProjectPath(startupProject);
        } catch (const std::exception& error) {
            const std::string message = error.what();
            const std::wstring detail(message.begin(), message.end());
            MessageBoxW(w, detail.c_str(), L"Could not open animation", MB_OK | MB_ICONERROR);
        }
    }
    // Separate native process keeps network checks off the editor UI thread.
    launchUpdater(false);
    MSG msg{};
    BOOL result;
    while ((result = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
        if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) {
            wchar_t cls[32]{};
            GetClassNameW(GetFocus(), cls, 32);
            const bool textEditing = lstrcmpiW(cls, L"Edit") == 0;
            bool editing = textEditing || lstrcmpiW(cls, L"ComboBox") == 0 ||
                           lstrcmpiW(cls, L"ComboLBox") == 0;
            if (textEditing && msg.wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000) &&
                !(GetKeyState(VK_MENU) & 0x8000)) {
                SendMessageW(GetFocus(), EM_SETSEL, 0, -1);
                continue;
            }
            if (GetDlgCtrlID(GetFocus()) == FrameJump &&
                (msg.wParam == VK_RETURN || msg.wParam == VK_ESCAPE)) {
                BOOL ok = FALSE;
                auto number = GetDlgItemInt(w, FrameJump, &ok, FALSE);
                SetFocus(w);
                if (msg.wParam == VK_RETURN && ok && number && number <= model.frames.size()) {
                    pausePlayback();
                    clearTimelineSelection();
                    frameIndex = int(number - 1);
                    showFrame();
                } else if (msg.wParam == VK_RETURN) {
                    status(L"Enter a frame number within the clip.");
                }
                continue;
            }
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
                if ((id >= SmartX && id <= SmartOpacity) || id == PosX || id == PosY ||
                    id == Angle || id == ScaleX || id == ScaleY || id == Opacity) {
                    SetFocus(w); // EN_KILLFOCUS commits an edited value automatically.
                    continue;
                }
                int command = id == NameField                 ? Rename
                              : id == ClipName                ? RenameClip
                              : id == Tempo                   ? ApplyTempo
                              : id == FrameCount || id == FPS ? Apply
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
            // The clip dropdown can keep focus after switching animations. Allow the
            // configured paste shortcut there without stealing normal text editing.
            const auto pressed = hot(static_cast<unsigned>(msg.wParam), mods);
            const bool clipPaste =
                !textEditing && GetDlgCtrlID(GetFocus()) == ClipSelect &&
                std::any_of(std::begin(shortcuts), std::end(shortcuts), [&](const auto& k) {
                    return k.command == PasteKeys && k.key && k.key == pressed;
                });
            if (!editing || clipPaste) {
                WORD value = pressed;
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
                    if (!child || IsWindowEnabled(child) ||
                        (!playing && (command == CopyKey || command == CopyTrack))) {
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
    shutdownAudio();
    sheets.clear();
    DeleteObject(darkBackground);
    DeleteObject(darkInput);
    DeleteObject(uiFont);
    DeleteObject(headingFont);
    GdiplusShutdown(token);
    CoUninitialize();
    return result < 0 ? 1 : static_cast<int>(msg.wParam);
}
