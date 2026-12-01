#include "editor_internal.hpp"

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

namespace magwin {
namespace {
using Microsoft::WRL::ComPtr;
constexpr std::uint32_t maxPcmBytes = 128u * 1024u * 1024u - 44u;
fs::path decodedAudioPath;

void requireMF(HRESULT hr, const char* message) {
    if (FAILED(hr)) {
        throw std::runtime_error(message);
    }
}

struct MediaFoundation {
    MediaFoundation() {
        requireMF(MFStartup(MF_VERSION), "Windows Media Foundation is unavailable.");
    }
    ~MediaFoundation() {
        MFShutdown();
    }
};

struct TemporaryWave {
    fs::path path;
    ~TemporaryWave() {
        if (!path.empty()) {
            std::error_code ec;
            fs::remove(path, ec);
        }
    }
    void create() {
        wchar_t directory[MAX_PATH + 1]{}, file[MAX_PATH + 1]{};
        const auto len = GetTempPathW(MAX_PATH + 1, directory);
        if (!len || len > MAX_PATH || !GetTempFileNameW(directory, L"mag", 0, file)) {
            throw std::runtime_error("Could not create temporary audio file.");
        }
        path = file;
        auto wav = path;
        wav += L".wav";
        if (!MoveFileW(path.c_str(), wav.c_str())) {
            throw std::runtime_error("Could not prepare temporary WAV file.");
        }
        path.swap(wav);
    }
};

std::wstring audioExtension(const fs::path& path) {
    auto ext = path.extension().wstring();
    for (auto& c : ext) {
        c = static_cast<wchar_t>(towlower(c));
    }
    return ext;
}

void writeLE(std::ostream& out, std::uint32_t value, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) {
        out.put(static_cast<char>((value >> (8 * i)) & 255));
    }
}

void writeWaveHeader(std::ostream& out, unsigned channels, unsigned rate, std::uint32_t size) {
    out.write("RIFF", 4);
    writeLE(out, 36 + size, 4);
    out.write("WAVEfmt ", 8);
    writeLE(out, 16, 4);
    writeLE(out, 1, 2);
    writeLE(out, channels, 2);
    writeLE(out, rate, 4);
    writeLE(out, rate * channels * 2, 4);
    writeLE(out, channels * 2, 2);
    writeLE(out, 16, 2);
    out.write("data", 4);
    writeLE(out, size, 4);
}

void decodeMP3(const fs::path& source, TemporaryWave& temporary) {
    MediaFoundation media;
    ComPtr<IMFSourceReader> reader;
    requireMF(MFCreateSourceReaderFromURL(source.c_str(), nullptr, reader.GetAddressOf()),
              "Could not open MP3 with Windows Media Foundation.");
    constexpr DWORD stream = MF_SOURCE_READER_FIRST_AUDIO_STREAM;
    requireMF(reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE),
              "Could not select MP3 audio stream.");
    requireMF(reader->SetStreamSelection(stream, TRUE), "MP3 contains no readable audio.");
    ComPtr<IMFMediaType> request;
    requireMF(MFCreateMediaType(request.GetAddressOf()), "Could not create PCM audio type.");
    requireMF(request->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio), "Could not set audio type.");
    requireMF(request->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM), "Could not set PCM type.");
    requireMF(request->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16), "Could not set PCM bit depth.");
    requireMF(reader->SetCurrentMediaType(stream, nullptr, request.Get()),
              "Windows could not decode MP3 to PCM.");

    unsigned channels = 0, rate = 0;
    auto validateFormat = [&] {
        ComPtr<IMFMediaType> format;
        requireMF(reader->GetCurrentMediaType(stream, format.GetAddressOf()),
                  "Could not read decoded audio format.");
        UINT32 ch = 0, hz = 0, bits = 0;
        GUID subtype{};
        requireMF(format->GetGUID(MF_MT_SUBTYPE, &subtype), "Missing audio subtype.");
        requireMF(format->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch), "Missing channel count.");
        requireMF(format->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &hz), "Missing sample rate.");
        requireMF(format->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits), "Missing bit depth.");
        if (subtype != MFAudioFormat_PCM || bits != 16 || ch < 1 || ch > 2 || hz < 1000 ||
            hz > 384000 || (channels && (channels != ch || rate != hz))) {
            throw std::runtime_error("Unsupported or changing MP3 audio format.");
        }
        channels = ch;
        rate = hz;
    };
    validateFormat();
    temporary.create();
    std::ofstream out(temporary.path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("Could not write temporary audio.");
    }
    writeWaveHeader(out, channels, rate, 0);
    std::uint32_t size = 0;
    for (;;) {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        requireMF(reader->ReadSample(stream, 0, nullptr, &flags, nullptr, sample.GetAddressOf()),
                  "MP3 decoding failed.");
        if (flags & MF_SOURCE_READERF_ERROR) {
            throw std::runtime_error("MP3 decoding failed.");
        }
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
            validateFormat();
        }
        if (sample) {
            ComPtr<IMFMediaBuffer> buffer;
            requireMF(sample->ConvertToContiguousBuffer(buffer.GetAddressOf()),
                      "Could not read decoded audio buffer.");
            BYTE* data = nullptr;
            DWORD length = 0;
            requireMF(buffer->Lock(&data, nullptr, &length), "Could not lock audio buffer.");
            if (length > maxPcmBytes - size || length % (channels * 2)) {
                buffer->Unlock();
                throw std::runtime_error(
                    "MP3 exceeds the 128 MiB decoded audio limit or is invalid.");
            }
            if (length) {
                out.write(reinterpret_cast<const char*>(data), length);
            }
            buffer->Unlock();
            if (!out) {
                throw std::runtime_error("Could not write decoded audio.");
            }
            size += length;
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            break;
        }
    }
    if (!size) {
        throw std::runtime_error("MP3 contains no decoded samples.");
    }
    out.seekp(0);
    writeWaveHeader(out, channels, rate, size);
    out.close();
    if (!out) {
        throw std::runtime_error("Could not finalize decoded audio.");
    }
}

