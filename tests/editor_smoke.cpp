#include "../src/win/editor_internal.hpp"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

namespace magwin {
namespace {
bool mismatchDialogVerified = false;
void CALLBACK dismissTextureMismatch(HWND, UINT, UINT_PTR, DWORD) {
    auto dialog = FindWindowW(L"#32770", L"Texture dimensions do not match");
    if (!dialog || GetWindow(dialog, GW_OWNER) != mainWindow) {
        dialog = GetLastActivePopup(mainWindow);
    }
    if (!dialog || dialog == mainWindow || GetWindow(dialog, GW_OWNER) != mainWindow) {
        return;
    }
    wchar_t title[128]{};
    GetWindowTextW(dialog, title, 128);
    bool expected = false, actual = false;
    for (auto child = GetWindow(dialog, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        wchar_t text[256]{};
        GetWindowTextW(child, text, 256);
        std::wstring_view label(text);
        expected |= label.find(L"Required by the existing rig: 2 x 1 px") != label.npos;
        actual |= label.find(L"Selected image: 8 x 4 px") != label.npos;
    }
    mismatchDialogVerified =
        std::wstring_view(title) == L"Texture dimensions do not match" && expected && actual;
    PostMessageW(dialog, WM_COMMAND, IDCANCEL, 0);
}
} // namespace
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
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 8; ++x) {
            different.SetPixel(x, y, x < 4 ? Color(255, 255, 0, 0) : Color(255, 0, 255, 0));
        }
    }
    if (different.Save(second.c_str(), &png) != Ok) {
        return 97;
    }
    // Recover a missing sheet from a different filename, retaining its runtime path.
    auto relocatedSheet = external.parent_path() / L"relocated.png";
    fs::copy_file(external, relocatedSheet, fs::copy_options::overwrite_existing);
    sheets[0] = {};
    dirty = false;
    const auto runtimePath = model.atlases[0].path;
    {
        localTextures[runtimePath] = fs::weakly_canonical(second);
        reloadSheets(false);
        if (sheets[0].bitmap || dirty) {
            return 313;
        }
        localTextures[runtimePath] = fs::weakly_canonical(external);
        // The real modal reports both dimensions and cancels without changing the
        // source mapping or dirty state. A thread timer dismisses it in unattended CI.
        mismatchDialogVerified = false;
        const auto timer = SetTimer(nullptr, 0, 30, dismissTextureMismatch);
        if (!timer) {
            return 301;
        }
        const bool cancelled = !relinkAtlasPath(0, second);
        KillTimer(nullptr, timer);
        if (!cancelled || !mismatchDialogVerified || sheets[0].bitmap || dirty ||
            resolveTexture(runtimePath) != fs::weakly_canonical(external)) {
            return 301;
        }
        // Corrected copies keep the original atlas size/path, and survive reloading.
        auto scaled = external.parent_path() / L"scaled_repair.png";
        fs::remove(scaled);
        if (!relinkAtlasPath(0, second, TextureRepair::ScaleImage, scaled)) {
            return 305;
        }
        if (!dirty || model.atlases[0].path != runtimePath || model.atlases[0].width != 2 ||
            model.atlases[0].height != 1 || sheets[0].bitmap->GetWidth() != 2 ||
            sheets[0].bitmap->GetHeight() != 1 || sheets[0].pixels.size() != 8 ||
            sheets[0].pixels[2] <= sheets[0].pixels[1] ||
            sheets[0].pixels[5] <= sheets[0].pixels[6] || sheets[0].pixels[3] < 200 ||
            sheets[0].pixels[7] < 200 ||
            resolveTexture(runtimePath) != fs::weakly_canonical(scaled)) {
            return 306;
        }
        auto unchanged = readSheet(second);
        if (unchanged.bitmap->GetWidth() != 8 || unchanged.bitmap->GetHeight() != 4) {
            return 307;
        }
        reloadSheets();
        if (!sheets[0].bitmap || sheets[0].bitmap->GetWidth() != 2 ||
            mag::decodeProject(mag::encodeProject(savedProject())).textureSources.at(runtimePath) !=
                utf8(fs::weakly_canonical(scaled).wstring())) {
            return 308;
        }
        auto cropped = external.parent_path() / L"cropped_repair.png";
        fs::remove(cropped);
        if (!relinkAtlasPath(0, second, TextureRepair::ResizeCanvas, cropped) ||
            sheets[0].pixels[2] != 255 || sheets[0].pixels[6] != 255 ||
            sheets[0].pixels[3] != 255 || sheets[0].pixels[7] != 255) {
            return 309;
        }
        auto smallPath = external.parent_path() / L"smaller.png";
        Bitmap smallerImage(1, 1, PixelFormat32bppARGB);
        smallerImage.SetPixel(0, 0, Color(255, 17, 42, 90));
        if (smallerImage.Save(smallPath.c_str(), &png) != Ok) {
            return 310;
        }
        auto padded = external.parent_path() / L"padded_repair.png";
        fs::remove(padded);
        if (!relinkAtlasPath(0, smallPath, TextureRepair::ResizeCanvas, padded) ||
            sheets[0].pixels != std::vector<std::uint8_t>{90, 42, 17, 255, 0, 0, 0, 0}) {
            return 311;
        }
        dirty = false;
        bool rejected = false;
        try {
            relinkAtlasPath(0, second, TextureRepair::ScaleImage, second);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        if (!rejected || dirty || resolveTexture(runtimePath) != fs::weakly_canonical(padded) ||
            sheets[0].pixels != std::vector<std::uint8_t>{90, 42, 17, 255, 0, 0, 0, 0}) {
            return 312;
        }
    }
    relinkAtlasPath(0, relocatedSheet);
    if (!dirty || !sheets[0].bitmap || model.atlases[0].path != runtimePath ||
        savedProject().textureSources.at(runtimePath) !=
            utf8(fs::weakly_canonical(relocatedSheet).wstring())) {
        return 302;
    }
    relinkAtlasPath(0, external);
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
    // Native Moho import uses the real PNG decoder, atlas writer and editor activation.
    {
        auto mohoFolder = folder / L"moho_import";
        fs::create_directories(mohoFolder / L"Sprites");
        fs::copy_file(sheet, mohoFolder / L"Sprites" / L"part.png",
                      fs::copy_options::overwrite_existing);
        auto moho = mohoFolder / L"fixture.mohoproj";
        std::ofstream doc(moho, std::ios::binary | std::ios::trunc);
        doc << R"JSON({"mime_type":"application/x-vnd.lm_mohodoc",
            "project_data":{"width":200,"height":100,"start_frame":1,"end_frame":2,"fps":24},
            "layers":[{"type":"GroupLayer","name":"Folder","layers":[
              {"type":"ImageLayer","name":"One","image_path":"missing/part.png","width":0.04,"height":0.02},
              {"type":"ImageLayer","name":"Two","image_path":"Sprites/part.png","width":0.04,"height":0.02}]}]})JSON";
        doc.close();
        openMohoPath(moho, false);
        if (!dirty || !currentBinPath.empty() || model.atlases.size() != 1 ||
            model.sprites.size() != 2 || project.clips.size() != 2 || sheets.size() != 1 ||
            !sheets[0].bitmap || model.sprites[0].crop.x != model.sprites[1].crop.x ||
            !fs::exists(resolveTexture(model.atlases[0].path))) {
            return 303;
        }
        const auto converted = mag::decodeProject(mag::encodeProject(savedProject()));
        if (converted.clips.front().animation.sprites.size() != 2 ||
            converted.clips.back().name != mag::defaultPoseName) {
            return 304;
        }
    }
    reset();
    projectDirectory = folder;
    project = mag::importProject(fixture);
    activateClip(project.active);
    if (!GetMenu(w) || !GetDlgItem(w, MeshEdit) || !GetDlgItem(w, ShortcutSettings) ||
        sheets.empty() || !sheets[0].bitmap) {
        return 72;
    }
    // A short locally generated 440 Hz MP3 exercises drag-and-drop, native decoding,
    // waveform extraction and session-only project serialization.
    {
        constexpr unsigned char tone[] = {
            0xff, 0xf3, 0x40, 0xc4, 0x00, 0x13, 0x30, 0x62, 0x84, 0x3f, 0x4f, 0x18, 0x00, 0x0b,
            0xd6, 0xdb, 0xb6, 0x08, 0x79, 0xa6, 0x69, 0x9a, 0x66, 0x9a, 0x1e, 0xe6, 0xc0, 0x86,
            0x10, 0x71, 0x0b, 0x01, 0xdc, 0x02, 0x30, 0x0e, 0xc1, 0x56, 0x38, 0xce, 0xb6, 0x77,
            0x8f, 0x1e, 0x3c, 0x78, 0xf0, 0x10, 0x04, 0xc1, 0xf0, 0x7c, 0x1f, 0xe7, 0x38, 0x3f,
            0xe1, 0x89, 0x4f, 0x7f, 0x29, 0xe7, 0xf9, 0x4f, 0x3f, 0xca, 0x7b, 0xfa, 0x38, 0x20,
            0x0f, 0x83, 0xef, 0x07, 0xc1, 0xc0, 0x40, 0x30, 0xa0, 0xc0, 0x3e, 0x0f, 0xcb, 0x81,
            0x01, 0x0e, 0x0f, 0xbf, 0x47, 0xbd, 0x20, 0x09, 0x20, 0x83, 0x0c, 0x00, 0x00, 0xbc,
            0xc0, 0x20, 0x36, 0x93, 0xf7, 0x26, 0xff, 0xf3, 0x42, 0xc4, 0x0e, 0x17, 0xf1, 0x72,
            0x7c, 0xd5, 0x9c, 0x68, 0x00, 0xe2, 0x63, 0x11, 0x81, 0x82, 0x9f, 0x6d, 0x60, 0xca,
            0x02, 0xe2, 0x80, 0xa1, 0x8a, 0xa6, 0xc6, 0x9d, 0x06, 0x18, 0x2c, 0x18, 0x25, 0x6a,
            0x54, 0x06, 0x49, 0x08, 0x39, 0x20, 0xe9, 0x05, 0x74, 0x15, 0x9f, 0xc4, 0x98, 0x2f,
            0x41, 0x76, 0xfc, 0x76, 0x8c, 0x28, 0xc2, 0x93, 0xbf, 0xc6, 0x18, 0x61, 0x89, 0xa3,
            0xd4, 0x7a, 0xff, 0xe6, 0x45, 0xe2, 0x48, 0xc4, 0xba, 0x5d, 0x4b, 0xff, 0xf2, 0xf1,
            0x78, 0xc4, 0xba, 0x5d, 0x48, 0xbc, 0x5e, 0x3b, 0xfe, 0x54, 0x24, 0x0d, 0x09, 0x42,
            0x40, 0xd0, 0x95, 0x12, 0x49, 0x1b, 0x91, 0xc9, 0x07, 0xef, 0x1c, 0x64, 0x8a, 0xff,
            0xf3, 0x40, 0xc4, 0x0a, 0x10, 0xb8, 0x56, 0x58, 0x7f, 0xdd, 0x00, 0x02, 0x04, 0x17,
            0x0d, 0x8c, 0x05, 0x09, 0x00, 0x42, 0x71, 0x82, 0xe2, 0xf1, 0x92, 0x63, 0xc1, 0xf6,
            0xea, 0x89, 0x93, 0x43, 0x79, 0x40, 0x80, 0xd7, 0x90, 0x94, 0xf3, 0xbf, 0xb1, 0xaa,
            0xf6, 0x76, 0x5b, 0x43, 0x55, 0x5a, 0xbe, 0x9a, 0xdd, 0xff, 0x8a, 0xe0, 0x6f, 0xb7,
            0xfb, 0xff, 0xb3, 0xf7, 0xec, 0xfe, 0x8b, 0x3b, 0x7a, 0x6f, 0xbf, 0xfb, 0xdc, 0x53,
            0x97, 0x03, 0x24, 0x22, 0x09, 0x03, 0x00, 0x10, 0x30, 0x0a, 0xc0, 0x51, 0x30, 0x0d,
            0x82, 0x59, 0x30, 0x14, 0xc1, 0xa7, 0x30, 0x91, 0xc1, 0xc5, 0x30, 0xb1, 0x04, 0x0a,
            0x31, 0x23, 0x02, 0x10, 0x37, 0xff, 0xf3, 0x42, 0xc4, 0x22, 0x17, 0xd8, 0xfa, 0x18,
            0x21, 0x5f, 0x10, 0x00, 0x4b, 0x85, 0xf6, 0x31, 0x2b, 0x42, 0x91, 0x30, 0x12, 0x01,
            0x3c, 0x30, 0x37, 0x80, 0x92, 0x30, 0x27, 0x80, 0x74, 0x24, 0x00, 0xbc, 0x48, 0x00,
            0x25, 0xa2, 0x56, 0x00, 0x1a, 0x03, 0x25, 0x9c, 0xff, 0xff, 0x4e, 0xda, 0xfd, 0xed,
            0xfa, 0x7f, 0xf1, 0x14, 0x7f, 0x5a, 0x8f, 0xf6, 0xf5, 0xd8, 0xbf, 0xe8, 0xf2, 0xf6,
            0xf6, 0x53, 0x7d, 0x9f, 0xd9, 0xa3, 0xfe, 0xae, 0xdd, 0x35, 0xac, 0x04, 0x04, 0x82,
            0x50, 0xf0, 0x94, 0x4c, 0x06, 0x02, 0x00, 0x00, 0x1b, 0x67, 0x94, 0xea, 0x24, 0x24,
            0x94, 0x39, 0xf3, 0x35, 0x30, 0xbd, 0xa1, 0xf3, 0x3e, 0x8c, 0x10, 0x00, 0xff, 0xf3,
            0x40, 0xc4, 0x1e, 0x1b, 0xd1, 0xba, 0x91, 0xbf, 0x9a, 0x98, 0x00, 0xd4, 0x57, 0x05,
            0x9c, 0x71, 0xc6, 0xd0, 0xb7, 0xe0, 0x2f, 0x29, 0xe5, 0xc7, 0x7a, 0x24, 0xf8, 0x1c,
            0xc0, 0x03, 0x05, 0x0e, 0xd7, 0x37, 0x44, 0xdc, 0x1b, 0x1a, 0x0c, 0x4a, 0x29, 0x6f,
            0x7a, 0x6e, 0x17, 0x04, 0x1f, 0x08, 0xb9, 0x84, 0x16, 0xfd, 0x37, 0xb8, 0xe4, 0x93,
            0x43, 0x9c, 0x43, 0x4a, 0x5f, 0xdf, 0x7d, 0xc7, 0x28, 0x8d, 0x25, 0x08, 0x71, 0x2a,
            0x50, 0x29, 0x7f, 0xff, 0xe5, 0x32, 0x60, 0xe1, 0x99, 0x70, 0xe1, 0x7c, 0xb8, 0x73,
            0xff, 0xcb, 0x86, 0x01, 0xc3, 0x21, 0x83, 0x46, 0x55, 0x48, 0xe3, 0x0c, 0x60, 0x30,
            0xcd, 0x7c, 0x18, 0x08, 0xff, 0xf3, 0x42, 0xc4, 0x09, 0x15, 0x38, 0xde, 0x3c, 0x01,
            0xd9, 0x48, 0x00, 0x28, 0x15, 0x80, 0x32, 0x56, 0x37, 0xe0, 0x32, 0x83, 0x6d, 0x14,
            0x09, 0x22, 0x96, 0x34, 0x9d, 0x68, 0x82, 0x01, 0x30, 0x81, 0x66, 0xca, 0x52, 0x80,
            0x55, 0x73, 0x2c, 0x7f, 0xa7, 0xda, 0x4a, 0x80, 0x81, 0x42, 0x10, 0x44, 0xca, 0xc8,
            0xa6, 0x15, 0x00, 0x24, 0xc9, 0xa1, 0xc9, 0x4a, 0x64, 0x22, 0x96, 0xae, 0x3e, 0x52,
            0xea, 0xa1, 0x94, 0xb3, 0xc1, 0x53, 0xdd, 0xbe, 0xa3, 0xdc, 0x45, 0xd4, 0x7b, 0x79,
            0x1c, 0x45, 0x7d, 0x47, 0xb8, 0x8b, 0xa8, 0xf7, 0x2c, 0x4c, 0x41, 0x4d, 0x45, 0x33,
            0x2e, 0x31, 0x30, 0x30, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa,
        };
        const auto mp3 = folder / L"reference tone.MP3";
        std::ofstream audio(mp3, std::ios::binary);
        audio.write(reinterpret_cast<const char*>(tone), sizeof(tone));
        audio.close();
        const auto before = snapshot();
        try {
            importDropped(mp3);
        } catch (...) {
            return 210;
        }
        if (!audioImportPending()) {
            return 213; // Import must be asynchronous, including the very small fixture.
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (audioImportPending() && std::chrono::steady_clock::now() < deadline) {
            Sleep(10);
            pollAudioImport();
        }
        if (audioImportPending() || wave.duration < 0.05 || wave.duration > 1.0 ||
            wave.peaks.empty() || *std::max_element(wave.peaks.begin(), wave.peaks.end()) < 0.01f ||
            audioPath != utf8(fs::weakly_canonical(mp3).wstring()) || snapshot() != before) {
            return 211;
        }
        // Reference audio stays loaded when changing clips.
        const auto audioPeaks = wave.peaks;
        const auto audioDuration = wave.duration;
        const auto activeClip = project.active;
        if (project.clips.size() > 1) {
            switchClip((activeClip + 1) % project.clips.size());
            if (audioImportPending() || wave.peaks != audioPeaks ||
                wave.duration != audioDuration) {
                return 214;
            }
            switchClip(activeClip);
        }
        // Exercise the actual MP4 audio exporter with the imported low-rate MP3.
        const auto mp4 = folder / L"preview_audio.mp4";
        exportMp4To(mp4);
        if (FAILED(MFStartup(MF_VERSION))) {
            return 239;
        }
        bool hasAudio = false;
        {
            Microsoft::WRL::ComPtr<IMFSourceReader> reader;
            Microsoft::WRL::ComPtr<IMFMediaType> type;
            Microsoft::WRL::ComPtr<IMFSample> sample;
            GUID codec{};
            DWORD flags = 0;
            if (SUCCEEDED(
                    MFCreateSourceReaderFromURL(mp4.c_str(), nullptr, reader.GetAddressOf())) &&
                SUCCEEDED(reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0,
                                                     type.GetAddressOf())) &&
                SUCCEEDED(type->GetGUID(MF_MT_SUBTYPE, &codec)) && codec == MFAudioFormat_AAC) {
                for (int i = 0; i < 16 && !sample; ++i) {
                    if (FAILED(reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr,
                                                  &flags, nullptr, sample.GetAddressOf())) ||
                        (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
                        break;
                    }
                }
                hasAudio = sample.Get() != nullptr;
            }
        }
        MFShutdown();
        if (!hasAudio || fs::file_size(mp4) > 1024 * 1024) {
            return 239;
        }
        // Clearing while a replacement import is pending must not restore stale audio.
        importDropped(mp3);
        audioPath.clear();
        loadClipAudio();
        pollAudioImport();
        if (audioImportPending() || audioOpen || !wave.peaks.empty()) {
            return 212;
        }
    }
    // A corrupt OGG must enter the audio pipeline and fail without changing the project.
    {
        const auto ogg = folder / L"invalid.OGG";
        std::ofstream corrupt(ogg, std::ios::binary);
        corrupt << "OggS invalid";
        corrupt.close();
        const auto before = snapshot();
        importDropped(ogg);
        if (!audioImportPending()) {
            return 215;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (audioImportPending() && std::chrono::steady_clock::now() < deadline) {
            Sleep(10);
            pollAudioImport();
        }
        if (audioImportPending() || audioOpen || !wave.peaks.empty() || snapshot() != before) {
            return 216;
        }
    }
    // Ctrl+A must select all in numeric and ordinary input controls.
    for (int id : {FrameCount, FPS, CanvasW, NameField, ClipName, PosX}) {
        auto input = GetDlgItem(w, id);
        if (!input) {
            return 220;
        }
        auto original = textOf(id);
        set(id, L"12345");
        SendMessageW(input, EM_SETSEL, 2, 2);
        SendMessageW(input, WM_CHAR, 1, 0);
        DWORD first = 0, last = 0;
        SendMessageW(input, EM_GETSEL, reinterpret_cast<WPARAM>(&first),
                     reinterpret_cast<LPARAM>(&last));
        set(id, original);
        if (first != 0 || last != 5) {
            return 221;
        }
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
    exportFrameTo(folder / L"single.png", 0);
    Bitmap single((folder / L"single.png").c_str());
    if (single.GetLastStatus() != Ok || single.GetWidth() != model.width ||
        single.GetHeight() != model.height) {
        return 74;
    }
    Color expected, actual;
    for (unsigned y = 0; y < model.height; ++y) {
        for (unsigned x = 0; x < model.width; ++x) {
            if (rendered.GetPixel(x, y, &expected) != Ok || single.GetPixel(x, y, &actual) != Ok ||
                actual.GetA() != expected.GetA() ||
                (actual.GetA() != 0 && actual.GetValue() != expected.GetValue())) {
                return 74;
            }
        }
    }
    exportImagesTo(folder / L"preview.png", false);
    exportImagesTo(folder / L"preview.gif", true);
    if (!GetDlgItem(w, ExportMedia) || GetDlgItem(w, ExportMP4) || GetDlgItem(w, ExportGIF) ||
        GetDlgItem(w, ExportPNG) || GetDlgItem(w, ExportFrame)) {
        return 240;
    }
    exportMp4To(folder / L"preview.mp4");
    exportFrameTo(folder / L"scaled.png", 0, 480);
    Bitmap scaled((folder / L"scaled.png").c_str());
    const double scale = std::min(double(model.width >= model.height ? 853 : 480) / model.width,
                                  double(model.width >= model.height ? 480 : 853) / model.height);
    const auto expectedWidth =
        std::max(1u, static_cast<unsigned>(std::lround(model.width * scale)));
    const auto expectedHeight =
        std::max(1u, static_cast<unsigned>(std::lround(model.height * scale)));
    if (scaled.GetLastStatus() != Ok || scaled.GetWidth() != expectedWidth ||
        scaled.GetHeight() != expectedHeight) {
        return 241;
    }
    const auto hd = folder / L"preset480.mp4";
    exportMp4To(hd, 480, 1, false);
    if (FAILED(MFStartup(MF_VERSION))) {
        return 242;
    }
    bool correctSize = false;
    {
        Microsoft::WRL::ComPtr<IMFSourceReader> reader;
        Microsoft::WRL::ComPtr<IMFMediaType> type;
        UINT32 width = 0, height = 0;
        if (SUCCEEDED(MFCreateSourceReaderFromURL(hd.c_str(), nullptr, reader.GetAddressOf())) &&
            SUCCEEDED(reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0,
                                                 type.GetAddressOf())) &&
            SUCCEEDED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height))) {
            correctSize = width == std::max(48u, (expectedWidth + 1u) & ~1u) &&
                          height == std::max(48u, (expectedHeight + 1u) & ~1u);
        }
    }
    MFShutdown();
    if (!correctSize) {
        return 242;
    }
    {
        const auto video = folder / L"preview.mp4";
        std::ifstream input(video, std::ios::binary);
        char header[8]{};
        if (!input.read(header, sizeof(header)) || std::memcmp(header + 4, "ftyp", 4) != 0 ||
            fs::file_size(video) > 1024 * 1024) {
            return 231;
        }
    }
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
    // Native extended selection: hide multiple sprite tracks in one history entry.
    refreshLists();
    auto spriteList = GetDlgItem(w, SpriteList);
    SendMessageW(spriteList, LB_SETSEL, TRUE, 0);
    SendMessageW(spriteList, LB_SETSEL, TRUE, 1);
    SendMessageW(spriteList, LB_SETCARETINDEX, 0, FALSE);
    SendMessageW(w, WM_COMMAND, MAKEWPARAM(SpriteList, LBN_SELCHANGE),
                 reinterpret_cast<LPARAM>(spriteList));
    if (selectedSpriteTargets().size() != 2) {
        return 201;
    }
    const auto beforeBatch = snapshot();
    // The interop fixture is a flipbook: only one of its two sprites exists
    // at each frame. Give the group transform test two simultaneously visible
    // authored poses, without modifying the shared fixture or later undo tests.
    {
        auto originalFrame = model.frames.at(frameIndex);
        for (auto target : selectedSpriteTargets()) {
            if (!mag::poseAt(model, target, frameIndex)) {
                std::optional<mag::Pose> pose;
                for (std::size_t i = 0; i < model.frames.size() && !pose; ++i) {
                    pose = mag::poseAt(model, target, i);
                }
                if (!pose) {
                    return 251;
                }
                setPreviewPose(target, *pose);
            }
        }
        const auto poses = groupSpriteTransform(0.4f, 1.5f, 1.5f);
        if (poses.size() != 2) {
            return 241;
        }
        for (const auto& [target, pose] : poses) {
            const auto original = mag::poseAt(model, target, frameIndex);
            if (!original || std::abs(pose.rotation - original->rotation) < 0.1f ||
                std::abs(pose.scaleX) <= std::abs(original->scaleX)) {
                return 242;
            }
        }
        model.frames.at(frameIndex) = std::move(originalFrame);
    }
    hideSelectedSprites();
    if (mag::poseAt(model, {false, 0}, frameIndex) || mag::poseAt(model, {false, 1}, frameIndex)) {
        return 202;
    }
    restoreHistory(false);
    if (snapshot() != beforeBatch) {
        return 203;
    }
    SendMessageW(spriteList, LB_SETSEL, FALSE, -1);
    spriteIndex = 1;
    renameBone = false;
    frameIndex = 1;
    refreshLists();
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
    // Ctrl-style center anchoring: the true geometric center stays fixed,
    // even with a non-centered pivot, rotation and a flipped axis.
    const PointF center{(handle.X + anchor.X) / 2, (handle.Y + anchor.Y) / 2};
    const auto centerBefore = transform(original).apply(center.X, center.Y);
    for (bool keepRatio : {false, true}) {
        auto centered = resizePose(original, handle, center, 1, 1, {15, -8}, keepRatio);
        auto centerAfter = transform(centered).apply(center.X, center.Y);
        if (std::hypot(centerBefore.X - centerAfter.X, centerBefore.Y - centerAfter.Y) > 0.001f ||
            centered.scaleX >= 0 || centered.scaleY <= 0 ||
            (keepRatio && std::abs(centered.scaleX / original.scaleX -
                                   centered.scaleY / original.scaleY) > 0.0001f)) {
            return 225;
        }
    }
    // Drag the bottom-middle handle inward: top and bottom contract symmetrically.
    const mag::Pose straight{20, 30, 0, 2, 3, 1};
    auto centeredSide = resizePose(straight, {2, 8}, {2, 3}, 0, 1, {0, -5}, false);
    auto topBefore = transform(straight).apply(2, -2);
    auto bottomBefore = transform(straight).apply(2, 8);
    auto topAfter = transform(centeredSide).apply(2, -2);
    auto bottomAfter = transform(centeredSide).apply(2, 8);
    if (centeredSide.scaleX != straight.scaleX || std::abs(topAfter.Y - topBefore.Y - 5) > 0.001f ||
        std::abs(bottomAfter.Y - bottomBefore.Y + 5) > 0.001f) {
        return 226;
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
        for (int page = 0; page < 8; ++page) {
            inspectorPage = page;
            int active = 0;
            for (int id = PanelPose; id <= PanelBone; ++id) {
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
            for (int id : {FrameCount, FPS, Apply, ExtendTimeline, FrameJump}) {
                if (!(GetWindowLongPtrW(GetDlgItem(w, id), GWL_STYLE) & WS_VISIBLE)) {
                    return 127;
                }
            }
            if (!(GetWindowLongPtrW(GetDlgItem(w, PanelPose), GWL_STYLE) & WS_VISIBLE)) {
                return 82;
            }
            if (page == 0 && !(GetWindowLongPtrW(GetDlgItem(w, SetKey), GWL_STYLE) & WS_VISIBLE)) {
                return 271;
            }
            if (page == 0 && !(GetWindowLongPtrW(GetDlgItem(w, PosX), GWL_STYLE) & WS_VISIBLE)) {
                return 83;
            }
            if (page != 0 && (GetWindowLongPtrW(GetDlgItem(w, PosX), GWL_STYLE) & WS_VISIBLE)) {
                return 84;
            }
            inspectorOffset = inspectorMax;
            layout(size.first, size.second);
            for (int id : {PanelPose, PanelCurve, PanelRig, PanelMesh, PanelClip, PanelSetup,
                           PanelSprite, PanelBone}) {
                if (!(GetWindowLongPtrW(GetDlgItem(w, id), GWL_STYLE) & WS_VISIBLE)) {
                    return 85;
                }
            }
        }
    }
    scenePage = 1;
    timelineHeight = 390;
    layout(1120, 680);
    RECT listRect{}, frontRect{};
    GetWindowRect(GetDlgItem(w, SpriteList), &listRect);
    GetWindowRect(GetDlgItem(w, LayerFront), &frontRect);
    if (listRect.bottom > frontRect.top) {
        return 272;
    }
    timelineHeight = 232;
    reset();
    if (model.frames.size() != 60 || model.fps != 24) {
        return 128;
    }
    // Tempo uses the authored 120 BPM timebase without changing frame count or FPS.
    frameIndex = 0;
    previewSpeed = 1;
    for (auto [tempo, expected] : {std::pair{60, 6}, std::pair{120, 12}, std::pair{180, 18}}) {
        set(Tempo, std::to_wstring(tempo));
        setTempo();
        frameIndex = 0;
        startPlayback();
        playbackStart = std::chrono::steady_clock::now() - std::chrono::milliseconds(500);
        tickPlayback();
        pausePlayback();
        if (frameIndex < expected || frameIndex > expected + 1 || model.frames.size() != 60 ||
            model.fps != 24) {
            return 276;
        }
    }
    CheckDlgButton(w, BeatSnap, BST_CHECKED);
    if (snapFrame(11) != 12) {
        return 277;
    }
    CheckDlgButton(w, BeatSnap, BST_UNCHECKED);
    reset();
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
    if (model.bones.size() != 2 || model.bones[0].parent != mag::noBone ||
        model.bones[1].parent != 0 || placementParent != model.bones[1].name ||
        SendDlgItemMessageW(w, BoneParentSelect, CB_GETCURSEL, 0, 0) != 2) {
        return 119;
    }
    // Branch from the first joint, then continue from the new chain tip.
    placementParent = model.bones[0].name;
    createBone(at(0.3f, 0.6f));
    createBone(at(0.6f, 0.6f));
    if (model.bones[2].parent != 0 || model.bones[3].parent != 2 ||
        placementParent != model.bones[3].name) {
        return 120;
    }
    rigZoom.zoom = 1.75f;
    rigZoom.x = 17;
    restoreHistory(false);
    if (model.bones.size() != 3 || !boneMode || placementParent != model.bones[2].name ||
        rigZoom.zoom != 1.75f || rigZoom.x != 17) {
        return 121;
    }
    stage = rigRect();
    createBone(at(0.5f, 0.5f));
    if (model.bones.size() != 4 || model.bones.back().parent != 2) {
        return 122;
    }
    // Explicit root selection starts an independent chain. Keep the later
    // pose tests' original topology (one separate root and two siblings).
    createBone(at(0.4f, 0.4f), true);
    if (model.bones.back().parent != mag::noBone || placementParent != model.bones.back().name) {
        return 234;
    }
    restoreHistory(false);
    // Turning off Auto-connect permits multiple independent roots even when
    // a previous chain parent was selected.
    CheckDlgButton(w, BoneAutoConnect, BST_UNCHECKED);
    placementParent = model.bones[0].name;
    createBone(at(0.4f, 0.4f));
    createBone(at(0.7f, 0.4f));
    if (model.bones.size() != 6 || model.bones[4].parent != mag::noBone ||
        model.bones[5].parent != mag::noBone || !placementParent.empty()) {
        return 235;
    }
    restoreHistory(false);
    restoreHistory(false);
    CheckDlgButton(w, BoneAutoConnect, BST_CHECKED);
    auto next = savedProject();
    auto& clip = next.clips[next.active];
    mag::reparentBone(clip, 1, mag::noBone);
    mag::reparentBone(clip, 3, 0);
    project = std::move(next);
    activateClip(project.active, true);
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
    spriteIndex = 0;
    renameBone = false;
    model.tints["artwork"][12] = 0x112233;
    frameIndex = 1;
    seekKey(true);
    if (frameIndex != 12 || textOf(FrameJump) != L"13") {
        return 273;
    }
    editFX(ResetTint);
    if (model.tints.at("artwork").at(12) != 0xffffff) {
        return 274;
    }
    editFX(RemoveTint);
    if (model.tints.contains("artwork")) {
        return 275;
    }
    frameIndex = 30;
    renameBone = true;
    spriteIndex = -1;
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
    const float rigScale = r.Width / model.width;
    POINT joint{LONG(std::lround(r.X + oldWorld[2].x * rigScale)),
                LONG(std::lround(r.Y + oldWorld[2].y * rigScale))};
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
    // Explicit Move mode translates a child joint rather than rotating its parent.
    SendDlgItemMessageW(w, GizmoMode, CB_SETCURSEL, 4, 0);
    boneIndex = 2;
    renameBone = true;
    refreshTimeline();
    const auto moveBefore = model.frames[30].bones;
    auto moveBox = transformBox(previewFrame(30), rigRect());
    if (!moveBox) {
        return 245;
    }
    POINT movePoint{LONG(std::lround(moveBox->center.X)), LONG(std::lround(moveBox->center.Y))};
    if (!beginDrag(movePoint) || !dragTarget || !dragTarget->bone || dragTarget->index != 2 ||
        (dragTransform != 0 && dragTransform != 3)) {
        return 246;
    }
    moveDrag({movePoint.x + 22, movePoint.y + 9});
    finishDrag(true);
    ReleaseCapture();
    const auto& moveAfter = model.frames[30].bones;
    if (std::hypot(moveAfter[2].x - moveBefore[2].x, moveAfter[2].y - moveBefore[2].y) < 1 ||
        moveAfter[2].rotation != moveBefore[2].rotation || moveAfter[0].x != moveBefore[0].x ||
        moveAfter[0].y != moveBefore[0].y || moveAfter[0].rotation != moveBefore[0].rotation) {
        return 247;
    }
    restoreHistory(false);
    SendDlgItemMessageW(w, GizmoMode, CB_SETCURSEL, 0, 0);
    // Q temporarily overrides Pose mode for the clicked joint, leaves its parent
    // and rotation intact, and still writes an undoable position key.
    boneIndex = 2;
    renameBone = true;
    refreshTimeline();
    const auto qBefore = model.frames[30].bones;
    const auto qWorld = worldBones(previewFrame(30));
    auto qRect = rigRect();
    const float qScale = qRect.Width / model.width;
    POINT qPoint{LONG(std::lround(qRect.X + qWorld[2].x * qScale)),
                 LONG(std::lround(qRect.Y + qWorld[2].y * qScale))};
    if (!beginDrag(qPoint, true) || !dragTarget || !dragTarget->bone || dragTarget->index != 2 ||
        dragTransform != 0) {
        return 335;
    }
    moveDrag({qPoint.x + 22, qPoint.y + 9});
    finishDrag(true);
    ReleaseCapture();
    const auto& qAfter = model.frames[30].bones;
    const auto qWorldAfter = worldBones(previewFrame(30));
    if (std::abs(qWorldAfter[2].x - qWorld[2].x - 22 / qScale) > 0.01f ||
        std::abs(qWorldAfter[2].y - qWorld[2].y - 9 / qScale) > 0.01f ||
        qAfter[2].rotation != qBefore[2].rotation || qAfter[2].scaleX != qBefore[2].scaleX ||
        qAfter[2].scaleY != qBefore[2].scaleY || qAfter[0].x != qBefore[0].x ||
        qAfter[0].y != qBefore[0].y || qAfter[0].rotation != qBefore[0].rotation ||
        !boneKeys[2].contains(30) || SendDlgItemMessageW(w, GizmoMode, CB_GETCURSEL, 0, 0) != 0) {
        return 336;
    }
    restoreHistory(false);
    if (std::hypot(model.frames[30].bones[2].x - qBefore[2].x,
                   model.frames[30].bones[2].y - qBefore[2].y) > 0.001f) {
        return 337;
    }
    // After Q-drag, ordinary dragging still uses the original rotate gesture.
    if (!beginDrag(qPoint) || !dragTarget || dragTransform != 5) {
        return 338;
    }
    finishDrag(false);
    ReleaseCapture();
    boneIndex = 0;
    renameBone = true;
    refreshTimeline();
    auto connectedBefore = worldBones(model.frames[30]);
    std::map<std::string, PointF> positions;
    for (std::size_t i = 0; i < model.bones.size(); ++i) {
        positions[model.bones[i].name] = {connectedBefore[i].x, connectedBefore[i].y};
    }
    connectSelectedRoots();
    const auto& restRig = project.clips.at(mag::defaultPoseSource(project));
    if (restRig.name != mag::defaultPoseName || restRig.animation.frames.size() != 1 ||
        restRig.animation.bones.size() != model.bones.size()) {
        return 331;
    }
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
    // Attached artwork has editable handles and local X/Y in Pose mode.
    spriteIndex = 0;
    renameBone = false;
    frameIndex = 30;
    refreshTimeline();
    auto attachedBox = transformBox(previewFrame(30), rigRect());
    if (!attachedBox || !IsWindowEnabled(GetDlgItem(w, PosX)) ||
        !IsWindowEnabled(GetDlgItem(w, PosY))) {
        return 142;
    }
    // Click opaque attached artwork away from its joint and animate it locally.
    spriteKeys[0][0] = mag::Pose{40, -30, 0, 80, 80, 1};
    mag::bakeTrack(model, {false, 0}, spriteKeys[0]);
    attachedBox = transformBox(previewFrame(30), rigRect());
    if (!attachedBox) {
        return 146;
    }
    POINT artPoint{LONG(std::lround(attachedBox->center.X)),
                   LONG(std::lround(attachedBox->center.Y))};
    clearObjectSelection();
    SendDlgItemMessageW(w, SelectionFilter, CB_SETCURSEL, 1, 0);
    const auto previousBones = model.frames[30].bones;
    const auto previousArt = mag::poseAt(model, {false, 0}, 30).value();
    if (!beginDrag(artPoint) || !dragTarget || dragTarget->bone || dragTarget->index != 0 ||
        !selectedTarget() || selectedTarget()->bone || selectedTarget()->index != 0) {
        return 147;
    }
    moveDrag({artPoint.x + 18, artPoint.y + 8});
    finishDrag(true);
    ReleaseCapture();
    const auto localArt = mag::poseAt(model, {false, 0}, 30).value();
    if (std::hypot(localArt.x - previousArt.x, localArt.y - previousArt.y) < 1 ||
        !spriteKeys[0].contains(30) || model.sprites[0].bone != 2) {
        return 222;
    }
    for (std::size_t i = 0; i < previousBones.size(); ++i) {
        const auto& a = previousBones[i];
        const auto& b = model.frames[30].bones[i];
        if (a.x != b.x || a.y != b.y || a.rotation != b.rotation || a.scaleX != b.scaleX ||
            a.scaleY != b.scaleY) {
            return 223;
        }
    }
    set(PosX, decimal(localArt.x + 7));
    set(PosY, decimal(localArt.y - 5));
    setKey();
    const auto typed = mag::poseAt(model, {false, 0}, 30).value();
    if (std::abs(typed.x - localArt.x - 7) > 0.001f ||
        std::abs(typed.y - localArt.y + 5) > 0.001f || model.sprites[0].bone != 2) {
        return 224;
    }
    restoreHistory(false);
    restoreHistory(false);
    // A sprite created by a dial may not have an authored pose at the frame.
    // Drag its evaluated artwork, keep the dial active, and retain neutral hiding.
    {
        auto originalTrack = spriteKeys[0];
        auto originalControls = smartControls();
        const auto reference = mag::poseAt(model, {false, 0}, 30).value();
        spriteKeys[0].clear();
        spriteKeys[0][0] = std::nullopt;
        mag::bakeTrack(model, {false, 0}, spriteKeys[0]);
        mag::SmartControl reveal;
        reveal.name = "test reveal";
        reveal.keys = {{0, 0}, {30, 1}};
        mag::SmartEffect effect;
        effect.target = model.sprites[0].name;
        effect.reference = reference;
        effect.delta.x = 12;
        effect.delta.scaleX = 1.25f;
        effect.visibility = 1;
        reveal.effects.push_back(effect);
        smartControls().push_back(reveal);
        spriteIndex = 0;
        renameBone = false;
        refreshLists();
        refreshTimeline();
        SendDlgItemMessageW(w, SelectionFilter, CB_SETCURSEL, 1, 0);
        auto dialBox = transformBox(previewFrame(30), rigRect());
        if (!dialBox || mag::poseAt(model, {false, 0}, 30)) {
            return 248;
        }
        POINT dialPoint{LONG(std::lround(dialBox->center.X)), LONG(std::lround(dialBox->center.Y))};
        if (!beginDrag(dialPoint) || !dragTarget || dragTarget->bone || dragTarget->index != 0) {
            return 249;
        }
        moveDrag({dialPoint.x + 20, dialPoint.y + 5});
        finishDrag(true);
        ReleaseCapture();
        auto authored = mag::poseAt(model, {false, 0}, 30);
        auto evaluated = previewFrame(30);
        auto visible = std::find_if(evaluated.sprites.begin(), evaluated.sprites.end(),
                                    [](const auto& e) { return e.sprite == 0; });
        if (!authored || visible == evaluated.sprites.end() ||
            std::hypot(authored->x - reference.x, authored->y - reference.y) < 1 ||
            std::abs(visible->pose.x - authored->x - 12) > 0.01f ||
            std::abs(visible->pose.scaleX - authored->scaleX * 1.25f) > 0.01f ||
            visible->pose.opacity <= 0 || authored->opacity != 0) {
            return 250;
        }
        restoreHistory(false);
        smartControls() = std::move(originalControls);
        spriteKeys[0] = std::move(originalTrack);
        mag::bakeTrack(model, {false, 0}, spriteKeys[0]);
    }
    spriteIndex = 0;
    renameBone = false;
    refreshLists();
    refreshTimeline();
    SendDlgItemMessageW(w, SelectionFilter, CB_SETCURSEL, 0, 0);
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
    // Copy authored keys across multiple tracks using the standard clipboard path.
    frameIndex = 20;
    writeKey({true, 1}, mag::poseAt(model, {true, 1}, 20));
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
    // The standard Copy Key command must preserve a selected multi-frame range.
    {
        const mag::Target root{true, 0};
        renameBone = true;
        boneIndex = 0;
        timelineContext = true;
        dopeFirstRow = dopeLastRow = 0;
        dopeFirstFrame = 20;
        dopeLastFrame = 30;
        frameIndex = 20;
        copyDope(); // Explicit range still copies both keys.
        if (dopeClipboard.size() != 1 || !dopeClipboard[0].keys.contains(0) ||
            !dopeClipboard[0].keys.contains(10)) {
            return 254;
        }
        SendMessageW(w, WM_COMMAND, MAKEWPARAM(CopyKey, BN_CLICKED), 0);
        if (dopeClipboard.size() != 1 || dopeClipboard[0].keys.size() != 2 ||
            !dopeClipboard[0].keys.contains(0) || !dopeClipboard[0].keys.contains(10) ||
            !keyClipboard.empty()) {
            return 255;
        }
        const auto original = boneKeys[0];
        frameIndex = 35;
        pasteSelection();
        auto expected = original;
        expected[35] = original.at(20);
        expected.curves[35] = original.curve(20);
        expected[45] = original.at(30);
        expected.curves[45] = original.curve(30);
        if (boneKeys[0].size() != expected.size() || !boneKeys[0].contains(35) ||
            !boneKeys[0].contains(45) || boneKeys[0].curve(35).ease != original.curve(20).ease ||
            boneKeys[0].curve(45).ease != original.curve(30).ease) {
            return 256;
        }
        restoreHistory(false);
        clearTimelineSelection();
    }
    // A second copy in the same session must replace the first clipboard,
    // including when the first copy was a multi-row timeline selection.
    {
        const mag::Target root{true, 0};
        renameBone = true;
        boneIndex = 0;
        clearTimelineSelection();
        auto first = mag::poseAt(model, root, 30).value();
        auto second = first;
        first.x += 15;
        second.x += 45;
        frameIndex = 30;
        writeKey(root, first);
        copySelection(false);
        frameIndex = 31;
        writeKey(root, second);
        // Old timeline highlight must not override the newly positioned playhead.
        timelineContext = true;
        dopeFirstRow = dopeLastRow = 0;
        dopeFirstFrame = dopeLastFrame = 30;
        copySelection(false);
        if (dopeClipboard.size() != 1 || !dopeClipboard[0].keys.at(0) ||
            std::abs(dopeClipboard[0].keys.at(0)->x - second.x) > 0.001f) {
            return 237;
        }
        frameIndex = 32;
        pasteSelection();
        if (!boneKeys[0].contains(32) || std::abs(boneKeys[0].at(32)->x - second.x) > 0.001f) {
            return 229;
        }
        restoreHistory(false);
        restoreHistory(false);
        restoreHistory(false);
    }
    // Single-sprite copy preserves displayed size despite a changed parent scale.
    {
        const mag::Target art{false, 0};
        const mag::Target parent{true, 2};
        auto originalParent = mag::poseAt(model, parent, 20).value();
        auto originalSprite = mag::poseAt(model, art, 20).value();
        originalParent.scaleX = 2;
        originalParent.scaleY = 2;
        originalSprite.scaleX = -1.25f;
        originalSprite.scaleY = 0.75f;
        frameIndex = 20;
        writeKey(parent, originalParent);
        writeKey(art, originalSprite);
        frameIndex = 40;
        auto smaller = originalParent;
        smaller.scaleX = smaller.scaleY = 1;
        writeKey(parent, smaller);
        spriteIndex = 0;
        renameBone = false;
        clearTimelineSelection();
        frameIndex = 20;
        const auto size = spriteVisualSize(art, 20, mag::poseAt(model, art, 20));
        copySelection(false);
        frameIndex = 40;
        pasteSelection();
        const auto pasted = mag::poseAt(model, art, 40);
        const auto pastedSize = spriteVisualSize(art, 40, pasted);
        if (!size || !pastedSize || std::abs(size->X - pastedSize->X) > 0.001f ||
            std::abs(size->Y - pastedSize->Y) > 0.001f || !pasted || pasted->scaleX >= 0) {
            return 227;
        }
        restoreHistory(false);
        frameIndex = 20;
        timelineContext = true;
        dopeFirstRow = dopeLastRow = static_cast<int>(model.bones.size());
        dopeFirstFrame = dopeLastFrame = 20;
        copySelection(false);
        frameIndex = 40;
        pasteSelection();
        const auto timelineSize = spriteVisualSize(art, 40, mag::poseAt(model, art, 40));
        if (!timelineSize || std::abs(size->X - timelineSize->X) > 0.001f ||
            std::abs(size->Y - timelineSize->Y) > 0.001f) {
            return 228;
        }
        restoreHistory(false);
        restoreHistory(false);
        restoreHistory(false);
        restoreHistory(false);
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
    // Drag an existing multi-track selection without holding a modifier.
    {
        dopeFirstRow = 0;
        dopeLastRow = 1;
        dopeFirstFrame = 55;
        dopeLastFrame = 58;
        frameIndex = 58;
        beginDope({txAt(58), dopeView.top + 57});
        if (!dopeMoving || dopeFirstRow != 0 || dopeLastRow != 1 || dopeFirstFrame != 55 ||
            dopeLastFrame != 58) {
            return 243;
        }
        moveDope({txAt(61), dopeView.top + 57});
        finishDope();
        ReleaseCapture();
        if (!boneKeys[0].contains(61) || !boneKeys[1].contains(58) || dopeFirstFrame != 58 ||
            dopeLastFrame != 61) {
            return 244;
        }
    }
    // Select non-adjacent diamonds on different tracks, preserving an
    // unselected key between them and the selected keys' relative timing.
    {
        clearTimelineSelection();
        auto pose0 = model.frames[0].bones[0];
        auto pose1 = model.frames[0].bones[1];
        boneKeys[0][10] = pose0;
        boneKeys[0][14] = pose0;
        boneKeys[0][20] = pose0;
        auto occupied = pose0;
        occupied.x += 100;
        boneKeys[0][12] = occupied;
        boneKeys[0].curves[12] = {mag::Ease::SmoothBezier};
        boneKeys[1][24] = pose1;
        boneKeys[0].curves[10] = {mag::Ease::Hold};
        mag::bakeTrack(model, {true, 0}, boneKeys[0]);
        mag::bakeTrack(model, {true, 1}, boneKeys[1]);
        const int y0 = dopeView.top + 57, y1 = y0 + 21;
        for (const auto p : {POINT{txAt(10), y0}, POINT{txAt(20), y0}, POINT{txAt(24), y1}}) {
            beginDope(p, true);
            finishDope();
            ReleaseCapture();
        }
        SendMessageW(w, WM_COMMAND, MAKEWPARAM(CopyKey, BN_CLICKED), 0);
        if (dopeClipboard.size() != 2 || dopeClipboard[0].keys.size() != 2 ||
            !dopeClipboard[0].keys.contains(0) || !dopeClipboard[0].keys.contains(10) ||
            dopeClipboard[0].keys.contains(4) || dopeClipboard[1].keys.size() != 1 ||
            !dopeClipboard[1].keys.contains(14)) {
            return 261;
        }
        beginDope({txAt(20), y0});
        if (!dopeMoving) {
            return 252;
        }
        moveDope({txAt(22), y0});
        finishDope();
        ReleaseCapture();
        if (boneKeys[0].contains(10) || boneKeys[0].contains(20) || boneKeys[1].contains(24) ||
            !boneKeys[0].contains(12) || !boneKeys[0].contains(14) || !boneKeys[0].contains(22) ||
            !boneKeys[1].contains(26) || !boneKeys[0].at(12) || boneKeys[0].at(12)->x != pose0.x ||
            boneKeys[0].curve(12).ease != mag::Ease::Hold) {
            return 253;
        }
        clearTimelineSelection();
        const bool unrelated0 = boneKeys[0].contains(80);
        const bool unrelated1 = boneKeys[1].contains(66);
        const bool gap = boneKeys[0].contains(70);
        frameIndex = 66;
        SendMessageW(w, WM_COMMAND, MAKEWPARAM(PasteKeys, BN_CLICKED), 0);
        if (!boneKeys[0].contains(66) || !boneKeys[0].contains(76) || !boneKeys[1].contains(80) ||
            boneKeys[0].curve(66).ease != mag::Ease::Hold ||
            boneKeys[0].contains(80) != unrelated0 || boneKeys[1].contains(66) != unrelated1 ||
            boneKeys[0].contains(70) != gap) {
            return 262;
        }
        restoreHistory(false);
        clearTimelineSelection();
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
    // A fresh clip carries the sampled anchor at its first frame, not the old timeline.
    frameIndex = 30;
    auto newTarget = foot;
    newTarget.x += 15;
    ikTracks[3][30] = newTarget;
    addClip(false);
    if (!ikTracks.contains(3) || ikTracks.at(3).size() != 1 || !ikTracks.at(3).at(0) ||
        std::hypot(ikTracks.at(3).at(0)->x - newTarget.x, ikTracks.at(3).at(0)->y - newTarget.y) >
            0.001f) {
        return 213;
    }
    // Releasing an anchor before adding another clip must not reactivate it.
    ikTracks[3][0] = std::nullopt;
    addClip(false);
    if (ikTracks.contains(3)) {
        return 214;
    }
    // Copy a key in one clip, then paste in a different clip without selecting a track.
    reset();
    model.bones = {{"clipboard_root", mag::noBone}};
    for (auto& f : model.frames) {
        f.bones = {mag::Pose{100, 100}};
    }
    captureKeys();
    addClip(false);
    const auto pasteDestination = project.active;
    if (project.clips.at(pasteDestination).name == mag::defaultPoseName ||
        model.frames.size() <= 7) {
        return 330;
    }
    switchClip(0);
    boneIndex = 0;
    renameBone = true;
    clearTimelineSelection();
    frameIndex = 5;
    auto copiedPose = mag::poseAt(model, {true, 0}, frameIndex).value();
    copiedPose.x += 37;
    writeKey({true, 0}, copiedPose);
    copySelection(false);
    switchClip(pasteDestination);
    if (selectedTarget() || keyClipboard.empty()) {
        return 257;
    }
    refreshInspector();
    if (!IsWindowEnabled(GetDlgItem(w, PasteKeys))) {
        return 258;
    }
    frameIndex = 7;
    SendMessageW(w, WM_COMMAND, MAKEWPARAM(PasteKeys, BN_CLICKED), 0);
    if (!boneKeys[0].contains(7) || !boneKeys[0].at(7) ||
        std::abs(boneKeys[0].at(7)->x - copiedPose.x) > 0.001f) {
        return 259;
    }
    switchClip(0);
    if (boneKeys[0].contains(7)) {
        return 260;
    }
    // Test the actual smart dial messages and editing an existing linked bone.
    reset();
    model.bones = {{"head", mag::noBone}};
    for (auto& f : model.frames) {
        f.bones = {mag::Pose{100, 100}};
    }
    captureKeys();
    renameBone = true;
    boneIndex = 0;
    inspectorPage = 2;
    refreshLists();
    refreshTimeline();
    SendDlgItemMessageW(w, SmartPreset, CB_SETCURSEL, 0, 0);
    smartPresetChanged();
    set(SmartName, L"Action");
    smartNew(false);
    if (smartControls().size() != 1 || smartControls()[0].effects[0].target != "head") {
        return 229;
    }
    set(SmartScaleX, L"1.25");
    set(SmartScaleY, L"0.8");
    SendMessageW(w, WM_COMMAND, MAKEWPARAM(SmartScaleY, EN_KILLFOCUS),
                 reinterpret_cast<LPARAM>(GetDlgItem(w, SmartScaleY)));
    const auto& d = smartControls()[0].effects[0].delta;
    if (d.scaleX != 1.25f || d.scaleY != 0.8f) {
        return 230;
    }
    frameIndex = 10;
    refreshTimeline();
    SendMessageW(w, WM_HSCROLL, MAKEWPARAM(TB_THUMBTRACK, 100),
                 reinterpret_cast<LPARAM>(GetDlgItem(w, SmartValue)));
    if (std::abs(previewFrame(10).bones[0].scaleX - 1.25f) > 0.0001f ||
        smartControls()[0].keys.contains(10)) {
        return 231;
    }
    SendMessageW(w, WM_HSCROLL, MAKEWPARAM(TB_THUMBPOSITION, 100),
                 reinterpret_cast<LPARAM>(GetDlgItem(w, SmartValue)));
    SendMessageW(w, WM_HSCROLL, MAKEWPARAM(TB_ENDTRACK, 0),
                 reinterpret_cast<LPARAM>(GetDlgItem(w, SmartValue)));
    if (smartControls()[0].keys.at(10) != 1 ||
        std::abs(previewFrame(10).bones[0].scaleY - 0.8f) > 0.0001f) {
        return 232;
    }
    // Pose inputs commit on focus loss, leaving the smart action intact.
    inspectorPage = 0;
    refreshTimeline();
    SendMessageW(w, WM_COMMAND, MAKEWPARAM(ScaleX, EN_SETFOCUS),
                 reinterpret_cast<LPARAM>(GetDlgItem(w, ScaleX)));
    set(ScaleX, L"2");
    SendMessageW(w, WM_COMMAND, MAKEWPARAM(ScaleX, EN_KILLFOCUS),
                 reinterpret_cast<LPARAM>(GetDlgItem(w, ScaleX)));
    if (model.frames[10].bones[0].scaleX != 2 ||
        std::abs(previewFrame(10).bones[0].scaleX - 2.5f) > 0.0001f) {
        return 233;
    }
    // Dial tracks are real timeline rows, with scalar clipboard and undoable keys.
    if (dopeRows() != transformRows() + 1) {
        return 234;
    }
    timelineContext = true;
    dopeFirstRow = dopeLastRow = transformRows();
    dopeFirstFrame = dopeLastFrame = 10;
    frameIndex = 10;
    copyDope();
    if (dopeClipboard.size() != 1 || dopeClipboard[0].dialKeys.at(0) != 1) {
        return 235;
    }
    frameIndex = 15;
    clearTimelineSelection();
    pasteDope();
    if (smartControls()[0].keys.at(15) != 1) {
        return 236;
    }
    timelineContext = true;
    dopeFirstRow = dopeLastRow = transformRows();
    dopeFirstFrame = dopeLastFrame = 15;
    dopeMoving = true;
    dopeDelta = 3;
    finishDope();
    if (smartControls()[0].keys.contains(15) || smartControls()[0].keys.at(18) != 1) {
        return 237;
    }
    deleteTimelineKeys();
    if (smartControls()[0].keys.contains(18) || !smartControls()[0].keys.contains(10)) {
        return 238;
    }
    // Import the synthetic Steam-style fixture produced by mag_tests through
    // the native editor path, with a real PNG replacing the dimension-probe stub.
    {
        auto fixtureName = fixture.wstring();
        const std::wstring suffix = L".magx.bin";
        if (!fixtureName.ends_with(suffix)) {
            return 321;
        }
        auto root =
            fs::path(fixtureName.substr(0, fixtureName.size() - suffix.size()) + L".msm_fixture");
        auto texture = root / L"gfx" / L"monsters" / L"fixture.png";
        fs::remove(texture);
        Bitmap atlasImage(128, 128, PixelFormat32bppARGB);
        atlasImage.SetPixel(0, 0, Color(255, 255, 0, 0));
        if (atlasImage.Save(texture.c_str(), &png) != Ok) {
            return 322;
        }
        // Original synthetic red/transparent image; no proprietary art or fixture.
        const unsigned char avifBytes[] = {
            0,   0,   0,   32,  102, 116, 121, 112, 97,  118, 105, 102, 0,   0,   0,   0,   97,
            118, 105, 102, 109, 105, 102, 49,  109, 105, 97,  102, 77,  65,  49,  66,  0,   0,
            1,   134, 109, 101, 116, 97,  0,   0,   0,   0,   0,   0,   0,   33,  104, 100, 108,
            114, 0,   0,   0,   0,   0,   0,   0,   0,   112, 105, 99,  116, 0,   0,   0,   0,
            0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   14,  112, 105, 116, 109,
            0,   0,   0,   0,   0,   1,   0,   0,   0,   44,  105, 108, 111, 99,  0,   0,   0,
            0,   68,  0,   0,   2,   0,   1,   0,   0,   0,   1,   0,   0,   1,   207, 0,   0,
            0,   63,  0,   2,   0,   0,   0,   1,   0,   0,   1,   174, 0,   0,   0,   33,  0,
            0,   0,   66,  105, 105, 110, 102, 0,   0,   0,   0,   0,   2,   0,   0,   0,   26,
            105, 110, 102, 101, 2,   0,   0,   0,   0,   1,   0,   0,   97,  118, 48,  49,  67,
            111, 108, 111, 114, 0,   0,   0,   0,   26,  105, 110, 102, 101, 2,   0,   0,   0,
            0,   2,   0,   0,   97,  118, 48,  49,  65,  108, 112, 104, 97,  0,   0,   0,   0,
            26,  105, 114, 101, 102, 0,   0,   0,   0,   0,   0,   0,   14,  97,  117, 120, 108,
            0,   2,   0,   1,   0,   1,   0,   0,   0,   195, 105, 112, 114, 112, 0,   0,   0,
            157, 105, 112, 99,  111, 0,   0,   0,   20,  105, 115, 112, 101, 0,   0,   0,   0,
            0,   0,   0,   128, 0,   0,   0,   128, 0,   0,   0,   16,  112, 105, 120, 105, 0,
            0,   0,   0,   3,   8,   8,   8,   0,   0,   0,   12,  97,  118, 49,  67,  129, 0,
            12,  0,   0,   0,   0,   19,  99,  111, 108, 114, 110, 99,  108, 120, 0,   1,   0,
            13,  0,   6,   128, 0,   0,   0,   14,  112, 105, 120, 105, 0,   0,   0,   0,   1,
            8,   0,   0,   0,   12,  97,  118, 49,  67,  129, 0,   28,  0,   0,   0,   0,   56,
            97,  117, 120, 67,  0,   0,   0,   0,   117, 114, 110, 58,  109, 112, 101, 103, 58,
            109, 112, 101, 103, 66,  58,  99,  105, 99,  112, 58,  115, 121, 115, 116, 101, 109,
            115, 58,  97,  117, 120, 105, 108, 105, 97,  114, 121, 58,  97,  108, 112, 104, 97,
            0,   0,   0,   0,   30,  105, 112, 109, 97,  0,   0,   0,   0,   0,   0,   0,   2,
            0,   1,   4,   1,   2,   131, 4,   0,   2,   4,   1,   5,   134, 7,   0,   0,   0,
            104, 109, 100, 97,  116, 18,  0,   10,  6,   24,  25,  191, 255, 97,  80,  50,  21,
            16,  96,  0,   0,   64,  180, 114, 45,  162, 200, 152, 32,  175, 70,  239, 30,  187,
            104, 148, 83,  72,  18,  0,   10,  9,   24,  25,  191, 255, 104, 128, 134, 131, 66,
            50,  48,  16,  129, 253, 253, 170, 64,  32,  130, 15,  144, 0,   0,   207, 204, 11,
            216, 108, 228, 143, 90,  41,  1,   93,  37,  228, 34,  74,  5,   138, 153, 70,  23,
            73,  222, 233, 128, 21,  102, 48,  208, 96,  146, 242, 92,  100, 128, 178, 176};
        auto avif = texture;
        avif.replace_extension(L".avif");
        {
            std::ofstream f(avif, std::ios::binary);
            f.write(reinterpret_cast<const char*>(avifBytes), sizeof avifBytes);
        }
        auto decodedAvif = readSheet(avif);
        if (decodedAvif.bitmap->GetWidth() != 128 || decodedAvif.bitmap->GetHeight() != 128 ||
            decodedAvif.pixels[4 * (32 + 64 * 128) + 3] < 250 ||
            decodedAvif.pixels[4 * (96 + 64 * 128) + 3] > 5) {
            return 326;
        }
        dirty = false;
        openMsmPath(root / L"xml_bin" / L"fixture.bin", false);
        if (!dirty || !currentBinPath.empty() || project.clips.size() != 3 ||
            model.bones.size() != 2 || model.bones[1].parent != 0 || model.frames.size() != 61 ||
            sheets.size() != 1 || !sheets[0].bitmap || boneKeys[1].size() >= 6 ||
            smartControls().size() != 1 || std::abs(model.frames[30].bones[1].x - 10) > 0.001f ||
            model.sprites.size() != 4) {
            return 323;
        }
        switchClip(1);
        if (!model.bones.empty() || model.frames.size() != 1) {
            return 324;
        }
        switchClip(0);
        if (model.bones.size() != 2 || model.frames.size() != 61 ||
            savedProject().textureSources.at("gfx/monsters/fixture.png") !=
                utf8(fs::absolute(avif).wstring())) {
            return 325;
        }
        fs::remove(avif);
        dirty = false;
        openMsmPath(root / L"xml_bin" / L"fixture.bin", false);
        if (savedProject().textureSources.at("gfx/monsters/fixture.png") !=
            utf8(fs::absolute(texture).wstring())) {
            return 327;
        }
        // All clips must expose the accumulated dials, with independent keys.
        dirty = false;
        openMsmPath(root / L"xml_bin" / L"shared.bin", false);
        if (project.clips.size() != 5 || smartControls().size() != 2 ||
            smartControls()[0].name != "Face variants" ||
            smartControls()[1].name != "Hand variants") {
            return 328;
        }
        switchClip(1);
        if (smartControls().size() != 2 ||
            std::abs(mag::smartValue(smartControls()[0], 0) - 1.0f / 3) > 0.001f) {
            return 329;
        }
        auto preview = mag::constrainedFrame(model, 0, ikTracks, smartControls(), 0, 2.0f / 3);
        if (model.sprites[preview.sprites.back().sprite].name != "Face:face03") {
            return 330;
        }
        switchClip(0);
        if (smartControls().size() != 2 || mag::smartValue(smartControls()[0], 0) != 0) {
            return 331;
        }
        toggleDefaultPose();
        if (smartControls().size() != 2 || smartControls()[0].effects.size() != 3) {
            return 332;
        }
        // Opening/switching clips must not silently replace a fitted custom Bezier.
        dirty = false;
        openMsmPath(root / L"xml_bin" / L"baked.bin", false);
        auto body = std::find_if(model.bones.begin(), model.bones.end(),
                                 [](const auto& b) { return b.name == "body"; });
        if (body == model.bones.end()) {
            return 333;
        }
        auto bodyIndex = static_cast<unsigned>(body - model.bones.begin());
        if (boneKeys[bodyIndex].size() != 2 ||
            boneKeys[bodyIndex].curve(0).ease != mag::Ease::Bezier) {
            return 334;
        }
    }
    return 0;
}

} // namespace magwin
