// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/cue_output.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

void CueOutput::set_volume_db(double volume_db) noexcept
{
    if (std::isnan(volume_db)) {
        return;
    }
    const double within =
        std::clamp(volume_db, MixerStrip::min_volume_db, MixerStrip::max_volume_db);
    volume_db_.store(within, std::memory_order_relaxed);
    gain_.store(db_to_gain(within), std::memory_order_relaxed);
}

void CueOutput::set_mix(double mix) noexcept
{
    if (!std::isnan(mix)) {
        mix_.store(std::clamp(mix, 0.0, 1.0), std::memory_order_relaxed);
    }
}

void CueOutput::render(double* left, double* right, const double* main_left,
                       const double* main_right, const double* click, std::size_t frames,
                       std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    const double mix = mix_.load(std::memory_order_relaxed);
    cued_.set_target(1.0 - mix, ramp_frames);
    main_.set_target(mix, ramp_frames);
    volume_.set_target(gain_.load(std::memory_order_relaxed), ramp_frames);
    for (std::size_t n = 0; n < frames; ++n) {
        const double of_cued = cued_.next();
        const double of_main = main_.next();
        const double volume = volume_.next();
        const double clicked = click != nullptr ? click[n] : 0.0;
        left[n] = volume * (of_cued * left[n] + of_main * main_left[n] + clicked);
        right[n] = volume * (of_cued * right[n] + of_main * main_right[n] + clicked);
    }
}

} // namespace evenflow::engine
