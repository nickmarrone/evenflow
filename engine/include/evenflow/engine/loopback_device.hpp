// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/midi_buffer.hpp>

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
// A real device tells how late its inputs and outputs are, and is a little later than
// it tells. This one does so with what Latency says (TEST-18): the loopback is late by
// all three together.
//
// MIDI: the device has AudioFormat::midi_output_ports MIDI output ports and
// records what the callback sends each, with the device frame it leaves on
// (the frame of the block it was written in, plus its frame in the block), so a
// test can check notes sample by sample without a server. MIDI is not delayed
// by the audio's latency: it is recorded where it is written. It also has
// AudioFormat::midi_input_ports MIDI input ports, which bring what the test
// sends with send_midi().
//
// The device allocates everything in the constructor, so step() does not.
class LoopbackDevice {
public:
    // A MIDI message a port received: its device frame, counted from the first
    // frame run since start().
    struct MidiRecord {
        std::uint64_t frame = 0;
        MidiMessage message;
    };
    // How many messages each port keeps; later ones are counted and dropped.
    static constexpr std::size_t max_recorded_midi = 1U << 16;

    // Passing latency_frames below format.max_block_frames (including the
    // default of 0) uses max_block_frames. A format with max_block_frames of 0
    // is treated as 1.
    LoopbackDevice(AudioCallback& callback, const AudioFormat& format,
                   std::uint32_t latency_frames = 0);
    // What the device tells of its latency, and what it hides, in frames. If that is less
    // than one block in all, the rest of the block is hidden too.
    struct Latency {
        std::uint32_t input = 0;
        std::uint32_t output = 0;
        std::uint32_t hidden = 0;
    };
    LoopbackDevice(AudioCallback& callback, const AudioFormat& format, const Latency& latency);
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

    // What it tells of it: 0 unless it was given a Latency.
    [[nodiscard]] std::uint32_t input_latency_frames() const noexcept { return told_.input; }
    [[nodiscard]] std::uint32_t output_latency_frames() const noexcept { return told_.output; }

    // `message` arrives on MIDI input port `port` at device frame `frame`,
    // counted as frames_run(), which must not have run yet. The callback gets
    // it one buffer (format.max_block_frames) later, as AudioBlock::midi_inputs
    // says. Messages of the same frame arrive in the order sent. Before start(),
    // the frames are those the device will run; stop() forgets the messages not
    // delivered yet. Does nothing for a port the device does not have.
    void send_midi(std::uint32_t port, std::uint64_t frame, MidiMessage message);

    // What MIDI output port `port` has received since start() or the last
    // clear_midi_events(), in time order. A port the device does not have has
    // received nothing.
    [[nodiscard]] const std::vector<MidiRecord>& midi_events(std::uint32_t port) const noexcept;
    // Forgets what the ports have received.
    void clear_midi_events() noexcept;

private:
    AudioCallback& callback_;
    AudioFormat format_;
    std::uint32_t latency_frames_;
    Latency told_{};
    bool started_ = false;
    std::uint64_t frames_run_ = 0;

    // One delay line per looped channel (min of inputs and outputs), each
    // latency_frames_ long and indexed by device frame modulo that length.
    std::vector<std::vector<float>> delay_;
    std::vector<std::vector<float>> input_storage_;
    std::vector<std::vector<float>> output_storage_;
    std::vector<const float*> inputs_;
    std::vector<float*> outputs_;
    std::vector<MidiBuffer> midi_buffers_;
    std::vector<MidiBuffer*> midi_pointers_;
    std::vector<std::vector<MidiRecord>> midi_records_;
    std::vector<MidiBuffer> midi_input_buffers_;
    std::vector<const MidiBuffer*> midi_input_pointers_;
    // By port: what has arrived and is not delivered yet, in time order, each
    // with the device frame it is delivered on.
    std::vector<std::vector<MidiRecord>> midi_arriving_;
};

} // namespace evenflow::engine
