#pragma once
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
namespace mag {
// Streaming GIF89a writer, adaptive per-frame palette plus transparent index.
// BGRA input, top-down tightly packed. Partial alpha is thresholded.
class GifWriter {
    std::ofstream out;
    unsigned width, height, fps;
    std::uint64_t frame = 0;
    void byte(unsigned v);
    void word(unsigned v);

  public:
    GifWriter(const std::filesystem::path& path, unsigned w, unsigned h, unsigned rate, bool loop);
    void add(std::span<const std::uint8_t> bgra);
    void finish();
};
} // namespace mag
