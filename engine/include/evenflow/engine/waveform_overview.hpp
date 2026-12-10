// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_data.hpp>

#include <atomic>
#include <cstddef>
#include <vector>

namespace evenflow::engine {

// The lowest and highest sample in a short stretch of audio.
struct Peak {
    float min = 0.0f;
    float max = 0.0f;

    friend bool operator==(const Peak&, const Peak&) = default;
};

// A waveform overview of one clip's audio (AUD-4): for each channel, the
// peaks of consecutive stretches of frames_per_peak frames (the last one may
// be shorter).
//
// It is computed in the background and fills in from the start while it is
// computed: one thread calls compute() or restore(); any other thread may
// read ready(), peak() and complete() meanwhile without locking. A clip does
// not wait for it.
class WaveformOverview {
public:
    static constexpr std::size_t frames_per_peak = 256;

    // The overview of `frames` frames of `channel_count` channels, with no
    // peak ready yet.
    WaveformOverview(std::size_t channel_count, std::size_t frames);

    [[nodiscard]] std::size_t channel_count() const noexcept { return channel_count_; }
    [[nodiscard]] std::size_t peak_count() const noexcept { return peak_count_; }

    // How many peaks, from the first, are ready in every channel.
    [[nodiscard]] std::size_t ready() const noexcept
    {
        return ready_.load(std::memory_order_acquire);
    }
    [[nodiscard]] bool complete() const noexcept { return ready() == peak_count_; }

    // The peak of `channel` at `index`; index < ready().
    [[nodiscard]] Peak peak(std::size_t channel, std::size_t index) const noexcept
    {
        return peaks_[channel * peak_count_ + index];
    }

    // Computes the peaks of `audio` (which must have the channel count and
    // frames this was made for), making them ready as it goes. Writer thread
    // only; takes time proportional to the audio.
    void compute(const AudioData& audio) noexcept;

    // Takes the peaks of a finished overview, channel after channel, as
    // peaks() returned them. Returns false (changing nothing) if there are not
    // channel_count() * peak_count() of them. Writer thread only.
    bool restore(const std::vector<Peak>& peaks) noexcept;

    // Every peak, channel after channel. Only once complete().
    [[nodiscard]] const std::vector<Peak>& peaks() const noexcept { return peaks_; }

private:
    static_assert(std::atomic<std::size_t>::is_always_lock_free);

    std::size_t channel_count_;
    std::size_t peak_count_;
    std::vector<Peak> peaks_; // sized once; ready_ says how much of it is valid
    std::atomic<std::size_t> ready_{0};
};

} // namespace evenflow::engine
