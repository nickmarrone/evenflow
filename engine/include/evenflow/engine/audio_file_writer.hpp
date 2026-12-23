// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>

namespace evenflow::engine {

// Writes a stereo WAV file of 32-bit floats piece by piece, under another name beside its
// place, where it comes once it is whole (EXP-11). Until then, nothing is at its place, or what
// was there before; without finish() nothing is left. Any thread but the audio thread.
class AudioFileWriter {
public:
    // Throws std::runtime_error, saying why, if it cannot be written there or would be longer
    // than such a file can be.
    AudioFileWriter(std::filesystem::path file, std::uint32_t sample_rate, std::uint64_t frames);
    ~AudioFileWriter();
    AudioFileWriter(const AudioFileWriter&) = delete;
    AudioFileWriter& operator=(const AudioFileWriter&) = delete;
    AudioFileWriter(AudioFileWriter&&) = delete;
    AudioFileWriter& operator=(AudioFileWriter&&) = delete;

    // As many of one as of the other. Throws std::runtime_error if there is no room.
    void write(std::span<const float> left, std::span<const float> right);
    // Once all the frames are written. Throws as write() does.
    void finish();

private:
    [[noreturn]] void fail() const;

    std::filesystem::path file_;
    std::filesystem::path temporary_;
    std::ofstream out_;
    std::uint64_t left_to_write_ = 0;
    bool finished_ = false;
};

} // namespace evenflow::engine
