// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/level_meter.hpp>

#include <cmath>

namespace evenflow::engine {

std::size_t LevelMeter::slot_frames_for(double sample_rate) noexcept
{
    const double frames = std::round(sample_rate * slot_seconds);
    return frames < 1.0 ? 1 : static_cast<std::size_t>(frames);
}

void LevelMeter::add_silence(std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    while (frames > 0) {
        // Silence adds nothing to a slot's sum, so only the position moves.
        const std::size_t room = slot_frames_ > filled_ ? slot_frames_ - filled_ : 1;
        if (frames < room) {
            filled_ += frames;
            return;
        }
        frames -= room;
        next_slot();
    }
}

LevelReading LevelMeter::take() noexcept EVENFLOW_REALTIME
{
    double left = 0.0;
    double right = 0.0;
    for (std::size_t slot = 0; slot < window_slots; ++slot) {
        left += sum_left_[slot];
        right += sum_right_[slot];
    }
    // The finished slots and the part of the current one filled so far.
    const double frames = static_cast<double>((window_slots - 1) * slot_frames_ + filled_);
    const LevelReading reading{.peak_left = peak_left_,
                               .peak_right = peak_right_,
                               .rms_left = std::sqrt(left / frames),
                               .rms_right = std::sqrt(right / frames)};
    peak_left_ = 0.0;
    peak_right_ = 0.0;
    return reading;
}

void PublishedLevel::publish(const LevelReading& reading) noexcept EVENFLOW_REALTIME
{
    raise(peak_left_, reading.peak_left);
    raise(peak_right_, reading.peak_right);
    rms_left_.store(reading.rms_left, std::memory_order_relaxed);
    rms_right_.store(reading.rms_right, std::memory_order_relaxed);
}

LevelReading PublishedLevel::read() noexcept
{
    return {.peak_left = peak_left_.exchange(0.0, std::memory_order_relaxed),
            .peak_right = peak_right_.exchange(0.0, std::memory_order_relaxed),
            .rms_left = rms_left_.load(std::memory_order_relaxed),
            .rms_right = rms_right_.load(std::memory_order_relaxed)};
}

PublishedLevel& PublishedLevel::operator=(PublishedLevel&& previous) noexcept EVENFLOW_REALTIME
{
    publish({.peak_left = previous.peak_left_.exchange(0.0, std::memory_order_relaxed),
             .peak_right = previous.peak_right_.exchange(0.0, std::memory_order_relaxed),
             .rms_left = previous.rms_left_.load(std::memory_order_relaxed),
             .rms_right = previous.rms_right_.load(std::memory_order_relaxed)});
    return *this;
}

} // namespace evenflow::engine
