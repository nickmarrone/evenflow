// SPDX-License-Identifier: AGPL-3.0-or-later

// Buttons, pads and pedals (MAP-9), and that they act on the frame of their message (MAP-10).

#include "../support/device.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::TempFolder;
using Does = ControlTrigger::Does;

namespace {

constexpr std::uint32_t block_frames = 256;

struct Rig {
    explicit Rig(std::vector<ControlTrigger> triggers, bool remote = true)
        : device(engine, AudioFormat{.sample_rate = 48'000.0,
                                     .max_block_frames = block_frames,
                                     .input_channels = 0,
                                     .output_channels = 2,
                                     .midi_output_ports = 1,
                                     .midi_input_ports = 1})
    {
        project.set_track_midi_output(track, MidiOutputTarget{.port = "Out", .channel = 1});
        project.set_track_midi_input(track, MidiInputSource{.port = "Desk",
                                                            .channel = {},
                                                            .monitor = InputMonitor::on});
        DeviceConnections connections = engine.connections();
        connections.midi_outputs = {{"Out"}};
        connections.midi_inputs = {{.name = "Desk", .remote = remote}};
        connections.triggers = std::move(triggers);
        engine.connect(std::move(connections));
        engine.update(project);
        device.step(4 * block_frames);
    }
    ~Rig() { device.stop(); }

    void send(const MidiMessage& message, std::uint32_t after = 0)
    {
        device.send_midi(0, device.frames_run() + after, message);
        device.step(4 * block_frames);
    }
    void press(std::uint8_t pad, std::uint32_t after = 0)
    {
        send(MidiMessage::note_on(0, pad, 20), after);
    }
    void let_go(std::uint8_t pad) { send(MidiMessage::note_off(0, pad)); }
    bool plays() { return engine.transport().state().playing; }

    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_midi_track("Pad");
    Engine engine;
    LoopbackDevice device;
};

ControlTrigger pad(std::uint32_t id, std::uint8_t note, Does does = Does::nothing,
                   bool follows = false)
{
    return {.id = id,
            .port = "Desk",
            .control = {.kind = ControlKind::note, .number = note},
            .does = does,
            .follows = follows};
}

} // namespace

TEST_CASE("A button is told when it is pressed and let go, and is not played", "[engine][MAP-9]")
{
    Rig rig({pad(7, 36),
             {.id = 8, .port = "Desk", .control = {.number = 64}},
             {.id = 9, .port = "Desk", .control = {.kind = ControlKind::program_change,
                                                   .number = 5}}});
    rig.press(36);
    rig.let_go(36);
    CHECK(rig.engine.controllers().take_presses()
          == std::vector<ControlPress>{{7, true}, {7, false}});
    CHECK(rig.engine.controllers().take_presses().empty());
    // A pedal is down from half way on, and told once.
    for (const std::uint8_t to : std::vector<std::uint8_t>{10, 70, 127, 90, 63, 0}) {
        rig.send(MidiMessage::control_change(0, 64, to));
    }
    CHECK(rig.engine.controllers().take_presses()
          == std::vector<ControlPress>{{8, true}, {8, false}});
    rig.send(MidiMessage{0xC0, 5, 0});
    CHECK(rig.engine.controllers().take_presses()
          == std::vector<ControlPress>{{9, true}, {9, false}});
    CHECK(rig.device.midi_events(0).empty());
    rig.press(37); // which triggers nothing
    CHECK(rig.device.midi_events(0).size() == 1);
}

TEST_CASE("A port triggers nothing without Remote", "[engine][MAP-1][MAP-9]")
{
    Rig rig({pad(1, 36, Does::play_or_stop)}, false);
    rig.press(36);
    CHECK_FALSE(rig.plays());
    CHECK(rig.engine.controllers().take_presses().empty());
}

TEST_CASE("A button plays and stops", "[engine][MAP-9]")
{
    Rig rig({pad(1, 36, Does::play_or_stop), pad(2, 37, Does::play_or_stop, true)});
    rig.press(36);
    CHECK(rig.plays());
    rig.let_go(36);
    CHECK(rig.plays());
    rig.press(36);
    CHECK_FALSE(rig.plays());
    rig.let_go(36);
    // Or for as long as it is held.
    rig.press(37);
    CHECK(rig.plays());
    rig.let_go(37);
    CHECK_FALSE(rig.plays());
}

TEST_CASE("Play and Stop come on the frame of the button", "[engine][MAP-10]")
{
    // Where it is after as many frames says when it began.
    const auto frames = [](Tick ticks) {
        const double in_a_quarter = 48'000.0 * 60.0 / 120.0;
        return static_cast<double>(ticks) * in_a_quarter
               / static_cast<double>(ticks_per_quarter_note);
    };
    for (const std::uint32_t after : {0U, 1U, 100U, 255U}) {
        Rig early({pad(1, 36, Does::play_or_stop)});
        Rig late({pad(1, 36, Does::play_or_stop)});
        early.press(36);
        late.press(36, after);
        const Tick apart =
            early.engine.transport().state().tick - late.engine.transport().state().tick;
        CHECK(frames(apart) == Catch::Approx(after).margin(1.0));
        // And stops as much later, after the one buffer that every message takes.
        late.let_go(36);
        // It began so many frames into a block, and ends as many into another: whole blocks,
        // counted from the start, where only one position is rounded to a tick.
        const double blocks =
            std::round((frames(late.engine.transport().state().tick) + after) / block_frames);
        late.press(36, after);
        CHECK(frames(late.engine.transport().state().tick)
              == Catch::Approx((blocks + 1.0) * block_frames).margin(1.0));
        CHECK_FALSE(late.plays());
    }
}

TEST_CASE("A button silences everything", "[engine][MAP-9]")
{
    Rig rig({pad(1, 36, Does::stop_all_sound)});
    rig.engine.transport().play();
    rig.device.step(4 * block_frames);
    REQUIRE(rig.plays());
    rig.press(36);
    CHECK_FALSE(rig.plays());
}

TEST_CASE("A button that cannot be is refused", "[engine][MAP-9]")
{
    Engine engine;
    DeviceConnections connections = engine.connections();
    connections.triggers = {{.port = ""}};
    CHECK_THROWS_AS(engine.connect(connections), std::invalid_argument);
    connections.triggers = {
        {.port = "Desk", .control = {.kind = ControlKind::fine_control_change}}};
    CHECK_THROWS_AS(engine.connect(connections), std::invalid_argument);
}
