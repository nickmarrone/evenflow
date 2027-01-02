// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The tempo of what is tapped (MAP-16).

#include <evenflow/app/undo_history.hpp>

#include <evenflow/engine/musical_time.hpp>

#include <deque>
#include <optional>

namespace evenflow::app {

class TapTempo {
public:
    // Of so many taps the tempo is the mean.
    static constexpr std::size_t most_taps = 9;
    // After a pause longer than this, in seconds, the next tap is a first one.
    static constexpr double longest_pause = 2.0;

    // A tap at so many seconds. The tempo, from the second one on. One that is much sooner or
    // later than those before it begins another tempo with the one before.
    [[nodiscard]] std::optional<engine::Tempo> tap(double seconds);
    // All taps without a pause between them are one undo step.
    [[nodiscard]] Gesture gesture() const noexcept { return gesture_; }

private:
    std::deque<double> taps_;
    Gesture gesture_{};
};

} // namespace evenflow::app
