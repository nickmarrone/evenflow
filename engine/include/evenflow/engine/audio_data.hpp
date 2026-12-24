// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/disk_sound.hpp>
#include <evenflow/engine/sound_source.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace evenflow::engine {

// Audio to play: one channel (mono) or two (left and right) of 32-bit float samples
// (SIG-1), at the sample rate it was recorded at. It is held in memory, ready to play
// without waiting for the disk (GRID-20), or is long and played from the disk (DSK-1):
// then only what is held of disk() may be read of its channels.
//
// Immutable once made, so clips on the UI thread and the audio thread can
// share one copy; the audio thread only reads it.
class AudioData {
public:
    // Throws std::invalid_argument unless there are one or two channels of
    // the same length and sample_rate is positive.
    AudioData(std::uint32_t sample_rate, std::vector<std::vector<float>> channels);
    // One that is played from the disk, read by `reader`.
    AudioData(std::shared_ptr<const SoundSource> source, std::shared_ptr<DiskReader> reader);

    [[nodiscard]] std::uint32_t sample_rate() const noexcept { return sample_rate_; }
    [[nodiscard]] std::size_t channel_count() const noexcept
    {
        return disk_ ? disk_->channel_count() : channels_.size();
    }
    [[nodiscard]] std::size_t frames() const noexcept
    {
        return disk_ ? disk_->frames() : channels_.front().size();
    }
    // Null if all of it is in memory.
    [[nodiscard]] const DiskSound* disk() const noexcept { return disk_.get(); }
    [[nodiscard]] const std::shared_ptr<DiskReader>& reader() const noexcept { return reader_; }

    // The samples of one channel; index < channel_count().
    [[nodiscard]] std::span<const float> channel(std::size_t index) const noexcept
    {
        return disk_ ? disk_->channel(index) : std::span<const float>(channels_[index]);
    }
    // Copies frames [first, first + count) into one buffer for each channel, from wherever they
    // are: not on the audio thread. Throws AudioFileError if they cannot be read.
    void read(std::size_t first, std::size_t count, std::span<float* const> into) const;
    // The same, for one whose samples are still coming in.
    [[nodiscard]] std::span<float> samples(std::size_t index) noexcept { return channels_[index]; }

private:
    std::uint32_t sample_rate_;
    std::vector<std::vector<float>> channels_; // empty for one played from the disk
    std::shared_ptr<DiskReader> reader_;
    std::shared_ptr<const DiskSound> disk_;
};

} // namespace evenflow::engine
