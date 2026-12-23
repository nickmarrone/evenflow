// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/modulation_time.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace evenflow::engine {

// Plays a Lane (AUT-3, AUT-5): where it is on its Destination's travel in each frame, for as
// long as the audio there is late.
class AutomationPlayer {
public:
    // UI thread; allocates.
    AutomationPlayer(std::shared_ptr<const AutomationPoints> points,
                     const DestinationRange& range);
    // Makes room for blocks of up to `frames` frames, to be read up to `lateness` later.
    void reserve(std::size_t lateness, std::size_t frames);

    // Audio thread.

    // For the next run(): whether it counts (AUT-9) from there on, or, given a frame of that
    // run, from that one.
    void set_counts(bool counts, std::optional<std::size_t> from = std::nullopt) noexcept
        EVENFLOW_REALTIME
    {
        next_counts_ = counts;
        change_ = from;
    }
    // The next `frames` frames. A jump of a value that is smoothed is gone over in
    // `ramp_frames`.
    void run(std::size_t frames, const ModulationTime& time, std::size_t ramp_frames) noexcept
        EVENFLOW_REALTIME;

    struct Moment {
        double travel = 0.0;
        bool counts = true;
        // It is not where it was on its way to be: another value starts here.
        bool jumps = false;
    };
    // `frames` frames before the next one to run. Before the first known, it is at that one.
    [[nodiscard]] Moment ago(std::size_t frames) const noexcept EVENFLOW_REALTIME
    {
        frames = std::min(frames, known_);
        return moments_[position_ >= frames ? position_ - frames
                                            : position_ + moments_.size() - frames];
    }
    // Whether that is the same for each of the last `frames` frames; true of those before the
    // first known.
    [[nodiscard]] bool stood_for(std::size_t frames) const noexcept EVENFLOW_REALTIME
    {
        return stands_ >= std::min(frames, known_);
    }
    // Goes on from the one of the graph before, perhaps with other points.
    void take_over_from(const AutomationPlayer& previous) noexcept EVENFLOW_REALTIME;

private:
    struct Point {
        Tick tick = 0;
        double travel = 0.0;
        double curve = 0.0;
        bool hold = false;
    };

    void put(const Moment& moment) noexcept EVENFLOW_REALTIME;
    // How far it leaps from the point before `index` to that point.
    [[nodiscard]] double leap_to(std::size_t index) const noexcept EVENFLOW_REALTIME;
    // Where it is after the point before next_, `into` ticks from the start of the run.
    [[nodiscard]] double travel_at(const ModulationTime& time, double into) const noexcept
        EVENFLOW_REALTIME;

    std::shared_ptr<const AutomationPoints> given_; // to know them again
    std::vector<Point> points_;
    bool smoothed_ = true;
    // The first point that is yet to come.
    std::size_t next_ = 0;
    // Where the transport comes to after the last run; none before one, or with other points.
    std::optional<Tick> tick_{};
    double into_tick_ = 0.0;
    // What is left of a jump, on its way to 0.
    GainRamp leaving_{};
    bool counts_ = true;
    bool next_counts_ = true;
    std::optional<std::size_t> change_{};
    // In a ring, as a Source's output.
    std::vector<Moment> moments_{};
    std::size_t position_ = 0;
    std::size_t known_ = 0;
    std::size_t stands_ = 0;
};

} // namespace evenflow::engine
