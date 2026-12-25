// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/clock_tempo.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

namespace {

// A clock this close to the line, in seconds, never tells of a change.
constexpr double tolerance_seconds = 0.001;
// How much further off than the jitter so far clocks have to be to do so.
constexpr double beyond_jitter = 2.5;
// What is left, with each clock, of the jitter noted earlier.
constexpr double jitter_kept = 0.99;
// How many standard errors of the line's period the tempo told holds out for.
constexpr double sure = 4.0;
// A line this much better known than when the tempo was told is told anyway.
constexpr double better = 0.5;
// Frames are whole, so even a perfect clock is off by this much (a standard
// deviation).
constexpr double rounding = 0.29;

} // namespace

void ClockTempo::prepare(double sample_rate, int clocks_per_quarter) noexcept EVENFLOW_REALTIME
{
    sample_rate_ = sample_rate;
    clocks_per_quarter_ = clocks_per_quarter;
    const double fewer = clocks_per_quarter_ / midi_clocks;
    // How far off the period may be goes by the number of clocks to the power of 1.5, and by
    // the time between them.
    most_ = static_cast<std::size_t>(
        std::clamp(std::round(48.0 * std::cbrt(fewer * fewer)), 8.0,
                   static_cast<double>(longest)));
    least_ = clocks_per_quarter < 12 ? 2 : 4;
    recent_ = clocks_per_quarter < 12 ? 2 : 4;
    count_ = 0;
    clocked_ = false;
    gap_ = slowest();
    latest_ = 0.0;
    jitter_ = 0.0;
    period_ = 0.0;
    error_ = 0.0;
    tempo_.reset();
}

void ClockTempo::clock(std::int64_t frame) noexcept EVENFLOW_REALTIME
{
    if (count_ > 0 && static_cast<double>(frame - arrivals_[count_ - 1]) > patience()) {
        count_ = 0;
    }
    gap_ = clocked_ ? std::min(static_cast<double>(frame - last_), slowest()) : slowest();
    last_ = frame;
    clocked_ = true;
    if (count_ == most_) {
        std::shift_left(arrivals_.begin(), arrivals_.end(), 1);
        --count_;
    }
    arrivals_[count_++] = frame;
    latest_ = static_cast<double>(frame);
    if (count_ < least_) {
        return;
    }

    if (count_ >= least_ + recent_) {
        // The latest clocks are measured by the line of those before them.
        const std::size_t before = count_ - recent_;
        const Line line = fit(before);
        if (before >= 3) {
            jitter_ = std::max(jitter_ * jitter_kept, unevenness(before - 2));
        }
        if (changed(line, before)) {
            // Clocks that come in bursts look like a change now and then. The
            // step counts as jitter, so that the next one does not.
            jitter_ = std::max({jitter_, unevenness(before - 1), unevenness(before)});
            std::shift_left(arrivals_.begin(), arrivals_.begin() + static_cast<std::ptrdiff_t>(count_),
                            static_cast<std::ptrdiff_t>(before));
            count_ = recent_;
        }
    }
    // They do not count for the tempo yet, unless there are too few others: a
    // change would first be taken for a small one.
    const std::size_t points = count_ >= 2 * least_ + recent_ ? count_ - recent_ : count_;
    const Line line = fit(points);
    latest_ = static_cast<double>(arrivals_[0]) + line.middle
              + (static_cast<double>(count_ - 1) - line.centre) * line.period;
    const double deviation = std::max(jitter_ / 2.0, rounding);
    const double error = deviation / std::sqrt(line.squares);
    if (line.period > 0.0
        && (std::abs(line.period - period_) > sure * error || error < better * error_)) {
        period_ = line.period;
        error_ = error;
        tempo_ = Tempo::from_bpm(60.0 * sample_rate_ / (clocks_per_quarter_ * period_));
    }
}

double ClockTempo::slowest() const noexcept EVENFLOW_REALTIME
{
    constexpr double bpm = Tempo::min_hundredths_of_bpm / 100.0;
    return 60.0 * sample_rate_ / (bpm * clocks_per_quarter_);
}

double ClockTempo::patience() const noexcept EVENFLOW_REALTIME
{
    // Also the last of them, or a clock that got much slower would never be one again.
    return std::max({sample_rate_, 2.0 * period_, 1.5 * gap_});
}

double ClockTempo::unevenness(std::size_t n) const noexcept EVENFLOW_REALTIME
{
    return std::abs(arrival(n) - (arrival(n - 1) + arrival(n + 1)) / 2.0);
}

ClockTempo::Line ClockTempo::fit(std::size_t points) const noexcept EVENFLOW_REALTIME
{
    const auto n = static_cast<double>(points);
    Line line{.centre = (n - 1.0) / 2.0, .squares = n * (n * n - 1.0) / 12.0};
    for (std::size_t k = 0; k < points; ++k) {
        line.middle += arrival(k) / n;
        line.period += (static_cast<double>(k) - line.centre) * arrival(k) / line.squares;
    }
    return line;
}

bool ClockTempo::changed(const Line& line, std::size_t points) const noexcept EVENFLOW_REALTIME
{
    const double allowed = std::max(tolerance_seconds * sample_rate_, beyond_jitter * jitter_);
    int side = 0;
    for (std::size_t k = points; k < count_; ++k) {
        const double along = static_cast<double>(k) - line.centre;
        const double off = arrival(k) - (line.middle + along * line.period);
        // The line itself is the less sure the fewer clocks made it and the
        // further it is drawn out.
        const double unsure =
            1.0 / static_cast<double>(points) + along * along / line.squares;
        if (std::abs(off) <= allowed * std::sqrt(1.0 + 9.0 * unsure)) {
            return false;
        }
        const int now = off > 0.0 ? 1 : -1;
        if (side != 0 && now != side) {
            return false;
        }
        side = now;
    }
    return true;
}

} // namespace evenflow::engine
