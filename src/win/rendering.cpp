#include "editor_internal.hpp"
#include "mag/clip_line.hpp"

#include <future>
#include <thread>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

namespace magwin {
void checker(Graphics& g, const RectF& r) {
    HatchBrush brush(HatchStyleLargeCheckerBoard, Color(255, 61, 65, 73), Color(255, 48, 52, 60));
    g.FillRectangle(&brush, r);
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
// Intersect in stage space before switching to sprite-local coordinates.
struct ScopedCut {
    Graphics& g;
    GraphicsState state{};
    bool active;
    ScopedCut(Graphics& graphics, double bottom, float scale, float x, float y)
        : g(graphics), active(bottom != mag::noClip) {
        if (!active) {
            return;
        }
        state = g.Save();
        g.ResetTransform();
        g.SetClip(RectF(x, y, model.width * scale,
                        std::clamp(float(bottom), 0.f, float(model.height)) * scale),
                  CombineModeIntersect);
    }
    ~ScopedCut() {
        if (active) {
            g.Restore(state);
        }
    }
};
static void drawParticles(Graphics& g, const auto& world, const std::vector<float>& alpha,
                          std::size_t index, float scale, float x, float y) {
    const mag::ClipLines cuts(model, world);
    for (auto& p : mag::particlesAt(model, index)) {
        auto& s = model.sprites[p.sprite];
        auto* bmp = sheets.at(s.atlas).bitmap.get();
        if (!bmp) {
            continue;
        }
        ScopedCut cut(g, cuts[p.bone], scale, x, y);
        auto t = compose(world[p.bone], transform(p.pose));
        auto rgb = mag::tintAt(model, s.name, index);
        ColorMatrix cm = {{{(rgb >> 16) / 255.f, 0, 0, 0, 0},
                           {0, ((rgb >> 8) & 255) / 255.f, 0, 0, 0},
                           {0, 0, (rgb & 255) / 255.f, 0, 0},
                           {0, 0, 0, p.pose.opacity * alpha[p.bone], 0},
                           {0, 0, 0, 0, 1}}};
        ImageAttributes attr;
        attr.SetColorMatrix(&cm);
        Matrix m(t.a * scale, t.b * scale, t.c * scale, t.d * scale, x + t.x * scale,
                 y + t.y * scale);
        g.SetTransform(&m);
        g.DrawImage(bmp, RectF(-s.pivotX, -s.pivotY, float(s.crop.width), float(s.crop.height)),
                    float(s.crop.x), float(s.crop.y), float(s.crop.width), float(s.crop.height),
                    UnitPixel, &attr);
    }
}
static void renderCleanScaled(Graphics& g, const mag::Frame& frame, std::size_t sampleIndex,
                              float scale) {
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    auto world = worldBones(frame);
    const mag::ClipLines cuts(model, world);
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
        auto rgb = mag::tintAt(model, s.name, sampleIndex);
        cm.m[0][0] *= (rgb >> 16) / 255.f;
        cm.m[1][1] *= ((rgb >> 8) & 255) / 255.f;
        cm.m[2][2] *= (rgb & 255) / 255.f;
        attr.SetColorMatrix(&cm);
        ScopedCut cut(g, cuts[s.bone], scale, 0, 0);
        if (auto mesh = meshFor(s)) {
            drawWeighted(g, frame, entry, mag::sampleMesh(*mesh, sampleIndex), bmp, attr, 0, 0,
                         scale);
        } else {
            Matrix m(t.a * scale, t.b * scale, t.c * scale, t.d * scale, t.x * scale, t.y * scale);
            g.SetTransform(&m);
            g.DrawImage(bmp, RectF(-s.pivotX, -s.pivotY, float(s.crop.width), float(s.crop.height)),
                        float(s.crop.x), float(s.crop.y), float(s.crop.width), float(s.crop.height),
                        UnitPixel, opacity == 1.0f && rgb == 0xffffff ? nullptr : &attr);
        }
    }
    drawParticles(g, world, alpha, sampleIndex, scale, 0, 0);
    g.ResetTransform();
}
void renderClean(Graphics& g, const mag::Frame& frame, std::size_t sampleIndex) {
    renderCleanScaled(g, frame, sampleIndex, 1.0f);
}
fs::path sequenceFile(const fs::path& output, std::size_t frame) {
    auto index = std::to_wstring(frame + 1);
    index = std::wstring(index.size() < 5 ? 5 - index.size() : 0, L'0') + index;
    return output.parent_path() / (output.stem().wstring() + L"_" + index + L".png");
}
namespace {
// The editor's pose sampler and GDI+ textures are UI-thread-owned. Render one
// small frame at a time; only owned BGRA bytes and the writer enter the worker.
class GifProgress {
    HWND window = nullptr, label = nullptr, bar = nullptr;
    bool cancelled = false;
    static LRESULT CALLBACK procedure(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        }
        auto* self = reinterpret_cast<GifProgress*>(GetWindowLongPtrW(w, GWLP_USERDATA));
        if (self && (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL))) {
            self->cancelled = true;
            EnableWindow(GetDlgItem(w, IDCANCEL), FALSE);
            SetWindowTextW(self->label, L"Cancelling...");
            return 0;
        }
        return DefWindowProcW(w, msg, wp, lp);
    }

