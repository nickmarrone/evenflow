// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What came in on an armed Audio Track lately (REC-38): a store in memory that goes round.

#include <evenflow/engine/realtime.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace evenflow::engine {

class SoundMemory {
public:
    // Reaches back so many seconds, at least one.
    SoundMemory(std::uint32_t channels, std::uint32_t sample_rate, double seconds);

    [[nodiscard]] std::uint32_t channels() const noexcept { return channels_; }
    [[nodiscard]] std::uint32_t sample_rate() const noexcept { return sample_rate_; }
    // What it takes once it is full.
    [[nodiscard]] static constexpr std::size_t bytes(std::uint32_t channels,
                                                     std::uint32_t sample_rate,
                                                     double seconds) noexcept
    {
        return static_cast<std::size_t>(seconds * sample_rate) * channels * sizeof(float);
    }

    // ---- UI thread -----------------------------------------------------------------
    // It grows as it fills. Call regularly, at least every ten seconds: what comes in where
    // there is no room yet is silent.
    void make_room();

    // ---- Any thread ----------------------------------------------------------------
    // The device's frame on which it begins; none before anything came in.
    [[nodiscard]] std::optional<std::uint64_t> from_frame() const noexcept;
    // How many frames came in since, and the first of them that is still there.
    [[nodiscard]] std::uint64_t frames() const noexcept
    {
        return frames_.load(std::memory_order_acquire);
    }
    [[nodiscard]] std::uint64_t oldest() const noexcept
    {
        const std::uint64_t all = frames();
        return all > reach_ ? all - reach_ : 0;
    }
    // Nothing more comes.
    [[nodiscard]] bool ended() const noexcept { return ended_.load(std::memory_order_acquire); }
    // So many frames from that one on, of each channel; none if they are not all there, or
    // were written over meanwhile. The caller has some seconds from the moment that they are
    // the oldest.
    [[nodiscard]] std::optional<std::vector<std::vector<float>>> read(std::uint64_t from,
                                                                      std::size_t frames) const;

    // ---- Audio thread --------------------------------------------------------------
    // Null is silence. The first comes in on that frame of the device.
    void write(const float* left, const float* right, std::size_t frames,
               std::uint64_t device_frame) noexcept EVENFLOW_REALTIME;
    void end() noexcept EVENFLOW_REALTIME { ended_.store(true, std::memory_order_release); }

private:
    static constexpr std::uint64_t seconds_in_part = 10;
    static constexpr std::size_t parts_ahead = 3;

    std::uint32_t channels_;
    std::uint32_t sample_rate_;
    std::uint64_t reach_;     // in frames
    std::size_t part_frames_;
    std::vector<std::unique_ptr<float[]>> parts_; // the frames of each, interleaved
    std::atomic<std::size_t> ready_{0};           // of them
    std::atomic<std::uint64_t> frames_{0};
    std::atomic<std::uint64_t> from_{0};
    std::atomic<bool> ended_{false};
};

} // namespace evenflow::engine
