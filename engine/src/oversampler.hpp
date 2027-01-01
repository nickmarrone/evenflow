// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// To two, four or eight times the sample rate and back (FX-9), both sides at once. Each doubling is a
// halfband filter: a windowed sinc of linear phase, whose delay is a whole number of frames
// there and back, or, without a delay, the filter's own (halfband_iir.hpp). Up to 20 kHz the
// sound is as it was; what would fold back is 90 dB down.

#include <evenflow/engine/realtime.hpp>

#include "both_sides.hpp"
#include "halfband_iir.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace evenflow::engine {

// A halfband filter of 4 * `half` - 1 taps, to twice the rate and back.
class HalfbandFir {
public:
    explicit HalfbandFir(std::size_t half);

    [[nodiscard]] std::array<Both, 2> up(Both in) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] Both down(Both first, Both second) noexcept EVENFLOW_REALTIME;
    // There and back, in frames of the lower rate.
    [[nodiscard]] std::size_t latency() const noexcept { return 2 * half_ - 1; }
    void reset() noexcept EVENFLOW_REALTIME;

private:
    // The last values, twice over, so that they always lie in a row.
    struct Row {
        std::vector<Both> values{};
        std::size_t write = 0;
        void put(Both value) noexcept EVENFLOW_REALTIME;
        [[nodiscard]] Both ago(std::size_t count) const noexcept EVENFLOW_REALTIME;
    };
    [[nodiscard]] Both filtered(const Row& row) const noexcept EVENFLOW_REALTIME;

    std::size_t half_;
    // All but the one in the middle, which is a half, and only to there: they are the same
    // from both ends.
    std::vector<double> weights_{};
    Row up_{};
    Row down_first_{};
    Row down_second_{};
};

class Oversampler {
public:
    static constexpr std::size_t most = 8; // times
    // `doublings`: how often, from 1 to 3. Without a delay if it is `live`.
    Oversampler(std::size_t doublings, bool live);

    [[nodiscard]] std::size_t times() const noexcept { return std::size_t{1} << doublings_; }
    [[nodiscard]] std::size_t latency() const noexcept { return latency_; }
    // One frame, as times() of them, the first ones of `out`.
    void up(Both in, std::span<Both, most> out) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] Both down(std::span<const Both, most> in) noexcept EVENFLOW_REALTIME;
    void reset() noexcept EVENFLOW_REALTIME;

private:
    std::size_t doublings_;
    bool live_;
    std::size_t latency_ = 0;
    std::vector<HalfbandFir> filters_{};
    std::array<HalfbandIirOf<Both>, 3> live_filters_{};
    // What makes the delay of all of them a whole number of frames: one value kept back on
    // the way down, before the filter it is for.
    std::array<bool, 3> keeps_{};
    std::array<Both, 3> kept_{};
};

} // namespace evenflow::engine