  public:
    explicit GifProgress(const wchar_t* title = L"Export GIF") {
        auto instance = GetModuleHandleW(nullptr);
        WNDCLASSW wc{};
        wc.lpfnWndProc = procedure;
        wc.hInstance = instance;
        wc.lpszClassName = L"MAG_GifProgress";
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            throw std::runtime_error("Could not open export progress.");
        }
        RECT owner{};
        GetWindowRect(mainWindow, &owner);
        window = CreateWindowExW(
            WS_EX_DLGMODALFRAME, wc.lpszClassName, title, WS_POPUP | WS_CAPTION | WS_SYSMENU,
            (owner.left + owner.right - 360) / 2, (owner.top + owner.bottom - 150) / 2, 360, 150,
            mainWindow, nullptr, instance, this);
        if (!window) {
            throw std::runtime_error("Could not open export progress.");
        }
        label = CreateWindowW(L"STATIC", L"Preparing frames...", WS_CHILD | WS_VISIBLE, 16, 12, 310,
                              22, window, nullptr, instance, nullptr);
        bar = CreateWindowW(PROGRESS_CLASSW, nullptr, WS_CHILD | WS_VISIBLE, 16, 40, 310, 18,
                            window, nullptr, instance, nullptr);
        auto cancel = CreateWindowW(
            L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 244, 70, 82, 26, window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDCANCEL)), instance, nullptr);
        if (!label || !bar || !cancel) {
            DestroyWindow(window);
            throw std::runtime_error("Could not create export controls.");
        }
        auto font = GetStockObject(DEFAULT_GUI_FONT);
        for (auto child : {label, cancel}) {
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        }
        SendMessageW(bar, PBM_SETRANGE32, 0, 1000);
        EnableWindow(mainWindow, FALSE);
        ShowWindow(window, SW_SHOW);
        UpdateWindow(window);
    }
    ~GifProgress() {
        EnableWindow(mainWindow, TRUE);
        DestroyWindow(window);
        SetActiveWindow(mainWindow);
    }
    GifProgress(const GifProgress&) = delete;
    GifProgress& operator=(const GifProgress&) = delete;

    void pump() {
        MSG msg{};
        // Do not dispatch editor commands/timers while sampling the live model.
        // Keep the modal progress window and every editor paint responsive.
        while (PeekMessageW(&msg, window, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                PostQuitMessage(static_cast<int>(msg.wParam));
                cancelled = true;
                break;
            }
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
                SendMessageW(window, WM_CLOSE, 0, 0);
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        while (PeekMessageW(&msg, mainWindow, WM_PAINT, WM_PAINT, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                PostQuitMessage(static_cast<int>(msg.wParam));
                cancelled = true;
                break;
            }
            DispatchMessageW(&msg);
        }
    }
    bool update(std::size_t done, std::size_t total) {
        pump();
        if (cancelled) {
            return false;
        }
        auto message =
            L"Exporting frame " + std::to_wstring(done) + L" / " + std::to_wstring(total);
        SetWindowTextW(label, message.c_str());
        SendMessageW(bar, PBM_SETPOS, total ? done * 1000 / total : 1000, 0);
        return true;
    }
    bool wait(std::future<void>& job) {
        if (!job.valid()) {
            return !cancelled;
        }
        while (job.wait_for(std::chrono::milliseconds(12)) != std::future_status::ready) {
            pump();
        }
        job.get();
        pump();
        return !cancelled;
    }
};

enum class ExportFormat { Mp4, Gif, Frame, Sequence, Bin };
struct ExportSettings {
    ExportFormat format = ExportFormat::Mp4;
    unsigned resolution = 720;
    unsigned quality = 0; // Compact, balanced, high.
    bool audio = true;
    bool loop = true;
};

struct ExportSize {
    unsigned width, height;
    float scale;
};

// A preset is a bounding box, not a forced aspect ratio. Rotate the box for
// portrait artwork, and retain the original canvas when Native is selected.
ExportSize exportSize(unsigned resolution, bool video) {
    const unsigned w = std::max(1u, model.width), h = std::max(1u, model.height);
    double scale = 1.0;
    if (resolution || video) {
        const unsigned shortSide = resolution ? resolution : 2160;
        const unsigned longSide = (shortSide * 16 + 8) / 9;
        const double fit = std::min(double(w >= h ? longSide : shortSide) / w,
                                    double(w >= h ? shortSide : longSide) / h);
        scale = resolution ? fit : std::min(1.0, fit);
    }
    auto dimension = [&](unsigned n) {
        const auto value = std::max(1u, static_cast<unsigned>(std::lround(n * scale)));
        return video ? std::max(48u, (value + 1u) & ~1u) : value;
    };
    return {dimension(w), dimension(h), static_cast<float>(scale)};
}

UINT32 videoBitrate(ExportSize size, unsigned fps, unsigned quality) {
    constexpr std::uint64_t divisors[] = {20, 10, 5};
    constexpr std::uint64_t caps[] = {12000000, 24000000, 48000000};
    quality = std::min(quality, 2u);
    return static_cast<UINT32>(
        std::clamp(std::uint64_t(size.width) * size.height * fps / divisors[quality],
                   std::uint64_t(96000), caps[quality]));
}

constexpr int formatField = 501, resolutionField = 502, qualityField = 503, audioField = 504,
              loopField = 505, exportDetails = 506, resolutionLabel = 507, qualityLabel = 508;
constexpr unsigned resolutions[] = {0, 360, 480, 720, 1080, 1440, 2160};
constexpr const wchar_t* resolutionNames[] = {
    L"Native canvas",   L"360p", L"480p", L"720p (HD)", L"1080p (Full HD)", L"1440p (2K / QHD)",
    L"2160p (4K / UHD)"};
constexpr const wchar_t* formatNames[] = {L"MP4 video", L"Animated GIF", L"PNG - current frame",
                                          L"PNG - image sequence", L"BIN - editable project"};
constexpr const wchar_t* qualityNames[] = {L"Compact (small file)", L"Balanced", L"High quality"};

ExportSettings readExportSettings(HWND w) {
    ExportSettings options;
    auto index = [&](int id, int maximum) {
        return static_cast<unsigned>(std::clamp(
            static_cast<int>(SendDlgItemMessageW(w, id, CB_GETCURSEL, 0, 0)), 0, maximum));
    };
    options.format = static_cast<ExportFormat>(index(formatField, 4));
    options.resolution = resolutions[index(resolutionField, 6)];
    options.quality = index(qualityField, 2);
    options.audio = IsDlgButtonChecked(w, audioField) == BST_CHECKED;
    options.loop = IsDlgButtonChecked(w, loopField) == BST_CHECKED;
    return options;
}

