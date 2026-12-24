// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/automation_player.hpp>
#include <evenflow/engine/cv_cycle.hpp>
#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

// Clip Modulation as a CV module (CLM-1, CLM-3): the curve that the clip its track plays has
// for it, and 0 without one. A step in a curve is one, on its frame.
class CvClipModulation final : public CvModule {
public:
    enum Input : std::size_t { level, bias, inputs };

    CvClipModulation(const std::vector<AutomationPlayer::OfClip>& clips, CvRange range);

    [[nodiscard]] static std::vector<double> settings_of(double level = 1.0, double bias = 0.0);

    // Before each run() of the graph: where the track is in its clips over that block, which
    // starts at `now` on the graph's clock.
    void play(std::span<const ClipPart> parts, std::int64_t now) noexcept EVENFLOW_REALTIME;

    [[nodiscard]] CvPorts ports() const noexcept override;
    void prepare(double sample_rate, std::size_t max_frames) override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override;
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    struct Point {
        double tick = 0.0;
        double value = 0.0; // from -1 to +1
        double curve = 0.0;
        bool hold = false;
    };
    struct Curve {
        ClipId clip{};
        double length = 0.0; // of its own, or 0
        std::vector<Point> points{};
    };
    // A part of a clip that starts on that frame of the graph's clock.
    struct Part {
        std::int64_t frame = 0;
        ClipPart part{};
    };

    // None if the clip has none.
    [[nodiscard]] const Curve* curve_of(ClipId clip) const noexcept EVENFLOW_REALTIME;
    // Where on its curve a part is at a frame, and where it goes round.
    struct Place {
        double tick = 0.0;
        double end = 0.0; // infinity if it does not
    };
    [[nodiscard]] static Place place_at(const Curve& curve, const Part& part,
                                        std::int64_t frame) noexcept EVENFLOW_REALTIME;
    // Whether `next` only goes on with `part`.
    [[nodiscard]] bool goes_on(const Part& part, const Part& next) const noexcept
        EVENFLOW_REALTIME;

    std::vector<Curve> curves_;
    CvRange range_;
    Part now_{};
    bool edited_ = false;
    // Of the block, those that do not just go on.
    std::vector<Part> coming_{};
    std::size_t next_ = 0;
    std::size_t count_ = 0;
    CvTrail trail_{}; // before Level and Bias, from -1 to +1
};

} // namespace evenflow::engine
