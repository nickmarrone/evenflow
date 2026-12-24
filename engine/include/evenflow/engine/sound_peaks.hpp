// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/waveform_overview.hpp>

#include <algorithm>
#include <cstddef>
#include <vector>

namespace evenflow::engine {

// The lowest and highest samples of a sound that grows (UI-144), of each
// WaveformOverview::frames_per_peak frames. One thread.
class SoundPeaks {
public:
    void add(const Peak& peak)
    {
        if (peaks_.size() % together == 0) {
            coarse_.push_back(peak);
        } else {
            coarse_.back() = both(coarse_.back(), peak);
        }
        peaks_.push_back(peak);
    }
    [[nodiscard]] std::size_t count() const noexcept { return peaks_.size(); }

    // Of all from `first` up to `last`, as far as they are there.
    [[nodiscard]] Peak over(std::size_t first, std::size_t last) const noexcept
    {
        last = std::min(last, peaks_.size());
        if (first >= last) {
            return {};
        }
        Peak found = peaks_[first];
        while (first < last) {
            if (first % together == 0 && first + together <= last) {
                found = both(found, coarse_[first / together]);
                first += together;
            } else {
                found = both(found, peaks_[first++]);
            }
        }
        return found;
    }

private:
    static constexpr std::size_t together = 64;
    [[nodiscard]] static Peak both(const Peak& a, const Peak& b) noexcept
    {
        return {.min = std::min(a.min, b.min), .max = std::max(a.max, b.max)};
    }

    std::vector<Peak> peaks_;
    std::vector<Peak> coarse_; // of so many together each
};

} // namespace evenflow::engine