void refreshExportDialog(HWND w) {
    const auto options = readExportSettings(w);
    const bool video = options.format == ExportFormat::Mp4;
    const bool gif = options.format == ExportFormat::Gif;
    const bool bin = options.format == ExportFormat::Bin;
    for (int id : {resolutionField, resolutionLabel}) {
        EnableWindow(GetDlgItem(w, id), !bin);
    }
    for (int id : {qualityField, qualityLabel}) {
        EnableWindow(GetDlgItem(w, id), video);
    }
    EnableWindow(GetDlgItem(w, audioField), video);
    EnableWindow(GetDlgItem(w, loopField), gif);
    std::wstring details;
    if (bin) {
        details = L"Save all clips and the editable rig. Media settings do not affect BIN.";
    } else {
        const auto size = exportSize(options.resolution, video);
        details = std::to_wstring(size.width) + L" x " + std::to_wstring(size.height);
        if (options.format == ExportFormat::Frame) {
            details += L" | Current frame | Transparent PNG";
        } else {
            details += L" | " + std::to_wstring(model.fps) + L" FPS | " +
                       std::to_wstring(model.frames.size()) + L" frames";
            if (video) {
                const auto rate = videoBitrate(size, model.fps, options.quality);
                const bool hasAudio =
                    options.audio && (!preparedAudioPath().empty() || audioImportPending());
                const double mb = (rate + (hasAudio ? 96000.0 : 0.0)) * model.frames.size() /
                                  std::max(1u, model.fps) / 8000000.0;
                details += L"\r\nEstimated size: " + decimal(static_cast<float>(mb)) +
                           L" MB | White background";
                if (options.audio && audioImportPending()) {
                    details += L"\r\nAudio is still loading.";
                } else if (options.audio && !hasAudio) {
                    details += L"\r\nNo imported audio.";
                }
            } else {
                details += L"\r\nTransparent background";
            }
        }
    }
    SetDlgItemTextW(w, exportDetails, details.c_str());
}

