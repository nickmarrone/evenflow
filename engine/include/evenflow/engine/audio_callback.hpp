// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <span>

namespace evenflow::engine {

// The shape of the audio stream a device runs. It stays fixed from
// AudioCallback::prepare() until AudioCallback::release().
struct AudioFormat {
    double sample_rate = 48000.0;
    // No block handed to AudioCallback::process() is longer than this.
    std::uint32_t max_block_frames = 512;
    std::uint32_t input_channels = 0;
    std::uint32_t output_channels = 2;
};

// One block of audio as a device hands it to AudioCallback::process(). It owns
// nothing and is valid only during that call. There are
// AudioFormat::input_channels inputs and AudioFormat::output_channels outputs,
// each `frames` samples long, and `frames` is at most
// AudioFormat::max_block_frames. Samples are 32-bit float (SIG-1).
struct AudioBlock {
    std::span<const float* const> inputs;
    std::span<float* const> outputs;
    std::uint32_t frames = 0;
};

// What an audio device drives: the seam between the engine and whatever moves
// samples in and out of the computer (the JACK client, the offline renderer,
// later the loopback test device). Nothing on this side knows about JUCE
// (ADR 0004).
//
// A device calls prepare() once, then process() for every block, then
// release(). It may prepare again after release(), with another format.
class AudioCallback {
public:
    AudioCallback() = default;
    AudioCallback(const AudioCallback&) = delete;
    AudioCallback& operator=(const AudioCallback&) = delete;
    AudioCallback(AudioCallback&&) = delete;
    AudioCallback& operator=(AudioCallback&&) = delete;
    virtual ~AudioCallback() = default;

    // Called off the audio thread before the first block. May allocate.
    virtual void prepare(const AudioFormat& format) = 0;

    // Called on the audio thread for each block. Writes every sample of every
    // output channel. Never allocates, frees, locks, waits or does I/O (RT-1).
    // TODO(#88): mark with EVENFLOW_REALTIME from <evenflow/engine/realtime.hpp>
    // once that header is on main.
    virtual void process(const AudioBlock& block) noexcept = 0;

    // Called off the audio thread once the last process() call has returned.
    virtual void release() noexcept = 0;
};

} // namespace evenflow::engine
