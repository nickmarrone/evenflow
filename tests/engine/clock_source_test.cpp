// SPDX-License-Identifier: AGPL-3.0-or-later

// The engine's tempo while it follows the clock of a MIDI input port (SYNC-10,
// SYNC-11).

#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using Catch::Approx;
using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::LoopbackDevice;
using evenflow::engine::MidiInputSource;
using evenflow::engine::MidiMessage;
using evenflow::engine::InputMonitor;
using evenflow::engine::MidiNote;
using evenflow::engine::MidiOutputTarget;
using evenflow::engine::Project;
using evenflow::engine::Tempo;
using evenflow::engine::ticks_per_quarter_note;
using evenflow::engine::TrackId;
using evenflow::test::TempFolder;
using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;

namespace {

constexpr double rate = 48'000.0;
constexpr std::uint32_t block_frames = 64;

// An engine that plays a Project at 120 BPM, with two MIDI input ports, "Keys"
// and "Pads", and one output port, "Out", that sends clock.
struct Rig {
    Rig()
        : device(engine, AudioFormat{.sample_rate = rate,
                                     .max_block_frames = block_frames,
                                     .input_channels = 0,
                                     .output_channels = 2,
                                     .midi_output_ports = 1,
                                     .midi_input_ports = 2})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        project.set_tempo(Tempo::from_bpm(120.0));
        engine.transport().set_tempo(project.tempo());
        set_midi_outputs(engine, {{.name = "Out", .sync = true}});
        follow("Keys");
        device.start();
        engine.update(project);
    }
    ~Rig() { device.stop(); }

    void follow(const std::string& port)
    {
        set_midi_inputs(engine, {{.name = "Keys", .sync = port == "Keys"},
                                {.name = "Pads", .sync = port == "Pads"}});
    }
    // `beats` quarter notes of clocks at `bpm` arrive on `port` from now on.
    void clocks(std::uint32_t port, double bpm, double beats)
    {
        const double period = rate * 60.0 / (24.0 * bpm);
        const auto count = static_cast<std::size_t>(std::lround(beats * 24.0));
        const std::uint64_t begin = device.frames_run();
        for (std::size_t n = 0; n < count; ++n) {
            const auto at = static_cast<std::uint64_t>(std::llround(static_cast<double>(n) * period));
            device.send_midi(port, begin + at, MidiMessage::clock());
        }
        device.step(static_cast<std::size_t>(std::llround(static_cast<double>(count) * period)));
    }
    [[nodiscard]] double tempo() { return engine.transport().state().tempo.bpm(); }

    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    LoopbackDevice device;
};

// The frames of the output port's messages equal to `message`.
std::vector<std::uint64_t> frames_of(const LoopbackDevice& device, MidiMessage message)
{
    std::vector<std::uint64_t> frames;
    for (const auto& event : device.midi_events(0)) {
        if (event.message == message) {
            frames.push_back(event.frame);
        }
    }
    return frames;
}

} // namespace

