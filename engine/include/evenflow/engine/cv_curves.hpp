// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Curves of points played as CV: an automation Lane, and what the clips of a track have for a
// control or for Clip Modulation. A point is on its frame, and so is a step.

#include <evenflow/engine/clip_curves.hpp>
#include <evenflow/engine/cv_cycle.hpp>
#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

// The points of one curve, as places on a travel from 0 to 1.
class CvCurve {
public:
    CvCurve(const AutomationPoints& points, const DestinationRange& range);

    struct Read {
        CvTrail::Ends travel{};
        bool steps = false; // to another value, on the first frame
    };
    // Over the stretch, which ends at the next point or at `end` if that is earlier, both in
    // ticks. It is at `tick` and moves on by `pace` a frame. Where the curve is straight it
    // `lengthens` the stretch, for a module that puts out just that.
    [[nodiscard]] Read read(CvStretch& stretch, double tick, double pace, double end,
                            bool lengthens) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool empty() const noexcept { return points_.empty(); }

private:
    struct Point {
        double tick = 0.0;
        double travel = 0.0;
        double curve = 0.0;
        bool hold = false;
    };
    std::vector<Point> points_;
};

// What the clips of a track have, and where in them it is.
class CvClipCurves {
public:
    CvClipCurves(const std::vector<CurveOfClip>& clips,
                 const DestinationRange& range);

    void prepare(std::size_t max_frames);
    // Before each run() of the graph: where the track is in its clips over that block, which
    // starts at `now` on the graph's clock.
    void play(std::span<const ClipPart> parts, std::int64_t now) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME;

    struct Read {
        bool counts = false;  // the clip has a curve
        bool another = false; // which starts here, or an edit changed it
        bool steps = false;   // or goes round
        CvTrail::Ends travel{};
    };
    [[nodiscard]] Read read(CvStretch& stretch, bool lengthens) noexcept EVENFLOW_REALTIME;

    void take_over_from(const CvClipCurves& previous) noexcept EVENFLOW_REALTIME;

private:
    struct OfClip {
        ClipId clip{};
        double length = 0.0; // of its own, or 0
        CvCurve curve;
    };
    // A part of a clip that starts on that frame of the graph's clock.
    struct Part {
        std::int64_t frame = 0;
        ClipPart part{};
    };
    struct Place {
        double tick = 0.0;
        double end = 0.0; // where it goes round; infinity if it does not
    };

    // None if the clip has none.
    [[nodiscard]] const OfClip* curve_of(ClipId clip) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] static Place place_at(const OfClip& curve, const Part& part,
                                        std::int64_t frame) noexcept EVENFLOW_REALTIME;
    // Whether `next` only goes on with `part`.
    [[nodiscard]] bool goes_on(const Part& part, const Part& next) const noexcept
        EVENFLOW_REALTIME;

    std::vector<OfClip> curves_;
    Part now_{};
    double tick_ = 0.0; // where it was when it was last read
    bool edited_ = false;
    // Of the block, those that do not just go on.
    std::vector<Part> coming_{};
    std::size_t next_ = 0;
    std::size_t count_ = 0;
};

// Clip Modulation (CLM-1, CLM-3): the curve of the clip that plays, and 0 without one.
class CvClipModulation final : public CvModule {
public:
    enum Input : std::size_t { level, bias, inputs };

    CvClipModulation(const std::vector<CurveOfClip>& clips, CvRange range);

    [[nodiscard]] static std::vector<double> settings_of(double level = 1.0, double bias = 0.0);

    void play(std::span<const ClipPart> parts, std::int64_t now) noexcept EVENFLOW_REALTIME
    {
        curves_.play(parts, now);
    }

    [[nodiscard]] CvPorts ports() const noexcept override;
    void prepare(double sample_rate, std::size_t max_frames) override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        return curves_.wakes_at();
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    CvClipCurves curves_;
    CvRange range_;
    CvTrail trail_{}; // before Level and Bias, from -1 to +1
};

// What automation of a control puts out: where on its travel it is, and a gate that is on
// while it counts. Off, it stays where it was.
struct CvAutomation {
    enum Output : std::size_t { travel, on, outputs };
};

// Clip Automation (CLA-1) of a control.
class CvClipAutomation final : public CvModule {
public:
    CvClipAutomation(const std::vector<CurveOfClip>& clips,
                     const DestinationRange& range);

    void play(std::span<const ClipPart> parts, std::int64_t now) noexcept EVENFLOW_REALTIME
    {
        curves_.play(parts, now);
    }

    [[nodiscard]] CvPorts ports() const noexcept override;
    void prepare(double sample_rate, std::size_t max_frames) override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        return curves_.wakes_at();
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    CvClipCurves curves_;
    bool smoothed_;
    bool counts_ = false;
    CvTrail trail_{};
};

// A Lane (AUT-3, AUT-5): where the song is on its curve.
class CvLane final : public CvModule {
public:
    CvLane(const AutomationPoints& points, const DestinationRange& range);

    // Before a run() of the graph: whether it counts (AUT-9), from that frame of the graph's
    // clock on.
    void set_counts(bool counts, std::int64_t from) noexcept EVENFLOW_REALTIME;

    [[nodiscard]] CvPorts ports() const noexcept override;
    void prepare(double sample_rate, std::size_t max_frames) override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        return next_counts_ != counts_ ? change_ : never;
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    CvCurve curve_;
    bool smoothed_;
    bool started_ = false;
    bool counts_ = true;
    bool next_counts_ = true;
    std::int64_t change_ = 0;
    // Where it was, and how fast it went on.
    double tick_ = 0.0;
    double pace_ = 0.0;
    bool edited_ = false;
    CvTrail trail_{};
};

} // namespace evenflow::engine