mag::Waveform prepareAudio(const fs::path& file, TemporaryWave& temporary) {
    if (audioExtension(file) == L".mp3") {
        decodeMP3(file, temporary);
        return mag::readWaveform(temporary.path);
    }
    if (audioExtension(file) != L".wav") {
        throw std::runtime_error("Choose a PCM WAV or MP3 file.");
    }
    return mag::readWaveform(file);
}

void openPreparedAudio(const fs::path& file, TemporaryWave& temporary, mag::Waveform prepared) {
    closeAudio();
    wave = std::move(prepared);
    decodedAudioPath.swap(temporary.path);
    const auto& playbackFile = decodedAudioPath.empty() ? file : decodedAudioPath;
    auto cmd = L"open \"" + playbackFile.wstring() + L"\" type waveaudio alias mag_audio";
    audioOpen = mciSendStringW(cmd.c_str(), nullptr, 0, nullptr) == 0;
    if (audioOpen &&
        mciSendStringW(L"set mag_audio time format milliseconds", nullptr, 0, nullptr) != 0) {
        mciSendStringW(L"close mag_audio", nullptr, 0, nullptr);
        audioOpen = false;
    }
    set(AudioLabel, file.filename().wstring());
    relayout();
    status(audioOpen ? L"Reference audio loaded for this session only; it is never exported."
                     : L"Waveform loaded, but Windows audio playback could not open it.");
}
} // namespace

void closeAudio() {
    if (audioOpen) {
        mciSendStringW(L"close mag_audio", nullptr, 0, nullptr);
    }
    audioOpen = false;
    if (!decodedAudioPath.empty()) {
        std::error_code ec;
        fs::remove(decodedAudioPath, ec);
        decodedAudioPath.clear();
    }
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
    set(AudioLabel, audioPath.empty() ? L"No audio (session only)"
                                      : fs::path(wide(audioPath)).filename().wstring());
    if (audioPath.empty()) {
        relayout();
        return;
    }
    try {
        auto file = fs::path(wide(audioPath));
        TemporaryWave temporary;
        auto prepared = prepareAudio(file, temporary);
        openPreparedAudio(file, temporary, std::move(prepared));
    } catch (const std::exception& e) {
        status(L"Reference audio could not load: " + wide(e.what()));
        relayout();
    }
}

void importAudioPath(const fs::path& path) {
    auto full = fs::weakly_canonical(path);
    TemporaryWave temporary;
    auto prepared = prepareAudio(full, temporary);
    pausePlayback();
    audioPath = utf8(full.wstring());
    openPreparedAudio(full, temporary, std::move(prepared));
}
void importAudio() {
    wchar_t path[32768]{};
    if (pick(path,
             L"Audio (*.wav;*.mp3)\0*.wav;*.mp3\0PCM WAV (*.wav)\0*.wav\0"
             L"MP3 (*.mp3)\0*.mp3\0\0",
             L"wav", false)) {
        importAudioPath(path);
    }
}
void importDropped(const fs::path& path) {
    auto ext = audioExtension(path);
    if (ext == L".bin") {
        openProjectPath(path);
    } else if (ext == L".png") {
        importSheetPath(path);
    } else if (ext == L".wav" || ext == L".mp3") {
        importAudioPath(path);
    } else {
        status(L"Drop a BIN, PNG, PCM WAV or MP3 file.");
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
        g.DrawString(L"Beat grid / import WAV or MP3 for waveform", -1, &font,
                     PointF(r.X + 8, r.Y + 8), &ink);
    }
    float playhead = r.X + float(frameIndex) / model.frames.size() * r.Width;
    g.DrawLine(&cursor, playhead, r.Y, playhead, r.GetBottom());
}

} // namespace magwin
