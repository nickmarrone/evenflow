// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/tap_tempo.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::app {

std::optional<engine::Tempo> TapTempo::tap(double seconds)
{
    if (taps_.empty() || seconds <= taps_.back() || seconds - taps_.back() > longest_pause) {
        taps_ = {seconds};
        gesture_ = Gesture::start();
        return std::nullopt;
    }
    if (taps_.size() > 1) {
        const double mean =
            (taps_.back() - taps_.front()) / static_cast<double>(taps_.size() - 1);
        if (std::abs(seconds - taps_.back() - mean) > mean / 3.0) {
            taps_ = {taps_.back()};
        }
    }
    taps_.push_back(seconds);
    if (taps_.size() > most_taps) {
        taps_.pop_front();
    }
    const double beat = (taps_.back() - taps_.front()) / static_cast<double>(taps_.size() - 1);
    return engine::Tempo::from_bpm(std::clamp(60.0 / beat,
                                              engine::Tempo::min_hundredths_of_bpm / 100.0,
                                              engine::Tempo::max_hundredths_of_bpm / 100.0));
}

} // namespace evenflow::app