INT_PTR CALLBACK exportSettingsDialog(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(w, DWLP_USER, lp);
        const auto& options = *reinterpret_cast<const ExportSettings*>(lp);
        SetWindowTextW(w, L"Export");
        auto control = [&](const wchar_t* cls, const wchar_t* title, DWORD style, int x, int y,
                           int width, int height, int id) {
            RECT r{x, y, x + width, y + height};
            MapDialogRect(w, &r);
            auto child = CreateWindowExW(0, cls, title, WS_CHILD | WS_VISIBLE | style, r.left,
                                         r.top, r.right - r.left, r.bottom - r.top, w,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                         GetModuleHandleW(nullptr), nullptr);
            SendMessageW(child, WM_SETFONT,
                         reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        };
        auto combo = [&](const wchar_t* label, int labelId, int id, int y, const auto& names,
                         unsigned selected) {
            control(L"STATIC", label, 0, 8, y + 3, 74, 12, labelId);
            control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 85, y, 163, 105,
                    id);
            for (const auto* name : names) {
                SendDlgItemMessageW(w, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
            }
            SendDlgItemMessageW(w, id, CB_SETCURSEL, selected, 0);
        };
        combo(L"Format", -1, formatField, 8, formatNames, static_cast<unsigned>(options.format));
        const auto res =
            std::find(std::begin(resolutions), std::end(resolutions), options.resolution);
        combo(L"Resolution", resolutionLabel, resolutionField, 30, resolutionNames,
              res == std::end(resolutions) ? 3u : static_cast<unsigned>(res - resolutions));
        combo(L"Video quality", qualityLabel, qualityField, 52, qualityNames, options.quality);
        control(L"BUTTON", L"Include imported audio (MP4)", WS_TABSTOP | BS_AUTOCHECKBOX, 8, 77,
                240, 14, audioField);
        control(L"BUTTON", L"Loop GIF", WS_TABSTOP | BS_AUTOCHECKBOX, 8, 94, 240, 14, loopField);
        CheckDlgButton(w, audioField, options.audio ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(w, loopField, options.loop ? BST_CHECKED : BST_UNCHECKED);
        control(L"STATIC", L"", SS_LEFT, 8, 114, 240, 39, exportDetails);
        control(L"BUTTON", L"Export...", WS_TABSTOP | BS_DEFPUSHBUTTON, 116, 159, 64, 18, IDOK);
        control(L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, 186, 159, 62, 18, IDCANCEL);
        refreshExportDialog(w);
        return TRUE;
    }
    if (msg == WM_COMMAND) {
        const auto id = LOWORD(wp);
        if (id == IDOK) {
            *reinterpret_cast<ExportSettings*>(GetWindowLongPtrW(w, DWLP_USER)) =
                readExportSettings(w);
            EndDialog(w, IDOK);
            return TRUE;
        }
        if (id == formatField && HIWORD(wp) == CBN_SELCHANGE) {
            const auto format = readExportSettings(w).format;
            const unsigned selected = format == ExportFormat::Mp4   ? 3
                                      : format == ExportFormat::Gif ? 2
                                                                    : 0;
            SendDlgItemMessageW(w, resolutionField, CB_SETCURSEL, selected, 0);
            refreshExportDialog(w);
            return TRUE;
        }
        if (id == resolutionField || id == qualityField || id == audioField || id == loopField) {
            refreshExportDialog(w);
            return TRUE;
        }
    }
    if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
        EndDialog(w, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

bool exportFrames(const fs::path& output, bool gif, GifProgress* progress, unsigned resolution,
                  bool loop) {
    if (!model.width || !model.height) {
        throw std::runtime_error("Invalid canvas size.");
    }
    const auto [width, height, scale] = exportSize(resolution, false);
    if (gif && (width > 65535 || height > 65535)) {
        throw std::runtime_error("GIF dimensions exceed the format limit.");
    }
    if (std::uint64_t(width) * height > 64000000ull) {
        throw std::runtime_error(
            "Image export exceeds 64 million pixels per frame; reduce canvas.");
    }
    for (const auto& sheet : sheets) {
        if (!sheet.bitmap) {
            throw std::runtime_error("Load all referenced textures before image export.");
        }
    }
    CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    std::unique_ptr<mag::GifWriter> writer;
    if (gif) {
        writer = std::make_unique<mag::GifWriter>(output, width, height, model.fps, loop);
    }
    Bitmap bitmap(width, height, PixelFormat32bppARGB);
    if (bitmap.GetLastStatus() != Ok) {
        throw std::runtime_error("Could not allocate export frame.");
    }
    std::future<void> pending; // destroyed (and joined) before writer on every exit
    for (std::size_t i = 0; i < model.frames.size(); ++i) {
        if (progress && !progress->update(i, model.frames.size())) {
            return false;
        }
        {
            Graphics g(&bitmap);
            g.Clear(Color(0, 0, 0, 0));
            renderCleanScaled(g, previewFrame(i), i, scale);
        }
        if (gif) {
            std::vector<std::uint8_t> pixels(std::size_t(width) * height * 4);
            Rect r(0, 0, width, height);
            BitmapData bits{};
            if (bitmap.LockBits(&r, ImageLockModeRead, PixelFormat32bppARGB, &bits) != Ok) {
                throw std::runtime_error("Could not access rendered frame.");
            }
            for (unsigned y = 0; y < height; ++y) {
                std::memcpy(pixels.data() + std::size_t(y) * width * 4,
                            static_cast<const std::uint8_t*>(bits.Scan0) +
                                std::ptrdiff_t(y) * bits.Stride,
                            std::size_t(width) * 4);
            }
            bitmap.UnlockBits(&bits);
            if (progress) {
                if (!progress->wait(pending)) {
                    return false;
                }
                pending = std::async(
                    std::launch::async,
                    [encoder = writer.get(), pixels = std::move(pixels)] { encoder->add(pixels); });
            } else {
                writer->add(pixels);
            }
        } else if (bitmap.Save(sequenceFile(output, i).c_str(), &png) != Ok) {
            throw std::runtime_error("PNG export failed.");
        }
    }
    if (progress && !progress->wait(pending)) {
        return false;
    }
    if (writer) {
        writer->finish();
    }
    if (progress) {
        progress->update(model.frames.size(), model.frames.size());
    }
    return true;
}
void checkVideo(HRESULT hr, const char* message) {
    if (FAILED(hr)) {
        throw std::runtime_error(message);
    }
}

struct VideoFoundation {
    VideoFoundation() {
        checkVideo(MFStartup(MF_VERSION), "Windows Media Foundation is unavailable.");
    }
    ~VideoFoundation() {
        MFShutdown();
    }
};

// The imported audio is already normalized to a conventional 44-byte PCM16
// WAV by playback.cpp. Reuse that file (including decoded MP3 and OGG).
class VideoAudio {
    std::vector<std::int16_t> pcm;
    unsigned sourceRate = 0, sourceChannels = 0;
    unsigned rate = 48000, channels = 2;
    std::uint64_t written = 0;
    DWORD stream = 0;

    int sourceSample(std::uint64_t frame, unsigned channel) const {
        if (frame >= pcm.size() / sourceChannels) {
            return 0;
        }
        if (sourceChannels <= 2) {
            return pcm[frame * sourceChannels + channel];
        }
        // AAC export is mono/stereo; fold additional channels into stereo.
        int sum = 0, count = 0;
        for (unsigned c = channel; c < sourceChannels; c += 2) {
            sum += pcm[frame * sourceChannels + c];
            ++count;
        }
        return sum / count;
    }

  public:
    explicit VideoAudio(const fs::path& path) {
        if (path.empty()) {
            return;
        }
        std::ifstream in(path, std::ios::binary);
        unsigned char header[44]{};
        if (!in.read(reinterpret_cast<char*>(header), sizeof(header))) {
            throw std::runtime_error("Could not read imported audio for MP4.");
        }
        auto read = [&](unsigned offset, unsigned count) {
            std::uint32_t value = 0;
            for (unsigned i = 0; i < count; ++i) {
                value |= std::uint32_t(header[offset + i]) << (i * 8);
            }
            return value;
        };
        sourceChannels = read(22, 2);
        sourceRate = read(24, 4);
        const auto bytes = read(40, 4);
        if (std::memcmp(header, "RIFF", 4) || std::memcmp(header + 8, "WAVEfmt ", 8) ||
            std::memcmp(header + 36, "data", 4) || read(16, 4) != 16 || read(20, 2) != 1 ||
            read(34, 2) != 16 || sourceChannels < 1 || sourceChannels > 8 || sourceRate < 1000 ||
            sourceRate > 384000 || !bytes || bytes > 128u * 1024u * 1024u - 44u ||
            bytes % (sourceChannels * 2)) {
            throw std::runtime_error("Invalid prepared audio for MP4.");
        }
        pcm.resize(bytes / 2);
        if (!in.read(reinterpret_cast<char*>(pcm.data()), bytes)) {
            throw std::runtime_error("Imported audio is incomplete.");
        }
        channels = std::min(sourceChannels, 2u);
        rate = sourceRate % 11025 == 0 ? 44100 : 48000;
    }

    void configure(IMFSinkWriter* writer) {
        if (pcm.empty()) {
            return;
        }
        using Microsoft::WRL::ComPtr;
        auto type = [&](const GUID& subtype) {
            ComPtr<IMFMediaType> result;
            checkVideo(MFCreateMediaType(result.GetAddressOf()), "Could not create audio format.");
            checkVideo(result->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio),
                       "Could not set audio type.");
            checkVideo(result->SetGUID(MF_MT_SUBTYPE, subtype), "Could not set audio codec.");
            checkVideo(result->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, channels),
                       "Could not set channels.");
            checkVideo(result->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, rate),
                       "Could not set audio rate.");
            checkVideo(result->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16),
                       "Could not set audio depth.");
            return result;
        };
        auto aac = type(MFAudioFormat_AAC);
        checkVideo(aac->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 12000),
                   "Could not set AAC bitrate.");
        checkVideo(aac->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0), "Could not set AAC payload.");
        checkVideo(writer->AddStream(aac.Get(), &stream), "Windows AAC encoder is unavailable.");
        auto input = type(MFAudioFormat_PCM);
        checkVideo(input->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, channels * 2),
                   "Could not set audio alignment.");
        checkVideo(input->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, rate * channels * 2),
                   "Could not set PCM bitrate.");
        checkVideo(input->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE),
                   "Could not set PCM sample format.");
        checkVideo(writer->SetInputMediaType(stream, input.Get(), nullptr),
                   "Windows AAC encoder rejected the audio format.");
    }

    void writeThrough(IMFSinkWriter* writer, std::size_t videoFrames, unsigned fps) {
        if (pcm.empty()) {
            return;
        }
        using Microsoft::WRL::ComPtr;
        // Derive both tracks from the same frame clock. Trim longer audio and
        // fill the remainder of a short recording with silence.
        const auto target = std::uint64_t(videoFrames) * rate / fps;
        while (written < target) {
            const auto count = static_cast<DWORD>(std::min<std::uint64_t>(target - written, 4096));
            const DWORD bytes = count * channels * 2;
            ComPtr<IMFMediaBuffer> buffer;
            checkVideo(MFCreateMemoryBuffer(bytes, buffer.GetAddressOf()),
                       "Could not allocate audio sample.");
            BYTE* raw = nullptr;
            checkVideo(buffer->Lock(&raw, nullptr, nullptr), "Could not lock audio sample.");
            auto* samples = reinterpret_cast<std::int16_t*>(raw);
            for (DWORD i = 0; i < count; ++i) {
                const auto position = (written + i) * sourceRate;
                const auto frame = position / rate;
                const auto fraction = static_cast<int>(position % rate);
                for (unsigned c = 0; c < channels; ++c) {
                    const auto a = sourceSample(frame, c);
                    const auto b = sourceSample(frame + 1, c);
                    samples[i * channels + c] = static_cast<std::int16_t>(
                        (std::int64_t(a) * (rate - fraction) + std::int64_t(b) * fraction) / rate);
                }
            }
            checkVideo(buffer->Unlock(), "Could not unlock audio sample.");
            checkVideo(buffer->SetCurrentLength(bytes), "Could not set audio sample length.");
            ComPtr<IMFSample> sample;
            checkVideo(MFCreateSample(sample.GetAddressOf()), "Could not create audio sample.");
            checkVideo(sample->AddBuffer(buffer.Get()), "Could not attach audio sample.");
            const auto start = static_cast<LONGLONG>(written * 10000000ull / rate);
            const auto end = static_cast<LONGLONG>((written + count) * 10000000ull / rate);
            checkVideo(sample->SetSampleTime(start), "Could not set audio timestamp.");
            checkVideo(sample->SetSampleDuration(end - start), "Could not set audio duration.");
            checkVideo(writer->WriteSample(stream, sample.Get()), "Could not encode audio sample.");
            written += count;
        }
    }
};

