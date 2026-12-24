// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/waveform_overview.hpp>

#include <algorithm>
#include <array>
#include <exception>
#include <new>
#include <span>
#include <vector>

namespace evenflow::engine {
namespace {

// Peaks made ready at a time: often enough to fill in smoothly, rarely
// enough that the atomic is no cost.
constexpr std::size_t publish_every = 64;

} // namespace

WaveformOverview::WaveformOverview(std::size_t channel_count, std::size_t frames)
    : channel_count_(channel_count),
      peak_count_((frames + frames_per_peak - 1) / frames_per_peak),
      peaks_(channel_count * peak_count_)
{
}

void WaveformOverview::compute(const AudioData& audio) noexcept
{
    // Of one that is played from the disk, what is looked at now.
    std::vector<std::vector<float>> read;
    std::array<float*, 2> into{};
    if (audio.disk() != nullptr) {
        try {
            read.assign(channel_count_, std::vector<float>(publish_every * frames_per_peak));
        } catch (const std::bad_alloc&) {
            return;
        }
        std::ranges::transform(read, into.begin(), [](auto& channel) { return channel.data(); });
    }
    std::size_t first = 0; // of what was read
    for (std::size_t peak = 0; peak < peak_count_; ++peak) {
        std::size_t from = peak * frames_per_peak;
        std::size_t to = std::min(audio.frames(), from + frames_per_peak);
        if (audio.disk() != nullptr) {
            if (peak % publish_every == 0) {
                first = from;
                try {
                    audio.read(first,
                               std::min(audio.frames() - first, publish_every * frames_per_peak),
                               std::span<float* const>(into).first(channel_count_));
                } catch (const std::exception&) {
                    return; // it stays incomplete
                }
            }
            from -= first;
            to -= first;
        }
        for (std::size_t c = 0; c < channel_count_; ++c) {
            const auto samples = read.empty() ? audio.channel(c) : std::span<const float>(read[c]);
            const auto [low, high] = std::minmax_element(samples.begin() + static_cast<std::ptrdiff_t>(from),
                                                         samples.begin() + static_cast<std::ptrdiff_t>(to));
            peaks_[c * peak_count_ + peak] = Peak{*low, *high};
        }
        if ((peak + 1) % publish_every == 0 || peak + 1 == peak_count_) {
            ready_.store(peak + 1, std::memory_order_release);
        }
    }
}

bool WaveformOverview::restore(const std::vector<Peak>& peaks) noexcept
{
    if (peaks.size() != peaks_.size()) {
        return false;
    }
    std::copy(peaks.begin(), peaks.end(), peaks_.begin());
    ready_.store(peak_count_, std::memory_order_release);
    return true;
}

} // namespace evenflow::engine
