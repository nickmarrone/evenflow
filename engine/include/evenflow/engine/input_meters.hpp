// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The level of each input channel of the audio device as it comes in, before any track
// (IO-8), and whether the interface cut off its peaks: no fader brings those back.

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

namespace evenflow::engine {

class InputMeters {
public:
    // Channels beyond these are not metered.
    static constexpr std::size_t max_channels = 128;
    // So many samples in a row at full scale are a peak that was cut off.
    static constexpr std::uint32_t clip_samples = 3;
    // The largest value of a 16-bit converter is a little below 1.
    static constexpr float full_scale = 0.9999f;
    // Over about so many samples it is worked out what is steady.
    static constexpr double steady_samples = 1024.0;

    // Audio thread, once for each block of the device.
    void measure(std::span<const float* const> channels, std::size_t frames) noexcept
        EVENFLOW_REALTIME;

    // Who shows the levels: each has the peaks since its own last reading.
    enum class Reader : std::uint8_t { tracks, settings };
    static constexpr std::size_t readers = 2;

    // One UI thread. The largest absolute sample since the reader's last call, linear:
    // one that shows one input in several places reads it once for all of them.
    [[nodiscard]] double take_peak(std::uint32_t channel, Reader reader = Reader::tracks) noexcept;
    // The voltage that stands there, as a part of full scale: what comes in without what in it
    // moves fast.
    [[nodiscard]] double steady(std::uint32_t channel) const noexcept
    {
        return channel < max_channels ? channels_[channel].steady.load(std::memory_order_relaxed)
                                      : 0.0;
    }
    // Whether it has clipped since the user last cleared that.
    [[nodiscard]] bool clipped(std::uint32_t channel) const noexcept;
    void clear_clip(std::uint32_t channel) noexcept;

private:
    struct Channel {
        std::array<std::atomic<float>, readers> peaks{};
        std::atomic<bool> clipped{false};
        std::atomic<double> steady{0.0};
        std::uint32_t run = 0; // samples at full scale up to now; the audio thread's
    };
    std::array<Channel, max_channels> channels_{};
};

} // namespace evenflow::engine
