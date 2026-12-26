// SPDX-License-Identifier: AGPL-3.0-or-later

// The timing offset of each MIDI port (SYNC-3) through the engine: what it does
// to the notes and the clock of its port, and what it leaves alone.

#include "output_tap.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::ClockDevice;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::LoopbackDevice;
using evenflow::engine::MidiInputSource;
using evenflow::engine::MidiMessage;
using evenflow::engine::InputMonitor;
using evenflow::engine::MidiNote;
using evenflow::engine::MidiOutputTarget;
using evenflow::engine::Project;
using evenflow::engine::ticks_per_quarter_note;
using evenflow::engine::TrackId;
using evenflow::test::Tap;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;
using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;

namespace {

using Frames = std::vector<std::size_t>;

constexpr std::uint32_t block_frames = 64;
constexpr std::size_t pulse_channel = 2;

// Two MIDI Tracks that play the same note, at a quarter note (24 000 frames) for
// a sixteenth (6 000 frames), one to each output port; the first port sends
// clock too. A pulse on a CV output marks each quarter note in the audio.
struct Rig {
    Rig()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        for (const auto& [track, port] : {std::pair{one, "One"}, std::pair{two, "Two"}}) {
            project.set_track_midi_output(track, MidiOutputTarget{.port = port, .channel = 1});
            launches.emplace_back(track, project.create_midi_clip(track, 0).id);
            project.add_midi_note(project.clip_at(track, 0), MidiNote{.pitch = 60,
                                                     .start = ticks_per_quarter_note,
                                                     .length = ticks_per_quarter_note / 4,
                                                     .velocity = 100});
        }
        (void)project.add_device(one, ClockDevice{.output = "Pulse", .pulses_per_quarter = 1});
        set_cv_outputs(engine, {{"Pulse", pulse_channel, 10.0}});
        offsets(0.0, 0.0);
    }
    ~Rig() { device.stop(); }

    void offsets(double first, double second)
    {
        set_midi_outputs(engine, {{"One", true, first}, {"Two", false, second}});
    }
    void launch()
    {
        device.start();
        engine.update(project);
        for (const auto& [track, clip] : launches) {
            REQUIRE(engine.launch_clip(track, clip));
        }
    }
    // Where a port's notes start and end.
    [[nodiscard]] Frames notes(std::uint32_t port) const
    {
        Frames at;
        for (const auto& event : device.midi_events(port)) {
            if (event.message.is_channel_message()) {
                at.push_back(static_cast<std::size_t>(event.frame));
            }
        }
        return at;
    }
    [[nodiscard]] Frames clocks() const
    {
        Frames at;
        for (const auto& event : device.midi_events(0)) {
            if (event.message == MidiMessage::clock()) {
                at.push_back(static_cast<std::size_t>(event.frame));
            }
        }
        return at;
    }
    [[nodiscard]] Frames pulses() const
    {
        Frames at;
        const std::vector<float> out = tap.output(pulse_channel);
        for (std::size_t n = 0; n < out.size(); ++n) {
            if (out[n] != 0.0f && (n == 0 || out[n - 1] == 0.0f)) {
                at.push_back(n);
            }
        }
        return at;
    }

    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId one = project.add_midi_track("One");
    TrackId two = project.add_midi_track("Two");
    std::vector<std::pair<TrackId, ClipId>> launches;
    Engine engine;
    Tap tap{engine};
    LoopbackDevice device{tap, AudioFormat{.sample_rate = 48'000.0,
                                           .max_block_frames = block_frames,
                                           .input_channels = 3,
                                           .output_channels = 3,
                                           .midi_output_ports = 2,
                                           .midi_input_ports = 2}};
};

// A clock every 1 000 frames from `first` on.
Frames every_clock(std::size_t first, std::size_t frames)
{
    Frames at;
    for (std::size_t frame = first; frame < frames; frame += 1000) {
        at.push_back(frame);
    }
    return at;
}

} // namespace

