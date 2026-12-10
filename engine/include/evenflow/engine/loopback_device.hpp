// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_callback.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace evenflow::engine {

// A fake audio device that feeds its outputs back to its inputs inside the
// process, so tests can measure what the engine sends with sample accuracy
// (TEST-2). It has no clock and no thread: the test calls step() and the
// callback runs on that thread, one block after another.
//
// Loopback latency: the input sample at device frame t is the output sample the
// callback wrote at device frame t - latency_frames, on the same channel
// number. Frames before the first output (t < latency_frames) read as 0. Input
// channels with no matching output channel are silent; output channels with no
// input channel are dropped.
//
// A callback sees its inputs before it writes its outputs, so the latency can
// not be shorter than one block: latency_frames is at least
// AudioFormat::max_block_frames. With the default (exactly that), what a block
// writes appears at the inputs of the next block of the same length.
//
// The device allocates everything in the constructor, so step() does not.
class LoopbackDevice {
public:
    // Passing latency_frames below format.max_block_frames (including the
    // default of 0) uses max_block_frames. A format with max_block_frames of 0
    // is treated as 1.
    LoopbackDevice(AudioCallback& callback, const AudioFormat& format,
                   std::uint32_t latency_frames = 0);
    LoopbackDevice(const LoopbackDevice&) = delete;
    LoopbackDevice& operator=(const LoopbackDevice&) = delete;
    ~LoopbackDevice();

    // Calls callback.prepare(format) and clears the loopback to silence.
    // Does nothing if already started.
    void start();

    // Runs `frames` frames through the callback, in blocks of at most
    // format.max_block_frames, starting the device first if needed. Output
    // samples are set to NaN before each block so samples the callback fails to
    // write show up in the loopback.
    // TODO(#88): mark with EVENFLOW_REALTIME once realtime.hpp is on main.
    void step(std::size_t frames) noexcept;

    // Calls callback.release(). Does nothing if not started. The destructor
    // stops the device too.
    void stop() noexcept;

    [[nodiscard]] bool started() const noexcept { return started_; }
    // Device frames run since start().
    [[nodiscard]] std::uint64_t frames_run() const noexcept { return frames_run_; }
    // The loopback latency in effect (never below max_block_frames).
    [[nodiscard]] std::uint32_t latency_frames() const noexcept { return latency_frames_; }

private:
    AudioCallback& callback_;
    AudioFormat format_;
    std::uint32_t latency_frames_;
    bool started_ = false;
    std::uint64_t frames_run_ = 0;

    // One delay line per looped channel (min of inputs and outputs), each
    // latency_frames_ long and indexed by device frame modulo that length.
    std::vector<std::vector<float>> delay_;
    std::vector<std::vector<float>> input_storage_;
    std::vector<std::vector<float>> output_storage_;
    std::vector<const float*> inputs_;
    std::vector<float*> outputs_;
};

} // namespace evenflow::engine