// Render a clean, opaque stage and encode one frame at a time. NV12 is the
// native 4:2:0 input of the Windows H.264 encoder.
bool exportVideo(const fs::path& output, GifProgress* progress, unsigned resolution,
                 unsigned quality, bool includeAudio) {
    if (!model.width || !model.height || !model.fps || model.frames.empty()) {
        throw std::runtime_error("Invalid animation for MP4 export.");
    }
    for (const auto& sheet : sheets) {
        if (!sheet.bitmap) {
            throw std::runtime_error("Load all referenced textures before video export.");
        }
    }
    const auto size = exportSize(resolution, true);
    const auto [width, height, scale] = size;
    const unsigned fps = model.fps;
    const auto bitrate = videoBitrate(size, fps, quality);

    if (includeAudio && audioImportPending()) {
        throw std::runtime_error("Wait for the audio import to finish before exporting MP4.");
    }
    VideoAudio audio(includeAudio ? preparedAudioPath() : fs::path{});
    VideoFoundation media;
    using Microsoft::WRL::ComPtr;
    ComPtr<IMFSinkWriter> writer;
    checkVideo(MFCreateSinkWriterFromURL(output.c_str(), nullptr, nullptr, writer.GetAddressOf()),
               "Could not create MP4 writer. Check Windows media components.");
    auto videoType = [&](const GUID& subtype) {
        ComPtr<IMFMediaType> type;
        checkVideo(MFCreateMediaType(type.GetAddressOf()), "Could not create video format.");
        checkVideo(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), "Could not set video type.");
        checkVideo(type->SetGUID(MF_MT_SUBTYPE, subtype), "Could not set video codec.");
        checkVideo(MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, width, height),
                   "Could not set video size.");
        checkVideo(MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, fps, 1),
                   "Could not set video frame rate.");
        checkVideo(MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1),
                   "Could not set video aspect ratio.");
        checkVideo(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive),
                   "Could not set video scan mode.");
        checkVideo(type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT601),
                   "Could not set video color matrix.");
        checkVideo(type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235),
                   "Could not set video color range.");
        return type;
    };
    auto encoded = videoType(MFVideoFormat_H264);
    checkVideo(encoded->SetUINT32(MF_MT_AVG_BITRATE, bitrate), "Could not set video bitrate.");
    DWORD stream = 0;
    checkVideo(writer->AddStream(encoded.Get(), &stream), "Windows H.264 encoder is unavailable.");
    auto raw = videoType(MFVideoFormat_NV12);
    checkVideo(raw->SetUINT32(MF_MT_DEFAULT_STRIDE, width), "Could not set video stride.");
    checkVideo(writer->SetInputMediaType(stream, raw.Get(), nullptr),
               "Windows H.264 encoder rejected the video format.");
    audio.configure(writer.Get());
    checkVideo(writer->BeginWriting(), "Could not start MP4 encoding.");

    Bitmap bitmap(width, height, PixelFormat32bppARGB);
    if (bitmap.GetLastStatus() != Ok) {
        throw std::runtime_error("Could not allocate video frame.");
    }
    const DWORD plane = width * height;
    std::vector<BYTE> nv12(plane + plane / 2);
    const auto timestamp = [fps](std::size_t index) {
        return static_cast<LONGLONG>(index) * 10000000LL / fps;
    };
    for (std::size_t i = 0; i < model.frames.size(); ++i) {
        if (progress && !progress->update(i, model.frames.size())) {
            return false;
        }
        {
            Graphics g(&bitmap);
            g.Clear(Color(255, 255, 255, 255));
            renderCleanScaled(g, previewFrame(i), i, scale);
        }
        Rect rect(0, 0, width, height);
        BitmapData bits{};
        if (bitmap.LockBits(&rect, ImageLockModeRead, PixelFormat32bppARGB, &bits) != Ok) {
            throw std::runtime_error("Could not access rendered video frame.");
        }
        // Convert BGRA to limited-range BT.601 YUV, averaging chroma over each 2x2 block.
        for (unsigned y = 0; y < height; y += 2) {
            for (unsigned x = 0; x < width; x += 2) {
                int r = 0, g = 0, b = 0;
                for (unsigned dy = 0; dy < 2; ++dy) {
                    const auto* row =
                        static_cast<const BYTE*>(bits.Scan0) + std::ptrdiff_t(y + dy) * bits.Stride;
                    for (unsigned dx = 0; dx < 2; ++dx) {
                        const auto* p = row + (x + dx) * 4;
                        nv12[(y + dy) * width + x + dx] = static_cast<BYTE>(
                            16 + (66 * p[2] + 129 * p[1] + 25 * p[0] + 128) / 256);
                        r += p[2];
                        g += p[1];
                        b += p[0];
                    }
                }
                const auto uv = plane + (y / 2) * width + x;
                nv12[uv] = static_cast<BYTE>((131072 - 38 * r - 74 * g + 112 * b + 512) / 1024);
                nv12[uv + 1] = static_cast<BYTE>((131072 + 112 * r - 94 * g - 18 * b + 512) / 1024);
            }
        }
        bitmap.UnlockBits(&bits);

        ComPtr<IMFMediaBuffer> buffer;
        checkVideo(MFCreateMemoryBuffer(static_cast<DWORD>(nv12.size()), buffer.GetAddressOf()),
                   "Could not allocate video sample.");
        BYTE* pixels = nullptr;
        checkVideo(buffer->Lock(&pixels, nullptr, nullptr), "Could not lock video sample.");
        std::memcpy(pixels, nv12.data(), nv12.size());
        checkVideo(buffer->Unlock(), "Could not unlock video sample.");
        checkVideo(buffer->SetCurrentLength(static_cast<DWORD>(nv12.size())),
                   "Could not set video sample length.");
        ComPtr<IMFSample> sample;
        checkVideo(MFCreateSample(sample.GetAddressOf()), "Could not create video sample.");
        checkVideo(sample->AddBuffer(buffer.Get()), "Could not attach video sample.");
        checkVideo(sample->SetSampleTime(timestamp(i)), "Could not set video timestamp.");
        checkVideo(sample->SetSampleDuration(timestamp(i + 1) - timestamp(i)),
                   "Could not set video frame duration.");
        checkVideo(writer->WriteSample(stream, sample.Get()), "Could not encode video frame.");
        audio.writeThrough(writer.Get(), i + 1, fps);
    }
    if (progress && !progress->update(model.frames.size(), model.frames.size())) {
        return false;
    }
    checkVideo(writer->Finalize(), "Could not finalize MP4 video.");
    return true;
}

} // namespace

