// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/modulation_time.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

enum class ClipId : std::uint64_t; // project.hpp

// Where in its clip a Track is over some frames (CLA-2), in the ticks of ClipAutomation.
struct ClipPart {
    std::size_t frames = 0;
    ClipId clip{}; // none for none
    bool starts = false; // it does not go on from the part before
    // At the first frame. It is as far in as this since the clip started, which does not go
    // round with the loop.
    double place = 0.0;
    double since = 0.0;
    double per_frame = 0.0;
    bool loops = false; // then from the one to the other
    double loop_begin = 0.0;
    double loop_end = 0.0;
};

// Plays a Lane (AUT-3, AUT-5), or the Clip Automation that a Track's clips have for a
// Destination (CLA-1): where it is on the Destination's travel in each frame, for as long as the
// audio there is late.
class AutomationPlayer {
public:
    // Of a clip: which has it, and the length of its own, if it has one.
    struct OfClip {
        std::shared_ptr<const AutomationPoints> points;
        ClipId clip{};
        std::optional<Tick> length{};
    };

    // UI thread; allocates.
    AutomationPlayer(const std::vector<OfClip>& clips, const DestinationRange& range);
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
    // The same for clips, over all of the parts: it counts while a clip plays that has some.
    // What is left without a part stays as it is.
    void run(std::size_t frames, std::span<const ClipPart> parts, std::size_t ramp_frames) noexcept
        EVENFLOW_REALTIME;

    struct Moment {
        double travel = 0.0;
        bool counts = true;
        // It is not where it was on its way to be: another value starts here. Of clips, also
        // where it starts to count or stops, if the value is not smoothed.
        bool jumps = false;
    };
    // Of clips: whether what is being played goes on from before, as nothing was edited.
    [[nodiscard]] bool goes_on() const noexcept EVENFLOW_REALTIME
    {
        return !counts_ || tick_.has_value();
    }
    // `frames` frames before the next one to run. Before the first known, it is at that one.
    [[nodiscard]] Moment ago(std::size_t frames) const noexcept EVENFLOW_REALTIME
    {
        frames = std::min(frames, known_);
        const std::size_t at =
            position_ >= frames ? position_ - frames : position_ + travels_.size() - frames;
        return {.travel = travels_[at],
                .counts = (marks_[at] & rests) == 0,
                .jumps = (marks_[at] & leaps) != 0};
    }
    // Whether that is the same for each of the last `frames` frames; true of those before the
    // first known.
    [[nodiscard]] bool stood_for(std::size_t frames) const noexcept EVENFLOW_REALTIME
    {
        return stands_ >= std::min(frames, known_);
    }
    // Whether each of the last `frames` frames is known, counts and is no jump.
    [[nodiscard]] bool flowed_for(std::size_t frames) const noexcept EVENFLOW_REALTIME
    {
        return flows_ >= frames;
    }
    // The travel from `from` frames ago on, for so many frames, all known: the second part
    // where the ring begins again.
    [[nodiscard]] std::array<std::span<const double>, 2>
    since(std::size_t from, std::size_t frames) const noexcept EVENFLOW_REALTIME
    {
        const std::span<const double> all(travels_);
        const std::size_t first =
            position_ >= from ? position_ - from : position_ + all.size() - from;
        const std::size_t before_end = std::min(frames, all.size() - first);
        return {all.subspan(first, before_end), all.first(frames - before_end)};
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
    struct Curve {
        OfClip given; // to know it again
        std::vector<Point> points;
    };
    // Where on its curve a stretch of frames begins, and how fast it goes.
    struct Stretch {
        std::size_t frames = 0;
        Tick tick = 0;
        double into_tick = 0.0;
        double per_frame = 0.0;
        double slack = 0.0; // so much too early, in ticks, is on time
        bool moves = true;
    };

    [[nodiscard]] const std::vector<Point>& points() const noexcept EVENFLOW_REALTIME
    {
        return curves_[curve_].points;
    }
    // Goes along that curve.
    void run_along(std::size_t curve, const Stretch& stretch, std::size_t ramp_frames) noexcept
        EVENFLOW_REALTIME;
    void rest(std::size_t frames) noexcept EVENFLOW_REALTIME;
    void put(const Moment& moment) noexcept EVENFLOW_REALTIME;
    // The last one again, so many times.
    void stand(std::size_t frames) noexcept EVENFLOW_REALTIME;
    // From the frame `at` of the stretch on: as many frames as can be put at once, since
    // nothing happens in them, and which end before `end`. None if there are only a few.
    std::size_t put_along(const Stretch& stretch, std::size_t at, std::size_t end,
                          double per_frame) noexcept EVENFLOW_REALTIME;
    // How far it leaps from the point before `index` to that point.
    [[nodiscard]] double leap_to(std::size_t index) const noexcept EVENFLOW_REALTIME;
    // Where it is after the point before next_, `into` ticks after the stretch's tick.
    [[nodiscard]] double travel_at(const Stretch& stretch, double into) const noexcept
        EVENFLOW_REALTIME;

    std::vector<Curve> curves_; // a Lane is one
    bool of_clips_ = false;
    bool smoothed_ = true;
    std::size_t curve_ = 0; // the one gone along last
    std::size_t rested_ = 0; // for so many frames, of clips
    // The first point that is yet to come.
    std::size_t next_ = 0;
    // Where it comes to after the last run; none before one, or with other points.
    std::optional<Tick> tick_{};
    double into_tick_ = 0.0;
    // What is left of a jump, on its way to 0.
    GainRamp leaving_{};
    bool counts_ = true;
    bool next_counts_ = true;
    std::optional<std::size_t> change_{};
    // In a ring, as a Source's output.
    std::vector<double> travels_{};
    std::vector<std::uint8_t> marks_{}; // for each, what is not as usual
    static constexpr std::uint8_t rests = 1; // it does not count
    static constexpr std::uint8_t leaps = 2;
    std::size_t position_ = 0;
    std::size_t known_ = 0;
    std::size_t stands_ = 0;
    std::size_t flows_ = 0; // flowed_for()
};

} // namespace evenflow::engine
