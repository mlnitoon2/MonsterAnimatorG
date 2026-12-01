#include "editor_internal.hpp"

namespace magwin {
void closeAudio() {
    if (audioOpen) {
        mciSendStringW(L"close mag_audio", nullptr, 0, nullptr);
    }
    audioOpen = false;
}
void playAudio() {
    if (!audioOpen) {
        return;
    }
    if (previewSpeed != 1.0f) {
        mciSendStringW(L"stop mag_audio", nullptr, 0, nullptr);
        return;
    }
    const auto ms = static_cast<unsigned long long>(1000.0 * frameIndex / model.fps);
    if (ms >= wave.duration * 1000) {
        mciSendStringW(L"stop mag_audio", nullptr, 0, nullptr);
        return;
    }
    auto cmd = L"play mag_audio from " + std::to_wstring(ms);
    mciSendStringW(cmd.c_str(), nullptr, 0, nullptr);
}

void pausePlayback() {
    if (!playing) {
        return;
    }
    playing = false;
    KillTimer(mainWindow, playbackTimer);
    if (audioOpen) {
        mciSendStringW(L"stop mag_audio", nullptr, 0, nullptr);
    }
    set(Play, L"Play (K)");
    refreshInspector();
    repaint();
}
void startPlayback() {
    if (playing) {
        pausePlayback();
        return;
    }
    if (model.frames.size() < 2) {
        status(L"This clip has one frame. Click +1 sec in the timeline to add animation frames.");
        return;
    }
    enterPoseMode();
    if (frameIndex == static_cast<int>(model.frames.size() - 1)) {
        frameIndex = 0;
    }
    playbackFrame = frameIndex;
    playbackStart = std::chrono::steady_clock::now();
    if (!SetTimer(mainWindow, playbackTimer, 10, nullptr)) {
        throw std::runtime_error("Could not start playback.");
    }
    playing = true;
    refreshInspector();
    playAudio();
    set(Play, L"Pause (K)");
    if (audioOpen && previewSpeed != 1.0f) {
        status(L"Audio muted at non-1x preview speed to avoid desynchronization.");
    }
    showFrame();
}
void tickPlayback() {
    if (!playing) {
        return;
    }
    const auto elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - playbackStart).count();
    auto next = static_cast<std::uint64_t>(playbackFrame + elapsed * model.fps * previewSpeed);
    if (model.loop) {
        next %= model.frames.size();
    } else if (next >= model.frames.size()) {
        frameIndex = static_cast<int>(model.frames.size() - 1);
        pausePlayback();
        showFrame();
        return;
    }
    if (static_cast<int>(next) != frameIndex) {
        bool wrapped = static_cast<int>(next) < frameIndex;
        frameIndex = static_cast<int>(next);
        if (wrapped) {
            playAudio();
        }
        showFrame();
    }
}

void loadClipAudio() {
    closeAudio();
    wave = {};
    set(AudioLabel, audioPath.empty() ? L"No WAV (session only)"
                                      : fs::path(wide(audioPath)).filename().wstring());
    if (audioPath.empty()) {
        relayout();
        return;
    }
    try {
        auto file = fs::path(wide(audioPath));
        wave = mag::readWaveform(file);
        auto cmd = L"open \"" + file.wstring() + L"\" type waveaudio alias mag_audio";
        audioOpen = mciSendStringW(cmd.c_str(), nullptr, 0, nullptr) == 0;
        if (audioOpen) {
            mciSendStringW(L"set mag_audio time format milliseconds", nullptr, 0, nullptr);
        } else {
            status(L"WAV waveform loaded, but Windows audio playback could not open it.");
        }
    } catch (...) {
        status(L"WAV reference missing or unsupported. Import the WAV again.");
    }
    relayout();
}

void importAudioPath(const fs::path& path) {
    auto full = fs::weakly_canonical(path);
    mag::readWaveform(full);
    audioPath = utf8(full.wstring());
    loadClipAudio();
    status(L"WAV loaded for this editor session only; it will never be exported.");
}
void importAudio() {
    wchar_t path[32768]{};
    if (pick(path, L"PCM WAV (*.wav)\0*.wav\0\0", L"wav", false)) {
        importAudioPath(path);
    }
}
void importDropped(const fs::path& path) {
    auto ext = path.extension().wstring();
    for (auto& c : ext) {
        c = static_cast<wchar_t>(towlower(c));
    }
    if (ext == L".bin") {
        openProjectPath(path);
    } else if (ext == L".png") {
        importSheetPath(path);
    } else if (ext == L".wav") {
        importAudioPath(path);
    } else {
        status(L"Drop a BIN, PNG or PCM WAV file.");
    }
}
void setTempo() {
    auto value = fieldFloat(Tempo, 20, 400);
    remember();
    bpm = value;
    dirty = true;
    set(Tempo, decimal(bpm));
    refreshHistory();
    repaint();
}
int snapFrame(int index) {
    if (IsDlgButtonChecked(mainWindow, BeatSnap) != BST_CHECKED) {
        return index;
    }
    const double beat = 60.0 * model.fps / bpm;
    return std::clamp(static_cast<int>(std::llround(std::round(index / beat) * beat)), 0,
                      static_cast<int>(model.frames.size()) - 1);
}

void drawWave(Graphics& g) {
    RectF r(float(waveView.left), float(waveView.top), float(waveView.right - waveView.left),
            float(waveView.bottom - waveView.top));
    SolidBrush bg(Color(255, 29, 34, 43)), ink(Color(255, 190, 204, 218));
    Pen line(Color(255, 64, 78, 94)), peak(Color(255, 99, 196, 179)),
        beatPen(Color(255, 98, 110, 134)), cursor(Color(255, 247, 188, 75), 2);
    g.FillRectangle(&bg, r);
    const double duration = double(model.frames.size()) / model.fps;
    for (double t = 0; t < duration && t / (60.0 / bpm) < 5000; t += 60.0 / bpm) {
        float x = r.X + float(t / duration) * r.Width;
        g.DrawLine(&beatPen, x, r.Y, x, r.GetBottom());
    }
    if (!wave.peaks.empty()) {
        for (int px = 0; px < static_cast<int>(r.Width); ++px) {
            double t = duration * px / r.Width;
            if (t >= wave.duration) {
                break;
            }
            auto index = std::min(wave.peaks.size() - 1,
                                  static_cast<std::size_t>(t / wave.duration * wave.peaks.size()));
            float height = wave.peaks[index] * (r.Height - 4) * 0.5f;
            g.DrawLine(&peak, r.X + px, r.Y + r.Height / 2 - height, r.X + px,
                       r.Y + r.Height / 2 + height);
        }
    } else {
        FontFamily ff(L"Segoe UI");
        Font font(&ff, 11, FontStyleRegular, UnitPixel);
        g.DrawString(L"Beat grid / import PCM WAV for waveform", -1, &font,
                     PointF(r.X + 8, r.Y + 8), &ink);
    }
    float playhead = r.X + float(frameIndex) / model.frames.size() * r.Width;
    g.DrawLine(&cursor, playhead, r.Y, playhead, r.GetBottom());
}


} // namespace magwin