void exportFrameTo(const fs::path& output, std::size_t sampleIndex, unsigned resolution) {
    const auto [width, height, scale] = exportSize(resolution, false);
    if (sampleIndex >= model.frames.size() || !model.width || !model.height ||
        std::uint64_t(width) * height > 64000000ull) {
        throw std::runtime_error("Invalid frame or canvas size.");
    }
    for (const auto& sheet : sheets) {
        if (!sheet.bitmap) {
            throw std::runtime_error("Load all referenced textures before image export.");
        }
    }
    Bitmap bitmap(width, height, PixelFormat32bppARGB);
    if (bitmap.GetLastStatus() != Ok) {
        throw std::runtime_error("Could not allocate export frame.");
    }
    {
        Graphics g(&bitmap);
        if (g.Clear(Color(0, 0, 0, 0)) != Ok) {
            throw std::runtime_error("Could not clear export frame.");
        }
        renderCleanScaled(g, previewFrame(sampleIndex), sampleIndex, scale);
    }
    const CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    if (bitmap.Save(output.c_str(), &png) != Ok) {
        throw std::runtime_error("PNG export failed.");
    }
}
static void exportFrame(unsigned resolution) {
    pausePlayback();
    wchar_t path[32768]{};
    if (!pick(path, L"PNG image (*.png)\0*.png\0\0", L"png", true)) {
        return;
    }
    exportFrameTo(fs::path(path), static_cast<std::size_t>(frameIndex), resolution);
    status(L"Transparent frame exported.");
}
void exportImagesTo(const fs::path& output, bool gif) {
    exportFrames(output, gif, nullptr, 0, model.loop);
    status(gif ? L"Animated GIF exported." : L"Transparent PNG sequence exported.");
}
static void exportImages(bool gif, unsigned resolution, bool loop) {
    pausePlayback();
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
            bool completed;
            {
                GifProgress progress;
                completed = exportFrames(temp, true, &progress, resolution, loop);
            }
            if (!completed) {
                std::error_code ec;
                fs::remove(temp, ec);
                status(L"GIF export cancelled.");
                return;
            }
            if (!MoveFileExW(temp.c_str(), output.c_str(),
                             MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                throw std::runtime_error("Could not replace GIF output.");
            }
            status(L"Animated GIF exported.");
        } catch (...) {
            std::error_code ec;
            fs::remove(temp, ec);
            throw;
        }
    } else {
        exportFrames(output, false, nullptr, resolution, loop);
        status(L"Transparent PNG sequence exported.");
    }
}

