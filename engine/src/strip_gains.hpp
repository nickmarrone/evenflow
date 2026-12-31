// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a track's strip does to its sound, as a gain for each side over the block
// being rendered: its volume times its pan (MIX-1, MIX-2), times what mute and solo
// let through (MIX-3, MIX-4), which fades.
//
// The gains are only worked out here. The sum that the track goes into multiplies by
// them (add_inputs()), and so do its Sends.

#include <evenflow/engine/crossfader.hpp>
#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace evenflow::engine {

class StripGains {
public:
    enum class State : std::uint8_t {
        silent, // nothing comes through
        steady, // the same gains all along
        moving, // gains for each frame
    };

    // What decides, besides the mute, whether the track is heard.
    struct Hearing {
        bool let = false;            // solo lets it be, and it is not leaving
        std::size_t ramp_frames = 0; // how long a change takes
        CrossfadeSide side = CrossfadeSide::none; // XFD-1
        CrossfadeCurve curve = CrossfadeCurve::even_power;
    };

    // The gains at one frame: for each side, and the part of them that mute and solo
    // make, which is the same for both.
    struct Gains {
        double left = 0.0;
        double right = 0.0;
        double audible = 0.0;
    };

    // UI thread, when compiling: the Destinations that they follow.
    // A track's pan follows the pan law (MIX-2), a Layer's is a balance (STK-10).
    enum class Pan : std::uint8_t { law, balance };
    void follow(const DestinationValues& values, DestinationValues::Index volume,
                DestinationValues::Index pan, DestinationValues::Index mute,
                Pan pan_kind = Pan::law) noexcept;
    // The crossfader's position in the strip's time, for one that is on a side of it.
    void cross_with(DestinationValues::Index position) noexcept { position_ = position; }
    void reserve_block(std::size_t frames);

    // Audio thread, in each block once the DestinationValues have run: works out the
    // gains of its `frames` frames, good until the next block; or, where the track has
    // no sound, only moves on as that does, and is silent.
    void work_out(std::size_t frames, const Hearing& hearing) noexcept EVENFLOW_REALTIME;
    void skip(std::size_t frames, const Hearing& hearing) noexcept EVENFLOW_REALTIME;

    [[nodiscard]] State state() const noexcept EVENFLOW_REALTIME { return state_; }
    [[nodiscard]] Gains at(std::size_t frame) const noexcept EVENFLOW_REALTIME
    {
        switch (state_) {
        case State::silent: break;
        case State::steady: return steady_;
        case State::moving:
            return {.left = lefts_[frame],
                    .right = rights_[frame],
                    .audible = audible_moves_ ? audibles_[frame] : steady_.audible};
        }
        return {};
    }
    // Calls `body(left, right)` with what gives each side's gain for a frame, unless
    // silent.
    template <typename Body>
    void apply(Body&& body) const noexcept EVENFLOW_REALTIME
    {
        if (state_ == State::steady) {
            body([gain = steady_.left](std::size_t) noexcept EVENFLOW_REALTIME { return gain; },
                 [gain = steady_.right](std::size_t) noexcept EVENFLOW_REALTIME { return gain; });
        } else if (state_ == State::moving) {
            body([gains = lefts_.data()](std::size_t n) noexcept EVENFLOW_REALTIME {
                     return gains[n];
                 },
                 [gains = rights_.data()](std::size_t n) noexcept EVENFLOW_REALTIME {
                     return gains[n];
                 });
        }
    }

    // Audio thread: goes on from the same strip in the graph being replaced. Its
    // Destinations do so by themselves.
    void take_over_from(const StripGains& previous) noexcept EVENFLOW_REALTIME
    {
        audible_ = previous.audible_;
        cross_ = previous.cross_;
        if (!position_) {
            cross_.leave();
        }
    }

private:
    const DestinationValues* values_ = nullptr;
    DestinationValues::Index volume_ = 0;
    DestinationValues::Index pan_ = 0;
    DestinationValues::Index mute_ = 0;
    Pan pan_kind_ = Pan::law;

    [[nodiscard]] PanGains sides_of(double pan) const noexcept EVENFLOW_REALTIME
    {
        return pan_kind_ == Pan::balance ? balance_gains(pan) : pan_gains(pan);
    }

    // What the crossfader does (XFD-2): nothing to a strip on neither side.
    struct Cross {
        GainRamp on_a; // 1 while on that side
        GainRamp on_b;
        CrossfadeCurve curve = CrossfadeCurve::even_power;
        CrossfadeCurve former = CrossfadeCurve::even_power;
        GainRamp turned; // from the former curve to this one
        GainRamp left;   // to 1 from where it was, once there is no position to follow
        double last = 1.0;
        bool begun = false;

        void aim(const Hearing& hearing, bool has_position) noexcept EVENFLOW_REALTIME;
        void leave() noexcept EVENFLOW_REALTIME;
        void advance(std::size_t frames) noexcept EVENFLOW_REALTIME;
        [[nodiscard]] bool moves() const noexcept EVENFLOW_REALTIME
        {
            return !(on_a.settled() && on_b.settled() && turned.settled() && left.settled());
        }
        // Whether it leaves everything as it is.
        [[nodiscard]] bool idle() const noexcept EVENFLOW_REALTIME
        {
            return !moves() && on_a.value() == 0.0 && on_b.value() == 0.0 && left.value() == 1.0;
        }
        [[nodiscard]] double next(double position) noexcept EVENFLOW_REALTIME;
    };
    std::optional<DestinationValues::Index> position_;
    Cross cross_;

    // 1 while the track is heard, 0 while it is not.
    GainRamp audible_;

    // The block's.
    State state_ = State::silent;
    Gains steady_;
    bool audible_moves_ = false;
    std::vector<double> lefts_;
    std::vector<double> rights_;
    std::vector<double> audibles_;
};

} // namespace evenflow::engine
