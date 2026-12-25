// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// An engine that plays on the device in place of another, while what it puts out on channels of
// its own is kept for the files of an export (EXP-18).

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/spsc_queue.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace evenflow::engine {

class LiveCapture final : public AudioCallback {
public:
    // `plays` has been prepared for `format`, whose last `kept` output channels the device does
    // not have. `room`: so many frames can wait to be read. `of_device` is told of the buffers
    // that the device missed.
    LiveCapture(Engine& plays, const PerformanceMonitor& of_device, const AudioFormat& format,
                std::uint32_t kept, std::size_t room);

    // ---- The device's thread -------------------------------------------------
    void prepare(const AudioFormat& /*format*/) override {} // the engine is
    void process(const AudioBlock& block) noexcept EVENFLOW_REALTIME override;
    void release() noexcept override {}

    // ---- Another one ---------------------------------------------------------
    // Appends to each of `into`, one for each output channel of the format: silence for those of
    // the device. How many frames there were, at most `most`.
    std::size_t read(std::vector<std::vector<float>>& into, std::size_t most);
    // Whether there was no more room, so that sound is missing.
    [[nodiscard]] bool overflowed() const noexcept
    {
        return overflowed_.load(std::memory_order_acquire);
    }
    // How many frames were played.
    [[nodiscard]] std::uint64_t played() const noexcept
    {
        return written_.load(std::memory_order_acquire);
    }
    // The frame that a block began at which was late, or before which one was missed.
    [[nodiscard]] std::optional<std::uint64_t> take_dropout() noexcept { return dropouts_.try_pop(); }

private:
    Engine& engine_;
    const PerformanceMonitor& of_device_;
    std::size_t device_channels_;
    std::size_t room_;
    std::vector<std::vector<float>> scratch_; // a block of each kept channel
    std::vector<std::vector<float>> ring_;
    std::vector<float*> outputs_;
    std::atomic<std::uint64_t> written_{0};
    std::atomic<std::uint64_t> read_{0};
    std::atomic<bool> overflowed_{false};
    // The device's thread, once it plays.
    bool begun_ = false;
    std::uint64_t seen_late_ = 0;
    std::uint64_t seen_missed_ = 0;
    SpscQueue<std::uint64_t, 1024> dropouts_;
};

} // namespace evenflow::engine
