// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_file.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

// What files Evenflow writes (EXP-6): WAV and AIFF with 16 or 24 bits or 32-bit floats, and
// FLAC with 16 or 24 bits.
struct AudioFileFormat {
    AudioFileKind kind = AudioFileKind::wav;
    int bits = 32;
    // For 16 and 24 bits: noise with a triangular distribution of one step of the format to
    // either side, the same each time (EXP-7).
    bool dither = false;

    [[nodiscard]] constexpr bool valid() const noexcept
    {
        const bool whole = bits == 16 || bits == 24;
        return kind == AudioFileKind::flac
                   ? whole
                   : (kind == AudioFileKind::wav || kind == AudioFileKind::aiff)
                         && (whole || bits == 32);
    }
    [[nodiscard]] constexpr bool floating() const noexcept { return bits == 32; }
    friend bool operator==(const AudioFileFormat&, const AudioFileFormat&) = default;
};

// Writes a stereo file piece by piece, under another name beside its place, where it comes once
// it is whole (EXP-11). Until then, nothing is at its place, or what was there before; without
// finish() nothing is left. Any thread but the audio thread.
class AudioFileWriter {
public:
    // Above this many bytes a WAV file is written as RF64 (EBU Tech 3306), and there can be no
    // AIFF file.
    static constexpr std::uint64_t most_bytes = 0xFFFF'FFFF;

    // Throws std::invalid_argument for a format that is not valid(), and std::runtime_error,
    // saying why, if it cannot be written there. `number` tells the files of one export apart,
    // so that each has a dither of its own. `limit` is for tests.
    AudioFileWriter(std::filesystem::path file, std::uint32_t sample_rate, AudioFileFormat format,
                    std::uint32_t number = 0, std::uint64_t limit = most_bytes);
    ~AudioFileWriter();
    AudioFileWriter(const AudioFileWriter&) = delete;
    AudioFileWriter& operator=(const AudioFileWriter&) = delete;
    AudioFileWriter(AudioFileWriter&&) = delete;
    AudioFileWriter& operator=(AudioFileWriter&&) = delete;

    // As many of one as of the other. Throws std::runtime_error if there is no room, or the file
    // would be longer than its format can be.
    void write(std::span<const float> left, std::span<const float> right);
    // Once all is written: what is left to do is no more than a new name. Throws as write() does.
    void complete();
    // Completes it if need be, and puts the file in its place. Throws as write() does.
    void finish();

    // How many samples were above 0 dBFS, and so are cut off there (EXP-8); none with floats.
    [[nodiscard]] std::uint64_t clipped() const noexcept { return clipped_; }
    // The highest there was, 1 being 0 dBFS.
    [[nodiscard]] float peak() const noexcept { return peak_; }
    [[nodiscard]] std::uint64_t frames() const noexcept { return frames_; }

private:
    [[noreturn]] void fail() const;
    [[nodiscard]] std::string head() const;
    [[nodiscard]] std::int32_t whole(float sample) noexcept;
    void put(const std::string& bytes);
    void put_flac_frame();

    std::filesystem::path file_;
    std::filesystem::path temporary_;
    std::ofstream out_;
    std::uint32_t sample_rate_ = 0;
    AudioFileFormat format_;
    std::uint64_t limit_ = most_bytes;
    std::uint64_t noise_ = 0; // what the next of the dither comes from
    std::uint64_t frames_ = 0;
    std::uint64_t clipped_ = 0;
    float peak_ = 0.0F;
    // FLAC only: what does not fill a frame yet, and how many there are.
    std::array<std::vector<std::int32_t>, 2> waiting_;
    std::uint32_t flac_frames_ = 0;
    bool complete_ = false;
    bool finished_ = false;
};

} // namespace evenflow::engine
