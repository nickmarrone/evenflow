// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/tempo_map.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>

namespace evenflow::engine {

// How fast the song goes from a frame on, in ticks a frame: now, and as far as it is known,
// later (TMP-5). What it is given must outlive it.
class Pace {
public:
    // The same all the time.
    constexpr Pace(double ticks_per_frame) noexcept : now_(ticks_per_frame) {} // NOLINT
    // From `at` on, where it is `rate`, along the song and round the loop range.
    Pace(const TickRate& rate, const TempoMap* song, const TickPosition& at,
         const std::optional<LoopRange>& loop) noexcept EVENFLOW_REALTIME;

    [[nodiscard]] constexpr double now() const noexcept { return now_; }
    [[nodiscard]] constexpr bool changes() const noexcept { return song_ != nullptr; }

    // The Project's amount of groove (GRV-4), which goes along with it.
    [[nodiscard]] constexpr double groove() const noexcept { return groove_; }
    constexpr void set_groove(double amount) noexcept { groove_ = amount; }

    // What it will have done after so many frames.
    struct Then {
        double ticks = 0.0; // on from here
        double speed = 0.0; // of the frame there
    };
    [[nodiscard]] Then after(double frames) const noexcept EVENFLOW_REALTIME;
    // From a frame on that is so many later, over which it stays as it is now.
    [[nodiscard]] Pace further(std::size_t frames) const noexcept EVENFLOW_REALTIME;
    // From a frame on that is so many later.
    [[nodiscard]] Pace later(std::size_t frames) const noexcept EVENFLOW_REALTIME;

private:
    struct Place {
        double tick = 0.0;
        double ticks = 0.0;
        double speed = 0.0;
    };
    [[nodiscard]] Place place_after(double frames) const noexcept EVENFLOW_REALTIME;

    double now_ = 0.0;
    double groove_ = 1.0;
    const TempoMap* song_ = nullptr;
    double tick_ = 0.0; // in the song
    double for_one_ = 0.0; // the speed at a hundredth of a BPM
    std::optional<LoopRange> loop_{};
};

} // namespace evenflow::engine
