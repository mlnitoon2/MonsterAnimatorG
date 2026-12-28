#include "editor_internal.hpp"

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#define STB_VORBIS_HEADER_ONLY
#include <stb_vorbis.c>
#include <array>
#include <cstdio>
#include <atomic>
#include <memory>
#include <thread>

namespace magwin {
namespace {
using Microsoft::WRL::ComPtr;
constexpr std::uint32_t maxPcmBytes = 128u * 1024u * 1024u - 44u;
fs::path decodedAudioPath;
std::unique_ptr<Bitmap> waveCache;
std::uint64_t waveRevision = 0, cachedRevision = 0;
double cachedDuration = 0;
float cachedBpm = 0;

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

void decodeMP3(const fs::path& source, TemporaryWave& temporary, std::stop_token stop) {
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
        if (stop.stop_requested()) {
            throw std::runtime_error("Audio import canceled.");
        }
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

bool isAudioExtension(const std::wstring& ext) {
    return ext == L".wav" || ext == L".mp3" || ext == L".ogg";
}

void decodeOgg(const fs::path& source, TemporaryWave& temporary, std::stop_token stop) {
    if (fs::file_size(source) > 128u * 1024u * 1024u) {
        throw std::runtime_error("OGG file too large.");
    }
    FILE* raw = nullptr;
    if (_wfopen_s(&raw, source.c_str(), L"rb") != 0 || !raw) {
        throw std::runtime_error("Could not open OGG.");
    }
    std::unique_ptr<FILE, decltype(&std::fclose)> input(raw, &std::fclose);
    int error = 0;
    std::unique_ptr<stb_vorbis, decltype(&stb_vorbis_close)> decoder(
        stb_vorbis_open_file(input.get(), 0, &error, nullptr), &stb_vorbis_close);
    if (!decoder) {
        throw std::runtime_error("Invalid or unsupported OGG Vorbis file.");
    }
    const auto info = stb_vorbis_get_info(decoder.get());
    const auto channels = info.channels;
    const auto rate = info.sample_rate;
    if (channels < 1 || channels > 2 || rate < 1000 || rate > 384000) {
        throw std::runtime_error("Unsupported OGG audio format.");
    }
    temporary.create();
    std::ofstream out(temporary.path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("Could not create playback audio.");
    }
    writeWaveHeader(out, channels, rate, 0);
    std::array<short, 8192> samples{};
    static_assert(sizeof(short) == 2);
    std::uint32_t size = 0;
    while (!stop.stop_requested()) {
        const int frames = stb_vorbis_get_samples_short_interleaved(
            decoder.get(), channels, samples.data(), static_cast<int>(samples.size()));
        if (stb_vorbis_get_error(decoder.get()) != VORBIS__no_error) {
            throw std::runtime_error("OGG decoding failed.");
        }
        if (!frames) {
            break;
        }
        const auto bytes = static_cast<std::uint32_t>(frames * channels * sizeof(short));
        if (bytes > maxPcmBytes - size) {
            throw std::runtime_error("Decoded audio exceeds 128 MiB.");
        }
        out.write(reinterpret_cast<const char*>(samples.data()), bytes);
        if (!out) {
            throw std::runtime_error("Could not write playback audio.");
        }
        size += bytes;
    }
    if (stop.stop_requested()) {
        return;
    }
    if (!size) {
        throw std::runtime_error("OGG has no audio.");
    }
    out.seekp(0);
    writeWaveHeader(out, channels, rate, size);
    out.close();
    if (!out) {
        throw std::runtime_error("Could not finalize playback audio.");
    }
}

mag::Waveform prepareAudio(const fs::path& file, TemporaryWave& temporary, std::stop_token stop) {
    const auto ext = audioExtension(file);
    if (ext == L".mp3" || ext == L".ogg") {
        if (ext == L".ogg") {
            decodeOgg(file, temporary, stop);
        } else {
            decodeMP3(file, temporary, stop);
        }
        if (stop.stop_requested()) {
            return {};
        }
        return mag::readWaveform(temporary.path);
    }
    if (ext != L".wav") {
        throw std::runtime_error("Choose a valid audio file.");
    }
    temporary.create();
    return mag::readWaveform(file, temporary.path);
}

// Each worker owns its temporary file and never touches HWNDs, MCI or editor state.
struct AudioJob {
    fs::path file;
    TemporaryWave temporary;
    mag::Waveform prepared;
    std::string error;
    std::atomic<bool> ready{false};
    // Destroyed first, so the worker has joined before any result storage is destroyed.
    std::jthread worker;
};
std::vector<std::unique_ptr<AudioJob>> audioJobs;
AudioJob* activeAudioJob = nullptr;

void cancelAudioImports() {
    activeAudioJob = nullptr;
    for (auto& job : audioJobs) {
        job->worker.request_stop();
    }
}

void openPreparedAudio(const fs::path& file, TemporaryWave& temporary, mag::Waveform prepared) {
    closeAudio();
    wave = std::move(prepared);
    ++waveRevision;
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
    status(audioOpen ? L"Audio loaded." : L"Waveform loaded. Playback unavailable.");
}
} // namespace

void closeAudio() {
    cancelAudioImports();
    waveCache.reset();
    ++waveRevision;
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
void shutdownAudio() {
    closeAudio();
    // Joining is only needed during application shutdown; ordinary edits never wait.
    audioJobs.clear();
}
bool audioImportPending() {
    return activeAudioJob != nullptr;
}
fs::path preparedAudioPath() {
    return decodedAudioPath;
}
void pollAudioImport() {
    std::unique_ptr<AudioJob> completed;
    for (auto it = audioJobs.begin(); it != audioJobs.end();) {
        auto* job = it->get();
        if (!job->ready.load(std::memory_order_acquire)) {
            ++it;
            continue;
        }
        if (job == activeAudioJob) {
            activeAudioJob = nullptr;
            completed = std::move(*it);
        }
        it = audioJobs.erase(it);
    }
    if (completed) {
        if (!completed->error.empty()) {
            set(AudioLabel, audioPath.empty() ? L"No audio (session only)"
                                              : fs::path(wide(audioPath)).filename().wstring());
            status(L"Audio error: " + wide(completed->error));
        } else if (!completed->prepared.peaks.empty()) {
            // All of the costly decoding and waveform sampling has already finished.
            audioPath = utf8(completed->file.wstring());
            openPreparedAudio(completed->file, completed->temporary,
                              std::move(completed->prepared));
            if (playing) {
                playAudio();
            }
        }
    }
    if (audioJobs.empty()) {
        KillTimer(mainWindow, audioImportTimer);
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
    const auto ms =
        static_cast<unsigned long long>(1000.0 * frameIndex / (model.fps * tempoMultiplier()));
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
        status(L"Add frames to play.");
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
        status(L"Reference audio muted while the preview speed control is outside 1x.");
    }
    showFrame();
}
void tickPlayback() {
    if (!playing) {
        return;
    }
    const auto elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - playbackStart).count();
    auto next = static_cast<std::uint64_t>(playbackFrame +
                                           elapsed * model.fps * tempoMultiplier() * previewSpeed);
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
    set(AudioLabel, L"No audio (session only)");
    relayout();
    if (!audioPath.empty()) {
        importAudioPath(fs::path(wide(audioPath)));
    }
}

void importAudioPath(const fs::path& path) {
    auto full = fs::weakly_canonical(path);
    const auto ext = audioExtension(full);
    if (!isAudioExtension(ext)) {
        throw std::runtime_error("Choose a valid audio file.");
    }
    cancelAudioImports();
    auto job = std::make_unique<AudioJob>();
    job->file = std::move(full);
    auto* work = job.get();
    if (!SetTimer(mainWindow, audioImportTimer, 50, nullptr)) {
        throw std::runtime_error("Could not start audio import timer.");
    }
    audioJobs.push_back(std::move(job));
    try {
        work->worker = std::jthread([work](std::stop_token stop) {
            const auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            try {
                requireMF(hr, "Could not initialize audio decoder thread.");
                if (!stop.stop_requested()) {
                    work->prepared = prepareAudio(work->file, work->temporary, stop);
                }
            } catch (const std::exception& e) {
                work->error = e.what();
            } catch (...) {
                work->error = "Unexpected audio decoder failure.";
            }
            if (SUCCEEDED(hr)) {
                CoUninitialize();
            }
            if (stop.stop_requested()) {
                // Remove canceled decoded files promptly, even if another import is pending.
                std::error_code ec;
                if (!work->temporary.path.empty()) {
                    fs::remove(work->temporary.path, ec);
                }
            }
            work->ready.store(true, std::memory_order_release);
        });
    } catch (...) {
        audioJobs.pop_back();
        if (audioJobs.empty()) {
            KillTimer(mainWindow, audioImportTimer);
        }
        throw;
    }
    activeAudioJob = work;
    set(AudioLabel, L"Loading " + work->file.filename().wstring() + L"...");
    status(L"Loading audio...");
}
void importAudio() {
    wchar_t path[32768]{};
    if (pick(path,
             L"Audio files\0*.wav;*.mp3;*.ogg\0WAV (*.wav)\0*.wav\0"
             L"MP3 (*.mp3)\0*.mp3\0OGG (*.ogg)\0*.ogg\0\0",
             L"wav", false)) {
        importAudioPath(path);
    }
}
void importDropped(const fs::path& path) {
    auto ext = audioExtension(path);
    if (ext == L".bin" || ext == L".moho" || ext == L".mohoproj") {
        openProjectPath(path);
    } else if (ext == L".png") {
        importSheetPath(path);
    } else if (isAudioExtension(ext)) {
        importAudioPath(path);
    } else {
        status(L"Drop a valid file.");
    }
}
float tempoMultiplier() {
    return bpm / 120.0f;
}
void setTempo() {
    auto value = fieldFloat(Tempo, 20, 400);
    if (value == bpm) {
        set(Tempo, decimal(bpm));
        return;
    }
    remember();
    bpm = value;
    dirty = true;
    set(Tempo, decimal(bpm));
    refreshHistory();
    status(L"Tempo playback: " + decimal(tempoMultiplier()) + L"x (120 BPM = 1x)");
    repaint();
}
int snapFrame(int index) {
    if (IsDlgButtonChecked(mainWindow, BeatSnap) != BST_CHECKED) {
        return index;
    }
    // The authored timeline is at 120 BPM. At the target playback rate each
    // authored half-second corresponds to one beat in real time.
    const double beat = 60.0 * model.fps / 120.0;
    return std::clamp(static_cast<int>(std::llround(std::round(index / beat) * beat)), 0,
                      static_cast<int>(model.frames.size()) - 1);
}

void drawWave(Graphics& g) {
    const int width = waveView.right - waveView.left, height = waveView.bottom - waveView.top;
    if (width <= 0 || height <= 0 || model.frames.empty() || !model.fps) {
        return;
    }
    const double duration = double(model.frames.size()) / (model.fps * tempoMultiplier());
    const bool rebuild = !waveCache || waveCache->GetWidth() != static_cast<UINT>(width) ||
                         waveCache->GetHeight() != static_cast<UINT>(height) ||
                         cachedRevision != waveRevision || cachedDuration != duration ||
                         cachedBpm != bpm;
    if (rebuild) {
        waveCache = std::make_unique<Bitmap>(width, height, PixelFormat32bppPARGB);
        Graphics background(waveCache.get());
        background.Clear(Color(255, 29, 34, 43));
        Pen peak(Color(255, 99, 196, 179)), beatPen(Color(255, 98, 110, 134));
        const double beat = 60.0 / bpm;
        // Skip sub-pixel beat lines when zoomed far out.
        const double stride = beat * std::max(1.0, std::ceil(duration / width * 2 / beat));
        for (double t = 0; t < duration; t += stride) {
            float x = static_cast<float>(t / duration * width);
            background.DrawLine(&beatPen, x, 0.0f, x, static_cast<float>(height));
        }
        if (!wave.peaks.empty() && wave.duration > 0) {
            for (int px = 0; px < width; ++px) {
                const double t = duration * px / width;
                if (t >= wave.duration) {
                    break;
                }
                const auto index =
                    std::min(wave.peaks.size() - 1,
                             static_cast<std::size_t>(t / wave.duration * wave.peaks.size()));
                const float amplitude = wave.peaks[index] * std::max(0, height - 4) * 0.5f;
                background.DrawLine(&peak, float(px), height * 0.5f - amplitude, float(px),
                                    height * 0.5f + amplitude);
            }
        }
        cachedRevision = waveRevision;
        cachedDuration = duration;
        cachedBpm = bpm;
    }
    // Ordinary playback and dragging need just one bitmap blit and one cursor line.
    g.DrawImage(waveCache.get(), waveView.left, waveView.top, width, height);
    Pen cursor(Color(255, 247, 188, 75), 2);
    const float x = waveView.left + float(frameIndex) / model.frames.size() * width;
    g.DrawLine(&cursor, x, float(waveView.top), x, float(waveView.bottom));
}

} // namespace magwin