void exportMp4To(const fs::path& output, unsigned resolution, unsigned quality, bool audio) {
    exportVideo(output, nullptr, resolution, quality, audio);
}

static void exportMp4(const ExportSettings& options) {
    pausePlayback();
    wchar_t path[32768]{};
    if (!pick(path, L"MP4 video (*.mp4)\0*.mp4\0\0", L"mp4", true)) {
        return;
    }
    const fs::path output(path);
    auto temp = output;
    temp += L".magtmp_" + std::to_wstring(GetCurrentProcessId()) + L"_" +
            std::to_wstring(GetTickCount64()) + L".mp4";
    try {
        bool completed;
        {
            GifProgress progress(L"Export MP4");
            completed =
                exportVideo(temp, &progress, options.resolution, options.quality, options.audio);
        }
        if (!completed) {
            std::error_code ec;
            fs::remove(temp, ec);
            status(L"MP4 export cancelled.");
            return;
        }
        if (!MoveFileExW(temp.c_str(), output.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw std::runtime_error("Could not replace MP4 output.");
        }
        status(L"MP4 video exported.");
    } catch (...) {
        std::error_code ec;
        fs::remove(temp, ec);
        throw;
    }
}

void showExportSettings() {
    pausePlayback();
    static ExportSettings options;
    options.loop = model.loop;
    struct alignas(4) Template {
        DLGTEMPLATE dialog;
        WORD menu = 0, windowClass = 0, title = 0;
    } t{};
    t.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
    t.dialog.cx = 256;
    t.dialog.cy = 185;
    auto next = options;
    const auto result =
        DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &t.dialog, mainWindow,
                                exportSettingsDialog, reinterpret_cast<LPARAM>(&next));
    if (result == -1) {
        throw std::runtime_error("Could not open export settings.");
    }
    if (result != IDOK) {
        return;
    }
    options = next;
    switch (options.format) {
    case ExportFormat::Mp4:
        exportMp4(options);
        break;
    case ExportFormat::Gif:
        exportImages(true, options.resolution, options.loop);
        break;
    case ExportFormat::Frame:
        exportFrame(options.resolution);
        break;
    case ExportFormat::Sequence:
        exportImages(false, options.resolution, false);
        break;
    case ExportFormat::Bin:
        exportBin();
        break;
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
    auto mesh = SendDlgItemMessageW(mainWindow, MeshEdit, CB_GETCURSEL, 0, 0) == 1
                    ? meshes[index]
                    : mag::sampleMesh(meshes[index], frameIndex);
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
void draw(HDC dc, HRGN invalid) {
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
        const auto pendingCrop = dragging ? resizedCrop() : std::optional<mag::Crop>{};
        auto r = atlasRect();
        const auto& a = model.atlases[atlasIndex];
        checker(g, r);
        g.DrawImage(sheets[atlasIndex].bitmap.get(), r);
        for (std::size_t i = 0; i < model.sprites.size(); ++i) {
            const auto& s = model.sprites[i];
            if (s.atlas != static_cast<std::uint32_t>(atlasIndex)) {
                continue;
            }
            const bool editingCrop = recropMode && i == static_cast<std::size_t>(spriteIndex);
            auto c = editingCrop && pendingCrop ? *pendingCrop : s.crop;
            RectF cr(r.X + c.x * r.Width / a.width, r.Y + c.y * r.Height / a.height,
                     c.width * r.Width / a.width, c.height * r.Height / a.height);
            g.DrawRectangle(i == static_cast<std::size_t>(spriteIndex) ? &yellow : &cyan, cr);
            if (editingCrop) {
                SolidBrush handle(Color(255, 255, 211, 62));
                for (int y = 0; y <= 2; ++y) {
                    for (int x = 0; x <= 2; ++x) {
                        if (x != 1 || y != 1) {
                            g.FillRectangle(&handle, cr.X + x * cr.Width / 2 - 4,
                                            cr.Y + y * cr.Height / 2 - 4, 8.0f, 8.0f);
                        }
                    }
                }
            }
        }
        if (dragging && !pendingCrop) {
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
        auto renderFrame = [&](const mag::Frame& sample, std::size_t sampleIndex, float strength,
                               float red, float green, float blue, bool /*outline*/) {
            const auto sampleWorld = worldBones(sample);
            const mag::ClipLines cuts(model, sampleWorld);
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
                ScopedCut cut(g, cuts[s.bone], scale, r.X, r.Y);
                g.SetTransform(&m);
                ColorMatrix cm = {{{red, 0, 0, 0, 0},
                                   {0, green, 0, 0, 0},
                                   {0, 0, blue, 0, 0},
                                   {0, 0, 0, opacity, 0},
                                   {0, 0, 0, 0, 1}}};
                ImageAttributes attr;
                auto rgb = mag::tintAt(model, s.name, sampleIndex);
                cm.m[0][0] *= (rgb >> 16) / 255.f;
                cm.m[1][1] *= ((rgb >> 8) & 255) / 255.f;
                cm.m[2][2] *= (rgb & 255) / 255.f;
                attr.SetColorMatrix(&cm);
                if (auto mesh = meshFor(s)) {
                    const bool restEdit =
                        !playing && preview == 0 && inspectorPage == 3 &&
                        sampleIndex == static_cast<std::size_t>(frameIndex) &&
                        static_cast<int>(entry.sprite) == spriteIndex &&
                        SendDlgItemMessageW(mainWindow, MeshEdit, CB_GETCURSEL, 0, 0) == 1;
                    drawWeighted(g, sample, entry,
                                 restEdit ? *mesh : mag::sampleMesh(*mesh, sampleIndex),
                                 sheet.bitmap.get(), attr, r.X, r.Y, scale);
                } else {
                    g.DrawImage(
                        sheet.bitmap.get(),
                        RectF(-s.pivotX, -s.pivotY, float(s.crop.width), float(s.crop.height)),
                        float(s.crop.x), float(s.crop.y), float(s.crop.width), float(s.crop.height),
                        UnitPixel,
                        rgb == 0xffffff && opacity == 1 && red == 1 && green == 1 && blue == 1
                            ? nullptr
                            : &attr);
                }
            }
            if (strength == 1) {
                drawParticles(g, sampleWorld, alpha, sampleIndex, scale, r.X, r.Y);
            }
            g.ResetTransform();
        };
        if (!playing && preview == 0) {
            BOOL ok = FALSE;
            auto step = GetDlgItemInt(mainWindow, OnionStep, &ok, FALSE);
            int distance = ok ? static_cast<int>(std::clamp(step, 1u, 100u)) : 1;
            if (IsDlgButtonChecked(mainWindow, OnionPrev) == BST_CHECKED &&
                frameIndex >= distance) {
                renderFrame(previewFrame(frameIndex - distance), frameIndex - distance, 0.30f, 1.0f,
                            0.45f, 0.48f, false);
            }
            if (IsDlgButtonChecked(mainWindow, OnionNext) == BST_CHECKED &&
                frameIndex + distance < static_cast<int>(model.frames.size())) {
                renderFrame(previewFrame(frameIndex + distance), frameIndex + distance, 0.30f,
                            0.42f, 0.9f, 1.0f, false);
            }
        }
        if (preview != 2) {
            renderFrame(frame, frameIndex, 1.0f, 1.0f, 1.0f, 1.0f, !playing && preview == 0);
        }
        if (!playing && preview == 0 && boneIndex >= 0 &&
            boneIndex < static_cast<int>(model.bones.size())) {
            const auto& selected = model.bones[boneIndex].name;
            Pen guide(Color(225, 60, 215, 235), 1.5f);
            guide.SetDashStyle(DashStyleDash);
            for (std::size_t i = 0; i < model.bones.size(); ++i) {
                const auto& name = model.bones[i].name;
                if (name.starts_with(mag::clipPrefix) &&
                    (name == selected || name.substr(mag::clipPrefix.size()) == selected)) {
                    float y = r.Y + world[i].y * scale;
                    g.DrawLine(&guide, r.X, y, r.X + r.Width, y);
                }
            }
        }
        if (!playing && preview == 0 && inspectorPage == 6 && spriteIndex >= 0) {
            for (const auto& entry : frame.sprites) {
                if (entry.sprite != static_cast<std::uint32_t>(spriteIndex)) {
                    continue;
                }
                const auto& s = model.sprites[entry.sprite];
                auto it = project.spriteBounds.find(s.name);
                auto b = it == project.spriteBounds.end() ? mag::naturalBounds(s) : it->second;
                auto t = transform(entry.pose);
                if (s.bone != mag::noBone) {
                    t = compose(world[s.bone], t);
                }
                Matrix m(t.a * scale, t.b * scale, t.c * scale, t.d * scale, r.X + t.x * scale,
                         r.Y + t.y * scale);
                PointF pts[] = {{b[0], b[1]},
                                {b[0] + b[2], b[1]},
                                {b[0] + b[2], b[1] + b[3]},
                                {b[0], b[1] + b[3]}};
                m.TransformPoints(pts, 4);
                Pen boundsPen(Color(255, 125, 255, 125), 2);
                boundsPen.SetDashStyle(DashStyleDash);
                g.DrawPolygon(&boundsPen, pts, 4);
            }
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
        if (!playing && preview == 0) {
            auto batch = selectedSpriteTargets();
            if (batch.size() > 1) {
                Pen outline(Color(255, 90, 218, 231), 1.5f);
                for (auto t : batch) {
                    if (static_cast<int>(t.index) == spriteIndex) {
                        continue;
                    }
                    for (const auto& entry : frame.sprites) {
                        if (entry.sprite != t.index) {
                            continue;
                        }
                        const auto& art = model.sprites[t.index];
                        auto m = transform(entry.pose);
                        if (art.bone != mag::noBone) {
                            m = compose(world[art.bone], m);
                        }
                        auto screen = [&](float x, float y) {
                            auto q = m.apply(x, y);
                            return PointF(r.X + q.X * scale, r.Y + q.Y * scale);
                        };
                        const float x = -art.pivotX, y = -art.pivotY;
                        PointF corners[] = {screen(x, y), screen(x + art.crop.width, y),
                                            screen(x + art.crop.width, y + art.crop.height),
                                            screen(x, y + art.crop.height)};
                        g.DrawPolygon(&outline, corners, 4);
                        break;
                    }
                }
            }
        }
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

} // namespace magwin
