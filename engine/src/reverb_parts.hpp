// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The pieces the reverbs are built of (RVB-1..7): a delay ring that is cheap to
// forget, a Schroeder allpass, a first-order shelf, and the gain a line needs for
// a decay time. Audio thread, but for allocate().

#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <complex>
#include <cstddef>
#include <numbers>
#include <vector>

namespace evenflow::engine::reverb {

// A ring of samples, read by how long ago they were written. Frames written
// before the last forget() read as silence, so forgetting costs nothing.
class Ring {
public:
    // UI thread: room for `frames` frames of history at least.
    void allocate(std::size_t frames)
    {
        const std::size_t size = std::bit_ceil(std::max<std::size_t>(frames + 4, 16));
        data_.assign(size, 0.0);
        mask_ = size - 1;
        position_ = 0;
        known_ = 0;
    }
    [[nodiscard]] std::size_t capacity() const noexcept { return data_.size() - 4; }

    void write(double value) noexcept EVENFLOW_REALTIME
    {
        data_[position_] = value;
        position_ = (position_ + 1) & mask_;
        known_ = std::min(known_ + 1, data_.size());
    }
    // What was written `age` writes before the last one: 0 is the last.
    [[nodiscard]] double at(std::size_t age) const noexcept EVENFLOW_REALTIME
    {
        if (age >= known_) {
            return 0.0;
        }
        return data_[(position_ + mask_ - age) & mask_];
    }
    // The same between two writes, linearly; whole ages read exactly.
    [[nodiscard]] double read(double age) const noexcept EVENFLOW_REALTIME
    {
        const double floor = std::floor(age);
        const auto whole = static_cast<std::size_t>(floor);
        const double part = age - floor;
        if (part == 0.0) {
            return at(whole);
        }
        return at(whole) + part * (at(whole + 1) - at(whole));
    }
    // The same by a cubic Hermite curve through four writes, which loses far
    // less of the highs than a straight line: for lengths that wobble, read on
    // every pass.
    [[nodiscard]] double read_smooth(double age) const noexcept EVENFLOW_REALTIME
    {
        const auto whole = static_cast<std::size_t>(age); // never negative
        const double t = age - static_cast<double>(whole);
        if (t == 0.0) {
            return at(whole);
        }
        double before = 0.0;
        double a = 0.0;
        double b = 0.0;
        double after = 0.0;
        if (whole > 0 && whole + 2 < known_) {
            const std::size_t place = position_ + mask_ - whole;
            before = data_[(place + 1) & mask_];
            a = data_[place & mask_];
            b = data_[(place - 1) & mask_];
            after = data_[(place - 2) & mask_];
        } else {
            before = whole == 0 ? at(0) : at(whole - 1);
            a = at(whole);
            b = at(whole + 1);
            after = at(whole + 2);
        }
        const double c1 = 0.5 * (b - before);
        const double c2 = before - 2.5 * a + 2.0 * b - 0.5 * after;
        const double c3 = 0.5 * (after - before) + 1.5 * (a - b);
        return ((c3 * t + c2) * t + c1) * t + a;
    }
    void forget() noexcept EVENFLOW_REALTIME { known_ = 0; }

private:
    std::vector<double> data_;
    std::size_t mask_ = 0;
    std::size_t position_ = 0;
    std::size_t known_ = 0;
};

// A Schroeder allpass of a delay of `length` frames, one or more (Schroeder, 1962):
// v[n] = x[n] + g v[n-M], y[n] = v[n-M] - g v[n]. Its gain is 1 at every
// frequency, so it spreads a sound in time and loses none of it.
class Allpass {
public:
    void allocate(std::size_t longest) { ring_.allocate(longest); }
    [[nodiscard]] double process(double input, double length, double gain) noexcept
        EVENFLOW_REALTIME
    {
        const double delayed = ring_.read_smooth(std::max(length, 1.0) - 1.0);
        const double v = input + gain * delayed;
        ring_.write(v);
        return delayed - gain * v;
    }
    // What its delay holds `age` frames back, for a tap.
    [[nodiscard]] double tap(double age) const noexcept EVENFLOW_REALTIME
    {
        return ring_.read(age);
    }
    void forget() noexcept EVENFLOW_REALTIME { ring_.forget(); }

private:
    Ring ring_;
};

// A first-order shelf by the bilinear transform, prewarped at its corner: a low
// shelf has gain `gain` at 0 Hz and 1 high up, a high shelf the other way round.
struct Shelf {
    double b0 = 1.0;
    double b1 = 0.0;
    double a1 = 0.0;
    double state = 0.0;

    // `k` is tan(pi * corner / rate), where the shelf is halfway, in decibels,
    // between its two gains: the geometric middle of its pole and its zero.
    void set_low(double gain, double k) noexcept EVENFLOW_REALTIME
    {
        k /= std::sqrt(gain);
        const double a0 = 1.0 + k;
        b0 = (1.0 + gain * k) / a0;
        b1 = (gain * k - 1.0) / a0;
        a1 = (k - 1.0) / a0;
    }
    void set_high(double gain, double k) noexcept EVENFLOW_REALTIME
    {
        k *= std::sqrt(gain);
        const double a0 = 1.0 + k;
        b0 = (gain + k) / a0;
        b1 = (k - gain) / a0;
        a1 = (k - 1.0) / a0;
    }
    [[nodiscard]] double process(double input) noexcept EVENFLOW_REALTIME
    {
        const double output = b0 * input + state;
        state = b1 * input - a1 * output;
        return output;
    }
    // Its gain at `omega` radians a frame.
    [[nodiscard]] double gain_at(double omega) const noexcept EVENFLOW_REALTIME
    {
        const std::complex<double> z = std::polar(1.0, -omega);
        return std::abs((b0 + b1 * z) / (1.0 + a1 * z));
    }
};

// The gain a pass of `frames` frames needs to fall by 60 dB in `seconds`.
[[nodiscard]] inline double decay_gain(double frames, double seconds, double rate) noexcept
    EVENFLOW_REALTIME
{
    return std::pow(10.0, -3.0 * frames / (rate * seconds));
}

// How a tank decays (RVB-1, RVB-3, RVB-6), as the reverb's settings have it.
struct Decay {
    double seconds = 2.0;    // at 1 kHz
    double low_ratio = 1.0;  // how many times as fast below `low_corner`
    double low_corner = 200.0;
    double high_ratio = 2.0; // how many times as fast above `high_corner`
    double high_corner = 5000.0;
    // From 0 to 1, how far it is frozen: at 1 nothing decays.
    double frozen = 0.0;

    [[nodiscard]] bool operator==(const Decay&) const = default;
};

// The gains of a pass of `frames` frames through a line: a shelf each for the
// lows and the highs, and the gain between them, chosen so that the three
// together fall exactly as fast as Decay says at 1 kHz (Jot & Chaigne, 1991).
struct LineDecay {
    Shelf low;
    Shelf high;
    double gain = 1.0;

    void set(const Decay& decay, double frames, double rate, double low_k, double high_k) noexcept
        EVENFLOW_REALTIME
    {
        const double pass = frames * (1.0 - decay.frozen);
        const double mid = decay_gain(pass, decay.seconds, rate);
        low.set_low(decay_gain(pass, decay.seconds / decay.low_ratio, rate) / mid, low_k);
        high.set_high(decay_gain(pass, decay.seconds / decay.high_ratio, rate) / mid, high_k);
        const double at_1k = 2.0 * std::numbers::pi * 1000.0 / rate;
        gain = mid / (low.gain_at(at_1k) * high.gain_at(at_1k));
    }
};

} // namespace evenflow::engine::reverb
