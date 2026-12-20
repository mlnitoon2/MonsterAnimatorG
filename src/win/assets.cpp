#include "editor_internal.hpp"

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
void relinkAtlasPath(std::size_t index, const fs::path& path) {
    auto full = fs::weakly_canonical(path);
    auto replacement = readSheet(full);
    const auto& old = model.atlases.at(index);
    if (replacement.bitmap->GetWidth() != old.width ||
        replacement.bitmap->GetHeight() != old.height) {
        throw std::runtime_error("Replacement sheet dimensions must match the original.");
    }
    // Preserve the runtime reference and every sprite's crop.
    rememberTexture(old.path, full);
    sheets.at(index) = std::move(replacement);
    dirty = true;
}
namespace {
bool promptForMissingSheet(std::size_t index) {
    const auto& atlas = model.atlases.at(index);
    auto message = L"Could not load sprite sheet:\n" + wide(atlas.path) +
                   L"\n\nExpected dimensions: " + std::to_wstring(atlas.width) + L" x " +
                   std::to_wstring(atlas.height) +
                   L"\n\nLocate the PNG now?\nChoose No to leave it missing.";
    if (MessageBoxW(mainWindow, message.c_str(), L"Missing sprite sheet",
                    MB_YESNO | MB_ICONWARNING) != IDYES) {
        return false;
    }
    for (;;) {
        wchar_t path[32768]{};
        if (!pick(path, L"PNG sprite sheet (*.png)\0*.png\0\0", L"png", false)) {
            return false;
        }
        try {
            relinkAtlasPath(index, path);
            return true;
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
void reloadSheets(bool promptMissing) {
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
    bool relinked = false;
    if (promptMissing && missing) {
        for (std::size_t i = 0; i < sheets.size(); ++i) {
            if (!sheets[i].bitmap && promptForMissingSheet(i)) {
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
    status(firstImage ? L"Sheet imported. Stage resized." : L"Sheet imported.");
}
void relinkAtlas() {
    if (atlasIndex < 0) {
        throw std::runtime_error("Select a missing or existing texture in Texture paths.");
    }
    wchar_t path[32768]{};
    if (!pick(path, L"PNG sprite sheet (*.png)\0*.png\0\0", L"png", false)) {
        return;
    }
    relinkAtlasPath(static_cast<std::size_t>(atlasIndex), path);
    refreshLists();
    refreshTimeline();
    status(L"Texture relinked.");
}
void importSheet() {
    wchar_t path[32768]{};
    if (pick(path, L"PNG sprite sheet (*.png)\0*.png\0\0", L"png", false)) {
        importSheetPath(path);
    }
}

} // namespace magwin
