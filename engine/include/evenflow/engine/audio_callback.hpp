// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/midi_buffer.hpp>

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
    // How many MIDI output ports the device has: AudioBlock::midi_outputs
    // holds one buffer for each.
    std::uint32_t midi_output_ports = 0;
    // How many MIDI input ports the device has: AudioBlock::midi_inputs holds
    // one buffer for each.
    std::uint32_t midi_input_ports = 0;
    // Whether blocks come at a pace of their own and are heard as they come, as
    // with a sound card: what renders them then asks the system to go ahead of
    // everything else on the machine (RT-3). Not so for a render to a file.
    bool realtime = false;
    // The blocks are no device's, which come in time: sound that is played from the disk is
    // waited for, so that none is missing (DSK-8).
    bool waits_for_disk = false;
};

// One block of audio as a device hands it to AudioCallback::process(). It owns
// nothing and is valid only during that call. There are
// AudioFormat::input_channels inputs and AudioFormat::output_channels outputs,
// each `frames` samples long, and `frames` is at most
// AudioFormat::max_block_frames. Samples are 32-bit float (SIG-1).
//
// `midi_outputs` holds one buffer for each of AudioFormat::midi_output_ports
// MIDI output ports (none, for a device without any). The callback clears each
// and fills it with the events that leave in this block, each with its frame in
// the block; the device sends them when the block is done (SYNC-6).
//
// `midi_inputs` holds one buffer for each of AudioFormat::midi_input_ports MIDI
// input ports, filled by the device before the call. A message is in the block
// that runs one buffer after it arrived, on the frame one buffer after the one
// it arrived on, so that however the blocks fall it is played a fixed time
// after it arrived (SYNC-6).
struct AudioBlock {
    std::span<const float* const> inputs;
    std::span<float* const> outputs;
    std::uint32_t frames = 0;
    std::span<MidiBuffer* const> midi_outputs{};
    std::span<const MidiBuffer* const> midi_inputs{};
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
    // The engine's is marked with EVENFLOW_REALTIME; this is not, as the callbacks of tests
    // may do as they like.
    virtual void process(const AudioBlock& block) noexcept = 0;

    // Called off the audio thread once the last process() call has returned.
    virtual void release() noexcept = 0;
};

} // namespace evenflow::engine
