#include "editor_internal.hpp"
#include <avif/avif.h>

namespace magwin {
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
    // Imported Moho atlases are written beside their project. Moving the BIN and
    // generated PNG together should work even without the original machine's registry.
    auto filename = fs::path(wide(name)).filename();
    if (!projectDirectory.empty() && filename.wstring().find(L"_MAG_atlas") != std::wstring::npos) {
        auto beside = projectDirectory / filename;
        if (fs::is_regular_file(beside, ec)) {
            return beside;
        }
    }
    if (auto it = knownTextures.find(name);
        it != knownTextures.end() && fs::is_regular_file(it->second, ec)) {
        return it->second;
    }
    nearby = findTextureNear(fs::current_path(), name);
    if (!nearby.empty()) {
        return nearby;
    }
    throw std::runtime_error("Texture missing. Relink the PNG or AVIF in the Textures tab.");
}
namespace {
std::unique_ptr<Bitmap> readAvifBitmap(const fs::path& path) {
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || !size || size > 128u * 1024u * 1024u) {
        throw std::runtime_error("Could not read AVIF or file exceeds 128 MiB.");
    }
    std::ifstream in(path, std::ios::binary);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
        throw std::runtime_error("Could not read AVIF.");
    }
    std::unique_ptr<avifDecoder, decltype(&avifDecoderDestroy)> decoder(avifDecoderCreate(),
                                                                        avifDecoderDestroy);
    std::unique_ptr<avifImage, decltype(&avifImageDestroy)> image(avifImageCreateEmpty(),
                                                                  avifImageDestroy);
    if (!decoder || !image) {
        throw std::runtime_error("Could not allocate AVIF decoder.");
    }
    decoder->maxThreads = 2;
    decoder->imageDimensionLimit = 8192;
    decoder->imageSizeLimit = 8192u * 8192u;
    decoder->imageCountLimit = 1;
    auto result = avifDecoderReadMemory(decoder.get(), image.get(), bytes.data(), bytes.size());
    if (result != AVIF_RESULT_OK) {
        throw std::runtime_error(std::string("AVIF decode failed: ") + avifResultToString(result));
    }
    const auto w = image->width, h = image->height;
    if (!w || !h || w > 8192 || h > 8192) {
        throw std::runtime_error("AVIF dimensions exceed MAG's 8192 px limit.");
    }
    avifRGBImage rgb;
    avifRGBImageSetDefaults(&rgb, image.get());
    rgb.depth = 8;
    rgb.format = AVIF_RGB_FORMAT_BGRA;
    rgb.alphaPremultiplied = AVIF_FALSE;
    std::vector<std::uint8_t> pixels(std::size_t(w) * h * 4);
    rgb.pixels = pixels.data();
    rgb.rowBytes = w * 4;
    result = avifImageYUVToRGB(image.get(), &rgb);
    if (result != AVIF_RESULT_OK) {
        throw std::runtime_error(std::string("AVIF color conversion failed: ") +
                                 avifResultToString(result));
    }
    auto bitmap =
        std::make_unique<Bitmap>(static_cast<INT>(w), static_cast<INT>(h), PixelFormat32bppARGB);
    Rect rect(0, 0, static_cast<INT>(w), static_cast<INT>(h));
    BitmapData bits{};
    if (bitmap->GetLastStatus() != Ok ||
        bitmap->LockBits(&rect, ImageLockModeWrite, PixelFormat32bppARGB, &bits) != Ok) {
        throw std::runtime_error("Could not allocate AVIF bitmap.");
    }
    for (UINT y = 0; y < h; ++y) {
        std::memcpy(static_cast<std::uint8_t*>(bits.Scan0) +
                        static_cast<std::ptrdiff_t>(y) * bits.Stride,
                    pixels.data() + std::size_t(y) * rgb.rowBytes, rgb.rowBytes);
    }
    bitmap->UnlockBits(&bits);
    return bitmap;
}
} // namespace
Sheet readSheet(const fs::path& path) {
    Sheet s;
    auto extension = path.extension().wstring();
    for (auto& c : extension) {
        if (c >= L'A' && c <= L'Z') {
            c += L'a' - L'A';
        }
    }
    s.bitmap = extension == L".avif" ? readAvifBitmap(path)
                                     : std::make_unique<Bitmap>(path.c_str(), FALSE);
    if (s.bitmap->GetLastStatus() != Ok) {
        throw std::runtime_error("Could not open sprite sheet.");
    }
    const auto w = s.bitmap->GetWidth(), h = s.bitmap->GetHeight();
    if (!w || !h || w > 8192 || h > 8192) {
        throw std::runtime_error("Selected sprite sheet is " + std::to_string(w) + " x " +
                                 std::to_string(h) + " px; MAG supports 1-8192 px per dimension.");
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
namespace {
std::wstring dimensions(UINT width, UINT height) {
    return std::to_wstring(width) + L" x " + std::to_wstring(height) + L" px";
}
bool matches(const Sheet& sheet, const mag::Atlas& atlas) {
    return sheet.bitmap && sheet.bitmap->GetWidth() == atlas.width &&
           sheet.bitmap->GetHeight() == atlas.height;
}
struct TextureMismatch {
    const mag::Atlas& atlas;
    const fs::path& file;
    UINT width, height;
};
constexpr int RepairScale = 401, RepairCanvas = 402, RepairBrowse = 403;
INT_PTR CALLBACK textureMismatchDialog(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        const auto& info = *reinterpret_cast<const TextureMismatch*>(lp);
        SetWindowTextW(w, L"Texture dimensions do not match");
        auto control = [&](const wchar_t* cls, const wchar_t* label, DWORD style, int x, int y,
                           int width, int height, int id, DWORD ex = 0) {
            RECT r{x, y, x + width, y + height};
            MapDialogRect(w, &r);
            auto child = CreateWindowExW(ex, cls, label, WS_CHILD | WS_VISIBLE | style, r.left,
                                         r.top, r.right - r.left, r.bottom - r.top, w,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                         GetModuleHandleW(nullptr), nullptr);
            SendMessageW(child, WM_SETFONT,
                         reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
            return child;
        };
        auto expected =
            L"Required by the existing rig: " + dimensions(info.atlas.width, info.atlas.height);
        auto actual = L"Selected image: " + dimensions(info.width, info.height);
        control(L"STATIC", expected.c_str(), 0, 10, 8, 310, 13, -1);
        control(L"STATIC", actual.c_str(), 0, 10, 23, 310, 13, -1);
        auto paths = L"Texture: " + wide(info.atlas.path) + L"\r\nFile: " + info.file.wstring();
        control(L"EDIT", paths.c_str(), ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL,
                10, 39, 310, 33, -1, WS_EX_CLIENTEDGE);
        control(L"STATIC",
                L"Repair a copy of the PNG without changing sprite crops, pivots or keys.", 0, 10,
                79, 310, 21, -1);
        control(L"BUTTON", L"Resize image to required size", WS_TABSTOP | BS_PUSHBUTTON, 10, 105,
                310, 19, RepairScale);
        control(L"STATIC",
                L"Scales the whole sheet (can stretch artwork if its aspect ratio changed).", 0, 16,
                127, 304, 22, -1);
        control(L"BUTTON", L"Resize canvas only", WS_TABSTOP | BS_PUSHBUTTON, 10, 154, 310, 19,
                RepairCanvas);
        control(L"STATIC",
                L"Preserves pixels and their top-left coordinates. Adds transparent space or crops "
                L"the right/bottom edges.",
                0, 16, 176, 304, 29, -1);
        control(L"BUTTON", L"Choose another PNG", WS_TABSTOP | BS_PUSHBUTTON, 10, 214, 150, 19,
                RepairBrowse);
        control(L"BUTTON", L"Cancel", WS_TABSTOP | BS_DEFPUSHBUTTON, 245, 214, 75, 19, IDCANCEL);
        SetFocus(GetDlgItem(w, IDCANCEL));
        return FALSE;
    }
    if (msg == WM_COMMAND) {
        auto id = LOWORD(wp);
        if (id == RepairScale || id == RepairCanvas || id == RepairBrowse || id == IDCANCEL) {
            EndDialog(w, id);
            return TRUE;
        }
    }
    if (msg == WM_CLOSE) {
        EndDialog(w, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}
TextureRepair askTextureRepair(const mag::Atlas& atlas, const fs::path& file, const Sheet& sheet) {
    TextureMismatch info{atlas, file, sheet.bitmap->GetWidth(), sheet.bitmap->GetHeight()};
    struct alignas(4) Template {
        DLGTEMPLATE dialog;
        WORD menu = 0, windowClass = 0, title = 0;
    } t{};
    t.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
    t.dialog.cx = 330;
    t.dialog.cy = 244;
    auto choice = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &t.dialog, mainWindow,
                                          textureMismatchDialog, reinterpret_cast<LPARAM>(&info));
    switch (choice) {
    case RepairScale:
        return TextureRepair::ScaleImage;
    case RepairCanvas:
        return TextureRepair::ResizeCanvas;
    case RepairBrowse:
        return TextureRepair::Browse;
    case -1: {
        // Even if the native dialog fails, report both sizes.
        auto error = L"Required: " + dimensions(atlas.width, atlas.height) + L"\nSelected: " +
                     dimensions(info.width, info.height);
        throw std::runtime_error(utf8(error));
    }
    default:
        return TextureRepair::Cancel;
    }
}
fs::path suggestedRepairPath(const fs::path& source, const mag::Atlas& atlas) {
    auto stem = source.stem().wstring() + L"_MAG_" + std::to_wstring(atlas.width) + L"x" +
                std::to_wstring(atlas.height);
    auto folder = source.parent_path();
    auto output = folder / (stem + L".png");
    for (unsigned n = 2; fs::exists(output); ++n) {
        if (n > 10000) {
            throw std::runtime_error("Too many repaired textures in this folder.");
        }
        output = folder / (stem + L"_" + std::to_wstring(n) + L".png");
    }
    return output;
}
std::optional<fs::path> pickRepairDestination(const fs::path& source, const mag::Atlas& atlas) {
    auto suggested = suggestedRepairPath(source, atlas).wstring();
    if (suggested.size() >= 32768) {
        throw std::runtime_error("Corrected texture filename is too long.");
    }
    for (;;) {
        wchar_t path[32768]{};
        std::copy(suggested.begin(), suggested.end(), path);
        if (!pick(path, L"PNG sprite sheet (*.png)\0*.png\0\0", L"png", true)) {
            return {};
        }
        auto dest = fs::absolute(path).lexically_normal();
        auto ext = dest.extension().wstring();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](wchar_t c) { return wchar_t(std::towlower(c)); });
        if (ext == L".png" && !fs::exists(dest)) {
            return dest;
        }
        MessageBoxW(mainWindow,
                    L"Choose a new .png filename. MAG never overwrites the original or an existing "
                    L"file during a texture repair.",
                    L"Save corrected texture", MB_OK | MB_ICONWARNING);
        suggested = suggestedRepairPath(source, atlas).wstring();
    }
}
void writeRepairedSheet(const Sheet& source, const mag::Atlas& atlas, TextureRepair repair,
                        const fs::path& output) {
    if (fs::exists(output)) {
        throw std::runtime_error("The corrected texture must use a new filename.");
    }
    const auto width = source.bitmap->GetWidth(), height = source.bitmap->GetHeight();
    Bitmap corrected(atlas.width, atlas.height, PixelFormat32bppARGB);
    if (corrected.GetLastStatus() != Ok) {
        throw std::runtime_error("Could not allocate the corrected texture.");
    }
    if (repair == TextureRepair::ResizeCanvas) {
        // Copy exactly, in straight BGRA, so odd dimensions and transparent
        // pixels survive without resampling. Only right/bottom are padded/cropped.
        const UINT copyW = std::min(width, atlas.width), copyH = std::min(height, atlas.height);
        Rect rect(0, 0, static_cast<INT>(atlas.width), static_cast<INT>(atlas.height));
        BitmapData bits{};
        if (corrected.LockBits(&rect, ImageLockModeWrite, PixelFormat32bppARGB, &bits) != Ok) {
            throw std::runtime_error("Could not access the corrected texture.");
        }
        for (UINT y = 0; y < atlas.height; ++y) {
            auto row = static_cast<std::uint8_t*>(bits.Scan0) +
                       static_cast<std::ptrdiff_t>(y) * bits.Stride;
            std::memset(row, 0, std::size_t(atlas.width) * 4);
            if (y < copyH) {
                std::memcpy(row, source.pixels.data() + std::size_t(y) * width * 4,
                            std::size_t(copyW) * 4);
            }
        }
        if (corrected.UnlockBits(&bits) != Ok) {
            throw std::runtime_error("Could not finish the corrected texture.");
        }
    } else if (repair == TextureRepair::ScaleImage) {
        Graphics g(&corrected);
        g.SetCompositingMode(CompositingModeSourceCopy);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        ImageAttributes edges;
        edges.SetWrapMode(WrapModeTileFlipXY);
        if (g.Clear(Color(0, 0, 0, 0)) != Ok ||
            g.DrawImage(source.bitmap.get(),
                        Rect(0, 0, static_cast<INT>(atlas.width), static_cast<INT>(atlas.height)),
                        0, 0, static_cast<INT>(width), static_cast<INT>(height), UnitPixel,
                        &edges) != Ok) {
            throw std::runtime_error("Could not resize the texture.");
        }
    } else {
        throw std::runtime_error("No texture repair selected.");
    }
    const CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    auto temp = output;
    temp += L".magtmp_" + std::to_wstring(GetCurrentProcessId()) + L"_" +
            std::to_wstring(GetTickCount64());
    // Write a separate temporary PNG and publish without replacement. A failed
    // repair or a race with another file cannot destroy any existing image.
    if (corrected.Save(temp.c_str(), &png) != Ok ||
        !MoveFileExW(temp.c_str(), output.c_str(), MOVEFILE_WRITE_THROUGH)) {
        std::error_code ec;
        fs::remove(temp, ec);
        throw std::runtime_error(
            "Could not save the corrected PNG. Choose a writable new filename.");
    }
}
// The path and decoded sheet are changed only after successfully writing and
// reading the corrected copy. No atlas geometry or authored animation is edited.
bool prepareReplacement(Sheet& sheet, fs::path& full, const mag::Atlas& atlas,
                        TextureRepair repair = TextureRepair::Ask,
                        const fs::path& destination = {}) {
    while (!matches(sheet, atlas)) {
        const auto choice =
            repair == TextureRepair::Ask ? askTextureRepair(atlas, full, sheet) : repair;
        if (choice == TextureRepair::Cancel) {
            return false;
        }
        if (choice == TextureRepair::Browse) {
            wchar_t path[32768]{};
            if (!pick(path, L"Sprite sheet (*.png;*.avif)\0*.png;*.avif\0\0", L"png", false)) {
                return false;
            }
            full = fs::weakly_canonical(path);
            sheet = readSheet(full);
            continue;
        }
        auto output = destination.empty()
                          ? pickRepairDestination(full, atlas)
                          : std::optional<fs::path>{fs::absolute(destination).lexically_normal()};
        if (!output) {
            return false;
        }
        writeRepairedSheet(sheet, atlas, choice, *output);
        auto corrected = readSheet(*output);
        if (!matches(corrected, atlas)) {
            throw std::runtime_error("Corrected PNG verification failed.");
        }
        full = fs::weakly_canonical(*output);
        sheet = std::move(corrected);
    }
    return true;
}
bool promptForMissingSheet(std::size_t index) {
    const auto& atlas = model.atlases.at(index);
    auto message = L"Could not load sprite sheet:\n" + wide(atlas.path) +
                   L"\n\nRequired dimensions: " + dimensions(atlas.width, atlas.height) +
                   L"\n\nLocate the PNG now?\nChoose No to leave it missing.";
    if (MessageBoxW(mainWindow, message.c_str(), L"Missing sprite sheet",
                    MB_YESNO | MB_ICONWARNING) != IDYES) {
        return false;
    }
    for (;;) {
        wchar_t path[32768]{};
        if (!pick(path, L"Sprite sheet (*.png;*.avif)\0*.png;*.avif\0\0", L"png", false)) {
            return false;
        }
        try {
            return relinkAtlasPath(index, path);
        } catch (const std::exception& e) {
            auto error = wide(e.what()) + L"\n\nSelect another PNG?";
            if (MessageBoxW(mainWindow, error.c_str(), L"Cannot relink sprite sheet",
                            MB_RETRYCANCEL | MB_ICONWARNING) != IDRETRY) {
                return false;
            }
        }
    }
}
} // namespace

bool relinkAtlasPath(std::size_t index, const fs::path& path, TextureRepair repair,
                     const fs::path& destination) {
    auto full = fs::weakly_canonical(path);
    const auto& old = model.atlases.at(index);
    Sheet replacement;
    try {
        replacement = readSheet(full);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string(e.what()) + "\nRequired by the rig: " +
                                 utf8(dimensions(old.width, old.height)));
    }
    if (!prepareReplacement(replacement, full, old, repair, destination)) {
        return false;
    }
    // Preserve the runtime reference and every sprite's crop.
    rememberTexture(old.path, full);
    sheets.at(index) = std::move(replacement);
    dirty = true;
    return true;
}
void reloadSheets(bool promptMissing) {
    sheets.clear();
    sheets.resize(model.atlases.size());
    std::vector<bool> prompted(sheets.size());
    std::size_t missing = 0;
    bool relinked = false;
    for (std::size_t i = 0; i < model.atlases.size(); ++i) {
        try {
            const auto& a = model.atlases[i];
            auto source = resolveTexture(a.path);
            auto sheet = readSheet(source);
            if (!matches(sheet, a)) {
                if (!promptMissing) {
                    ++missing;
                    continue;
                }
                prompted[i] = true;
                if (!prepareReplacement(sheet, source, a)) {
                    ++missing;
                    continue;
                }
                rememberTexture(a.path, source);
                dirty = true;
                relinked = true;
            } else {
                localTextures[a.path] = fs::absolute(source);
            }
            sheets[i] = std::move(sheet);
        } catch (const std::exception& e) {
            if (prompted[i]) {
                auto msg = wide(e.what()) + L"\nYou can relink this texture manually.";
                MessageBoxW(mainWindow, msg.c_str(), L"Texture repair failed",
                            MB_OK | MB_ICONWARNING);
            }
            ++missing;
        }
    }
    if (promptMissing && missing) {
        for (std::size_t i = 0; i < sheets.size(); ++i) {
            if (!sheets[i].bitmap && !prompted[i] && promptForMissingSheet(i)) {
                --missing;
                relinked = true;
            }
        }
    }
    status(missing    ? L"Relink " + std::to_wstring(missing) + L" missing sheets."
           : relinked ? L"Sheets relinked. Save to keep changes."
                      : L"Sheets loaded.");
    refreshLists();
    repaint();
}
void importSheetPath(const fs::path& input) {
    fs::path full = fs::weakly_canonical(input);
    auto relative = texturePath(full);
    auto replacement = readSheet(full);
    std::optional<mag::Atlas> expected;
    std::optional<std::size_t> existing;
    auto collect = [&](const mag::Atlas& a) {
        if (a.path != relative) {
            return;
        }
        if (expected && (expected->width != a.width || expected->height != a.height)) {
            auto msg = L"Clips disagree about the dimensions required for this texture: " +
                       dimensions(expected->width, expected->height) + L" and " +
                       dimensions(a.width, a.height) +
                       L". Import the PNG under a different filename or folder.";
            throw std::runtime_error(utf8(msg));
        }
        expected = a;
    };
    for (std::size_t i = 0; i < model.atlases.size(); ++i) {
        if (model.atlases[i].path == relative) {
            existing = i;
            collect(model.atlases[i]);
        }
    }
    for (std::size_t i = 0; i < project.clips.size(); ++i) {
        if (i == project.active) {
            continue;
        }
        for (const auto& atlas : project.clips[i].animation.atlases) {
            collect(atlas);
        }
    }
    if (expected) {
        const bool mismatch = !matches(replacement, *expected);
        if (mismatch && !prepareReplacement(replacement, full, *expected)) {
            status(L"Texture import cancelled.");
            return;
        }
        bool same = false;
        try {
            same = fs::equivalent(resolveTexture(relative), full);
        } catch (...) {
        }
        if (!mismatch && !same && (!existing || sheets[*existing].bitmap) &&
            MessageBoxW(mainWindow,
                        L"A different PNG already uses this runtime path. Use the selected PNG for "
                        L"all matching clips?",
                        L"Duplicate texture path", MB_YESNO | MB_ICONQUESTION) != IDYES) {
            return;
        }
        if (existing) {
            rememberTexture(relative, full);
            sheets[*existing] = std::move(replacement);
            atlasIndex = static_cast<int>(*existing);
            showSheet = true;
            scenePage = 0;
            dirty = true;
            relayout();
            refreshLists();
            repaint();
            status(mismatch ? L"Corrected texture saved and linked. Save BIN to keep the link."
                            : L"Texture relinked.");
            return;
        }
    }
    if (model.atlases.size() >= 64) {
        throw std::runtime_error("Atlas limit reached.");
    }
    remember();
    rememberTexture(relative, full);
    const bool firstImage = model.atlases.empty();
    if (firstImage) {
        model.width = replacement.bitmap->GetWidth();
        model.height = replacement.bitmap->GetHeight();
        rigZoom = {};
        set(CanvasW, std::to_wstring(model.width));
        set(CanvasH, std::to_wstring(model.height));
    }
    model.atlases.push_back(
        {relative, replacement.bitmap->GetWidth(), replacement.bitmap->GetHeight()});
    sheets.push_back(std::move(replacement));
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
    status(firstImage ? L"Sheet imported. Stage resized." : L"Sheet imported.");
}
void relinkAtlas() {
    if (atlasIndex < 0) {
        throw std::runtime_error("Select a missing or existing texture in Texture paths.");
    }
    wchar_t path[32768]{};
    if (!pick(path, L"Sprite sheet (*.png;*.avif)\0*.png;*.avif\0\0", L"png", false)) {
        return;
    }
    if (!relinkAtlasPath(static_cast<std::size_t>(atlasIndex), path)) {
        status(L"Texture relink cancelled.");
        return;
    }
    refreshLists();
    refreshTimeline();
    repaint();
    status(L"Texture relinked. Save BIN to keep the new link.");
}
void importSheet() {
    wchar_t path[32768]{};
    if (pick(path, L"Sprite sheet (*.png;*.avif)\0*.png;*.avif\0\0", L"png", false)) {
        importSheetPath(path);
    }
}

} // namespace magwin
