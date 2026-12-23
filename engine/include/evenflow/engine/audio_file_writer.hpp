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
    // Throws std::runtime_error, saying why, if it cannot be written there.
    AudioFileWriter(std::filesystem::path file, std::uint32_t sample_rate);
    ~AudioFileWriter();
    AudioFileWriter(const AudioFileWriter&) = delete;
    AudioFileWriter& operator=(const AudioFileWriter&) = delete;
    AudioFileWriter(AudioFileWriter&&) = delete;
    AudioFileWriter& operator=(AudioFileWriter&&) = delete;

    // How many frames there can be: 4 GB of them.
    static constexpr std::uint64_t most_frames = 536'870'000;

    // As many of one as of the other. Throws std::runtime_error if there is no room, or are
    // more than most_frames.
    void write(std::span<const float> left, std::span<const float> right);
    // Once all is written: what is left to do is no more than a new name. Throws as write() does.
    void complete();
    // Completes it if need be, and puts the file in its place. Throws as write() does.
    void finish();

private:
    [[noreturn]] void fail() const;

    std::filesystem::path file_;
    std::filesystem::path temporary_;
    std::ofstream out_;
    std::uint32_t sample_rate_ = 0;
    std::uint64_t frames_ = 0;
    bool complete_ = false;
    bool finished_ = false;
};

} // namespace evenflow::engine
