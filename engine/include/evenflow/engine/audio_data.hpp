// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

// Audio held in memory, ready to play without waiting for the disk (GRID-20):
// one channel (mono) or two (left and right) of 32-bit float samples (SIG-1),
// at the sample rate it was recorded at.
//
// Immutable once made, so clips on the UI thread and the audio thread can
// share one copy; the audio thread only reads it.
class AudioData {
public:
    // Throws std::invalid_argument unless there are one or two channels of
    // the same length and sample_rate is positive.
    AudioData(std::uint32_t sample_rate, std::vector<std::vector<float>> channels);

    [[nodiscard]] std::uint32_t sample_rate() const noexcept { return sample_rate_; }
    [[nodiscard]] std::size_t channel_count() const noexcept { return channels_.size(); }
    [[nodiscard]] std::size_t frames() const noexcept { return channels_.front().size(); }

    // The samples of one channel; index < channel_count().
    [[nodiscard]] std::span<const float> channel(std::size_t index) const noexcept
    {
        return channels_[index];
    }
    // The same, for one whose samples are still coming in.
    [[nodiscard]] std::span<float> samples(std::size_t index) noexcept { return channels_[index]; }

private:
    std::uint32_t sample_rate_;
    std::vector<std::vector<float>> channels_;
};

} // namespace evenflow::engine
