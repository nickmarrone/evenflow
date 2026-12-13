// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Level measurement for the meters (MIX-5): the peak and RMS of a stereo
// signal, taken on the audio thread without allocating, and handed to the UI
// thread through atomics. The signal is measured in 64 bits and is never
// limited, so a level above 0 dBFS reads as what it is (SIG-2).
//
// What is measured (proposed; the spec leaves these open):
//  - Peak is the largest absolute sample value of each channel (not an
//    inter-sample or true peak). The audio thread keeps the largest value
//    seen since the UI last read it, so no peak is missed however slowly the
//    UI polls. Peak hold and decay are display ballistics and belong to the
//    UI (MeterModel in the app).
//  - RMS is the root mean square of each channel over a rectangular window of
//    about 300 ms (window_slots slots of slot_seconds each). Before the window
//    has been filled, the signal before the start counts as silence.
// A reading is linear: 1.0 is 0 dBFS.

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>

namespace evenflow::engine {

// One reading of a meter, per channel.
struct LevelReading {
    double peak_left = 0.0; // the largest since the previous reading
    double peak_right = 0.0;
    double rms_left = 0.0; // over the window ending now
    double rms_right = 0.0;
    friend bool operator==(const LevelReading&, const LevelReading&) = default;
};

// A linear level in decibels (20 * log10): 1.0 is 0 dB, 0 is -infinity.
[[nodiscard]] inline double level_to_db(double level) noexcept
{
    return level <= 0.0 ? -std::numeric_limits<double>::infinity() : 20.0 * std::log10(level);
}

// Measures a stereo signal frame by frame. Audio thread only; trivially
// copyable, so a newer render graph carries it over from the one it replaces.
//
// The RMS window is made of slots of a fixed number of frames
// (slot_frames_for()), set with configure().
class LevelMeter {
public:
    static constexpr std::size_t window_slots = 30;
    static constexpr double slot_seconds = 0.010; // window: 300 ms

    // The slot length in frames at `sample_rate`, at least 1.
    [[nodiscard]] static std::size_t slot_frames_for(double sample_rate) noexcept;

    // Sets the slot length. A meter configured with another length starts
    // again from silence; with the same one, nothing changes. Call it before
    // measuring, at least once, and with each block if the rate may change.
    void configure(std::size_t slot_frames) noexcept EVENFLOW_REALTIME
    {
        if (slot_frames != slot_frames_) {
            *this = LevelMeter{};
            slot_frames_ = slot_frames;
        }
    }

    // Measures one frame.
    void add(double left, double right) noexcept EVENFLOW_REALTIME { add(&left, &right, 1); }

    // Measures `frames` frames.
    void add(const double* left, const double* right, std::size_t frames) noexcept
        EVENFLOW_REALTIME
    {
        add_each(
            frames, [left](std::size_t n) noexcept EVENFLOW_REALTIME { return left[n]; },
            [right](std::size_t n) noexcept EVENFLOW_REALTIME { return right[n]; });
    }

    // Measures `frames` frames, of which frame n is left(n) and right(n).
    template <typename Left, typename Right>
    void add_each(std::size_t frames, Left left, Right right) noexcept EVENFLOW_REALTIME
    {
        for (std::size_t n = 0; n < frames;) {
            const std::size_t room = slot_frames_ > filled_ ? slot_frames_ - filled_ : 1;
            const std::size_t end = n + (frames - n < room ? frames - n : room);
            filled_ += end - n;
            // Here rather than in the meter, so that they stay in registers.
            double peak_left = peak_left_;
            double peak_right = peak_right_;
            double sum_left = sum_left_[slot_];
            double sum_right = sum_right_[slot_];
            for (; n < end; ++n) {
                const double left_now = left(n);
                const double right_now = right(n);
                const double left_magnitude = std::fabs(left_now);
                const double right_magnitude = std::fabs(right_now);
                peak_left = left_magnitude > peak_left ? left_magnitude : peak_left;
                peak_right = right_magnitude > peak_right ? right_magnitude : peak_right;
                sum_left += left_now * left_now;
                sum_right += right_now * right_now;
            }
            peak_left_ = peak_left;
            peak_right_ = peak_right;
            sum_left_[slot_] = sum_left;
            sum_right_[slot_] = sum_right;
            if (filled_ >= slot_frames_) {
                next_slot();
            }
        }
    }

    // Measures `frames` frames of silence, cheaply.
    void add_silence(std::size_t frames) noexcept EVENFLOW_REALTIME;

    // The RMS now, and the peaks since the last call; the peaks start again.
    [[nodiscard]] LevelReading take() noexcept EVENFLOW_REALTIME;

private:
    void next_slot() noexcept EVENFLOW_REALTIME
    {
        slot_ = slot_ + 1 == window_slots ? 0 : slot_ + 1;
        sum_left_[slot_] = 0.0;
        sum_right_[slot_] = 0.0;
        filled_ = 0;
    }

    std::array<double, window_slots> sum_left_{}; // sum of squares in each slot
    std::array<double, window_slots> sum_right_{};
    std::size_t slot_frames_ = 1;
    std::size_t slot_ = 0;   // the slot being filled
    std::size_t filled_ = 0; // frames in it so far
    double peak_left_ = 0.0;
    double peak_right_ = 0.0;
};

// A meter's reading on its way from the audio thread to the UI thread. The
// audio thread publishes after each block; one UI thread reads, whenever it
// likes. Each field is its own atomic, so left and right may be from
// neighbouring blocks, which a meter does not show.
class PublishedLevel {
public:
    // Audio thread: raises the peaks to `reading`'s if they are higher and
    // replaces the RMS.
    void publish(const LevelReading& reading) noexcept EVENFLOW_REALTIME;
    // UI thread: the peaks since the last read (they start again) and the
    // latest RMS. Only one thread may read.
    [[nodiscard]] LevelReading read() noexcept;
    PublishedLevel() = default;
    // Audio thread: takes over what `previous` holds, when a graph replaces
    // another. Its peaks start again, so that the UI sees each once.
    PublishedLevel& operator=(PublishedLevel&& previous) noexcept EVENFLOW_REALTIME;

private:
    static void raise(std::atomic<double>& peak, double value) noexcept EVENFLOW_REALTIME
    {
        // Only the audio thread raises; the UI thread only resets to 0, so a
        // reset between the load and the store loses nothing but the old peak.
        if (value > peak.load(std::memory_order_relaxed)) {
            peak.store(value, std::memory_order_relaxed);
        }
    }

    std::atomic<double> peak_left_{0.0};
    std::atomic<double> peak_right_{0.0};
    std::atomic<double> rms_left_{0.0};
    std::atomic<double> rms_right_{0.0};
    static_assert(std::atomic<double>::is_always_lock_free);
};

} // namespace evenflow::engine