TEST_CASE("The tempo is the clock source's, and the Project's without one",
          "[engine][midi][SYNC-10]")
{
    Rig rig;
    CHECK(rig.engine.follows_clock());
    // The Project's until the clock's is known.
    rig.device.step(1000);
    CHECK(rig.tempo() == 120.0);
    rig.clocks(0, 90.0, 4.0);
    CHECK(rig.tempo() == Approx(90.0).margin(0.02));
    // It stays there, whatever the Project says, also when the clock pauses.
    rig.engine.transport().set_tempo(Tempo::from_bpm(150.0));
    rig.device.step(200'000);
    CHECK(rig.tempo() == Approx(90.0).margin(0.02));

    rig.follow("");
    CHECK_FALSE(rig.engine.follows_clock());
    rig.device.step(1000);
    CHECK(rig.tempo() == 150.0);
    rig.clocks(0, 90.0, 4.0);
    CHECK(rig.tempo() == 150.0);
}

TEST_CASE("Only the clock source's clock counts", "[engine][midi][SYNC-10]")
{
    Rig rig;
    rig.clocks(1, 90.0, 4.0);
    CHECK(rig.tempo() == 120.0);
    // Another source starts anew.
    rig.clocks(0, 90.0, 4.0);
    rig.follow("Pads");
    rig.device.step(1000);
    CHECK(rig.tempo() == 120.0);
    rig.clocks(1, 70.0, 4.0);
    CHECK(rig.tempo() == Approx(70.0).margin(0.02));
}

TEST_CASE("There is one clock source at most", "[engine][midi][SYNC-10]")
{
    Rig rig;
    CHECK_THROWS_AS(set_midi_inputs(rig.engine, {{.name = "Keys", .sync = true},
                                                {.name = "Pads", .sync = true}}),
                    std::invalid_argument);
    rig.clocks(0, 90.0, 4.0);
    CHECK(rig.tempo() == Approx(90.0).margin(0.02));
}

TEST_CASE("Clips play and clock goes out at the tempo followed", "[engine][midi][SYNC-5][SYNC-10]")
{
    Rig rig;
    const TrackId track = rig.project.add_midi_track("Notes");
    rig.project.set_track_midi_output(track, MidiOutputTarget{.port = "Out", .channel = 1});
    const ClipId clip = rig.project.create_midi_clip(track, 0).id;
    rig.project.add_midi_note(rig.project.clip_at(track, 0),
                              MidiNote{.pitch = 60,
                                       .start = 2 * ticks_per_quarter_note,
                                       .length = ticks_per_quarter_note,
                                       .velocity = 100});
    rig.engine.update(rig.project);
    rig.clocks(0, 80.0, 4.0);
    const std::uint64_t begin = rig.device.frames_run();
    REQUIRE(rig.engine.launch_clip(track, clip));
    REQUIRE(rig.engine.transport().play());
    rig.clocks(0, 80.0, 4.0);

    // A quarter note lasts 36 000 frames at 80 BPM. The clocks it plays in time with
    // come one buffer after they are sent.
    constexpr double two_beats = 72'000.0 + 64.0;
    const auto on = frames_of(rig.device, MidiMessage::note_on(0, 60, 100));
    REQUIRE(on.size() == 1);
    CHECK(static_cast<double>(on[0] - begin) == Approx(two_beats).margin(48.0));
    const auto clocks = frames_of(rig.device, MidiMessage::clock());
    CHECK(clocks.size() == 96);
    REQUIRE(clocks.size() > 48);
    CHECK(static_cast<double>(clocks[48] - begin) == Approx(two_beats).margin(48.0));
}

TEST_CASE("Tracks do not hear the clock", "[engine][midi][SYNC-10]")
{
    Rig rig;
    const TrackId track = rig.project.add_midi_track("Notes");
    rig.project.set_track_midi_output(track, MidiOutputTarget{.port = "Out", .channel = 1});
    rig.project.set_track_midi_input(
        track, MidiInputSource{.port = {}, .channel = {}, .monitor = InputMonitor::on});
    rig.engine.update(rig.project);
    rig.device.send_midi(0, 10, MidiMessage::note_on(0, 60, 100));
    rig.clocks(0, 90.0, 2.0);
    const auto& sent = rig.device.midi_events(0);
    REQUIRE(sent.size() == 1);
    CHECK(sent[0].message == MidiMessage::note_on(0, 60, 100));
}

TEST_CASE("An Evenflow that follows another settles within two beats of a jump of its tempo",
          "[engine][midi][SYNC-11][acceptance][scenario-7]")
{
    Rig leader;
    leader.follow("");
    REQUIRE(leader.engine.transport().play());
    leader.device.step(8 * 24'000); // 8 beats at 120 BPM
    leader.engine.transport().set_tempo(Tempo::from_bpm(90.0));
    const std::uint64_t jump = leader.device.frames_run();
    leader.device.step(10 * 32'000);
    leader.device.stop();

    Rig follower;
    for (const std::uint64_t frame : frames_of(leader.device, MidiMessage::clock())) {
        follower.device.send_midi(0, frame, MidiMessage::clock());
    }
    follower.device.step(jump);
    CHECK(follower.tempo() == Approx(120.0).margin(0.02));
    follower.device.step(2 * 32'000);
    for (int n = 0; n < 1000; ++n) {
        REQUIRE(follower.tempo() == Approx(90.0).margin(0.02));
        follower.device.step(250);
    }
}