TEST_CASE("An output port's offset delays its clock and its notes", "[engine][SYNC-3]")
{
    Rig rig;
    rig.offsets(10.0, 0.0);
    rig.launch();
    rig.device.step(32'000);
    // 10 ms are 480 frames.
    CHECK(rig.clocks() == every_clock(480, 32'000));
    CHECK(rig.notes(0) == Frames{24'480, 30'480});
    // The other port and the audio stay where they are.
    CHECK(rig.notes(1) == Frames{24'000, 30'000});
    CHECK(rig.pulses() == Frames{0, 24'000});
    CHECK(rig.engine.compensated_latency() == 0);
}

TEST_CASE("A negative offset sends earlier, by making everything else wait",
          "[engine][SYNC-3][LAT-1]")
{
    Rig rig;
    rig.offsets(-10.0, 2.5);
    rig.launch();
    CHECK(rig.engine.compensated_latency() == 480);
    rig.device.step(32'000);
    CHECK(rig.clocks() == every_clock(0, 32'000));
    CHECK(rig.notes(0) == Frames{24'000, 30'000});
    CHECK(rig.notes(1) == Frames{24'600, 30'600});
    CHECK(rig.pulses() == Frames{480, 24'480});
}

TEST_CASE("A negative offset of a port that nothing uses makes nothing wait",
          "[engine][SYNC-3][LAT-1]")
{
    Rig rig;
    rig.offsets(0.0, -10.0);
    rig.launch();
    CHECK(rig.engine.compensated_latency() == 480);
    rig.project.set_track_midi_output(rig.two, std::nullopt);
    rig.engine.update(rig.project);
    CHECK(rig.engine.compensated_latency() == 0);
}

TEST_CASE("An offset changed while playing loses no message", "[engine][SYNC-3][MID-11]")
{
    Rig rig;
    rig.offsets(100.0, 0.0);
    rig.launch();
    rig.device.step(25'600);
    CHECK(rig.notes(0).empty()); // the note is waiting
    rig.offsets(0.0, 0.0);
    rig.device.step(6'400);
    CHECK(rig.notes(0) == Frames{25'600, 30'000});
    CHECK(rig.clocks().size() == 32);
}

TEST_CASE("An input port's offset delays the notes that come in", "[engine][SYNC-3][MID-40]")
{
    // A note cannot be played before it has arrived.
    const auto [offset, late] = GENERATE(std::pair{10.0, std::size_t{480}},
                                         std::pair{0.1, std::size_t{5}},
                                         std::pair{-10.0, std::size_t{0}});
    CAPTURE(offset);
    Rig rig;
    set_midi_inputs(rig.engine, {{.name = "Keys", .offset_ms = offset}, {.name = "Pads"}});
    rig.project.set_track_midi_input(
        rig.one, MidiInputSource{.port = "Keys", .channel = {}, .monitor = InputMonitor::on});
    rig.project.set_track_midi_input(
        rig.two, MidiInputSource{.port = "Pads", .channel = {}, .monitor = InputMonitor::on});
    rig.engine.update(rig.project);
    for (const std::uint32_t port : {0U, 1U}) {
        rig.device.send_midi(port, 1000, MidiMessage::note_on(0, 60, 100));
        rig.device.send_midi(port, 1001, MidiMessage::note_off(0, 60));
    }
    rig.device.step(6'400);
    const std::size_t due = 1000 + block_frames;
    CHECK(rig.notes(0) == Frames{due + late, due + late + 1});
    CHECK(rig.notes(1) == Frames{due, due + 1});
}

TEST_CASE("The engine refuses an offset beyond 100 ms", "[engine][SYNC-3]")
{
    Engine engine;
    for (const double offset : {100.1, -100.1, std::numeric_limits<double>::quiet_NaN()}) {
        CHECK_THROWS_AS(set_midi_outputs(engine, {{"One", false, offset}}), std::invalid_argument);
        CHECK_THROWS_AS(set_midi_inputs(engine, {{"One", true, offset}}), std::invalid_argument);
    }
    CHECK_NOTHROW(set_midi_outputs(engine, {{"One", false, -100.0}}));
}
