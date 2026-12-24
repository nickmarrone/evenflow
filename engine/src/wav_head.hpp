// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What comes before the samples in the WAV files we write: once in those that are written
// whole (AudioFileWriter), and again and again in one that grows (SoundRecorder).

#include <cstddef>
#include <cstdint>
#include <string>

namespace evenflow::engine {

class Bytes {
public:
    explicit Bytes(bool lowest_first) : lowest_first_(lowest_first) {}
    void tag(const char* four) { bytes_.append(four, 4); }
    void number(std::uint64_t value, int count)
    {
        for (int n = 0; n < count; ++n) {
            const int at = lowest_first_ ? n : count - 1 - n;
            bytes_.push_back(static_cast<char>((value >> (8 * at)) & 0xFFU));
        }
    }
    void zeros(std::size_t count) { bytes_.append(count, '\0'); }
    [[nodiscard]] std::string& all() noexcept { return bytes_; }

private:
    bool lowest_first_;
    std::string bytes_;
};

struct WavLayout {
    std::uint32_t sample_rate = 48'000;
    std::uint32_t channels = 2;
    int bits = 32; // 32 are floats

    [[nodiscard]] constexpr std::uint64_t frame_bytes() const noexcept
    {
        return static_cast<std::uint64_t>(bits) / 8 * channels;
    }
};

inline constexpr std::uint64_t wav_head_bytes = 12 + 36 + 26 + 12 + 8;

// Always wav_head_bytes long: a chunk that readers skip keeps the room that the sizes of an
// RF64 file (EBU Tech 3306) take. It is one once it is longer than `limit`.
[[nodiscard]] std::string wav_head(const WavLayout& layout, std::uint64_t frames,
                                   std::uint64_t limit);

} // namespace evenflow::engine
