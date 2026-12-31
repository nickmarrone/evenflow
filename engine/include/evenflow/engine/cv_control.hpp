// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Where CV moves a control of Evenflow (TOOL-44): a volume, a cutoff, an LFO's rate, the
// strength of a cable. All of it is on the control's travel, from 0 to 1.

#include <evenflow/engine/cv_cycle.hpp>
#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace evenflow::engine {

// A signal on its way into a control, as a part of the range of the output it is from (MOD-2):
// from -1 to 1, or from 0 to 1.
class CvShape final : public CvModule {
public:
    enum Input : std::size_t {
        signal,
        curve,   // MOD-4, from -1 to +1
        one_way, // MOD-16, 1 or 0: a bipolar one goes from 0 to 1 as well
        inputs
    };

    // `source` is the range of what it hears.
    explicit CvShape(CvRange source) : source_(source) {}

    [[nodiscard]] static std::vector<double> settings_of(double curve, bool one_way)
    {
        return {0.0, curve, one_way ? 1.0 : 0.0};
    }

    [[nodiscard]] CvPorts ports() const noexcept override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;

private:
    [[nodiscard]] double shaped(double volts, double bend, double one_way_by) const noexcept
        EVENFLOW_REALTIME;

    CvRange source_;
};

// From 0 to 1 or back, or from one value to another, over some frames.
struct CvRamp {
    double value = 0.0;
    double target = 0.0;
    std::int64_t left = 0;

    void move(std::int64_t frames) noexcept EVENFLOW_REALTIME
    {
        value = after(frames);
        left = left > frames ? left - frames : 0;
    }
    [[nodiscard]] double after(std::int64_t frames) const noexcept EVENFLOW_REALTIME
    {
        return frames >= left ? target
                              : value + (target - value) * static_cast<double>(frames)
                                            / static_cast<double>(left);
    }
    void go(double to, std::int64_t frames) noexcept EVENFLOW_REALTIME
    {
        if (to != target) {
            target = to;
            left = frames;
        }
        if (left == 0) {
            value = target;
        }
    }
    void cut(CvStretch& stretch) const noexcept EVENFLOW_REALTIME
    {
        if (left > 0) {
            stretch.cut(left);
        }
    }
};

// The control. Its Base Value is the control's own, unless something on top of it counts: its
// Lane, then the clips' automation, then a Range, then a hand that has taken it over (MOD-1,
// AUT-7, CLA-4, MOD-24). Offsets add to that. From one to another it goes in a few
// milliseconds, or at once if it is one that jumps.
class CvControl final : public CvModule {
public:
    enum Input : std::size_t {
        base,
        lane, lane_on, // the value, and a gate that says whether it counts
        clips, clips_on,
        range, range_on, minimum, maximum,
        offsets,
        inputs
    };
    enum Output : std::size_t {
        value,
        base_value, // before the Offsets
        outputs
    };
    enum class Kind : std::uint8_t {
        smooth, // a new Base Value is reached in a few milliseconds
        direct, // at once, as for a CV level
        steps,  // a switch or a list: so is all else
    };

    explicit CvControl(Kind kind);

    [[nodiscard]] static std::vector<double> settings_of(double base_travel)
    {
        std::vector<double> all(inputs, 0.0);
        all[base] = base_travel;
        all[maximum] = 1.0;
        return all;
    }

    // Between runs of the graph: a hand holds it there (MOD-24), or moves on.
    void take_over(double travel) noexcept EVENFLOW_REALTIME;
    // The same so many frames into the next run (MAP-10). Of more than fit before that, the
    // last ones count.
    void take_over(double travel, std::int64_t after) noexcept EVENFLOW_REALTIME;
    // It goes back to what drives it in so many frames (MOD-25).
    void release(std::int64_t frames) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool held() const noexcept EVENFLOW_REALTIME
    {
        return holds_ || moves_count_ != 0;
    }
    // Where a hand that holds it is taking it.
    [[nodiscard]] double held_at() const noexcept EVENFLOW_REALTIME
    {
        return moves_count_ != 0 ? moves_[moves_count_ - 1].to : hand_to_;
    }
    // Whether anything but a hand sets its Base Value now.
    [[nodiscard]] bool layered() const noexcept EVENFLOW_REALTIME
    {
        for (const Layer& layer : layers_) {
            if (layer.share.target != 0.0) {
                return true;
            }
        }
        return false;
    }
    // Whether its Base Value is, even in part, not the control's own.
    [[nodiscard]] bool driven() const noexcept EVENFLOW_REALTIME
    {
        const auto counts = [](const CvRamp& ramp) noexcept EVENFLOW_REALTIME {
            return ramp.value != 0.0 || ramp.target != 0.0;
        };
        return counts(hand_) || counts(layers_[of_lane].share) || counts(layers_[of_clips].share)
               || counts(layers_[of_range].share);
    }
    // Whether more was asked for than it can be, since the last call.
    [[nodiscard]] bool was_clamped() noexcept EVENFLOW_REALTIME
    {
        const bool was = clamped_;
        clamped_ = beyond_;
        return was;
    }

    [[nodiscard]] CvPorts ports() const noexcept override;
    void prepare(double sample_rate, std::size_t max_frames) override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        if (handled_ || moves_new_) {
            return 0;
        }
        return moves_count_ != 0 ? moves_[0].at : never;
    }
    void joins() noexcept EVENFLOW_REALTIME override { joins_ = true; }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    // What lies on top of the Base Value, as far as it counts. Let go, it stays where it was
    // until nothing of it is heard.
    struct Layer {
        CvRamp share{};
        CvTrail at{};
        bool off = true; // it did not count in the last stretch
    };
    enum Part : std::size_t { of_lane, of_clips, of_range, layers };

    std::array<CvInputPort, inputs> ports_{};
    Kind kind_;
    std::int64_t glide_ = 1;
    bool started_ = false;
    bool joins_ = false;
    bool edited_ = false;
    std::array<Layer, layers> layers_{};
    CvRamp presence_{}; // of the Offsets, for a control that joins a graph that runs
    bool holds_ = false;
    bool handled_ = false;    // since the last run
    double hand_to_ = 0.0;    // where the hand put it
    // Where it will put it, in order: `at` is a frame of the graph, but in those added since
    // the last run counts from the next one.
    struct Move {
        std::int64_t at = 0;
        double to = 0.0;
        bool added = true;
    };
    std::array<Move, 16> moves_{};
    std::size_t moves_count_ = 0;
    bool moves_new_ = false;
    std::int64_t release_ = 1;
    CvRamp hand_{}; // how much the hand counts, and where it is
    CvRamp hand_at_{};
    CvTrail driven_{};        // the Base Value, as it was put out
    bool clamped_ = false;
    bool beyond_ = false; // in the last stretch, which may still go on
};

} // namespace evenflow::engine
