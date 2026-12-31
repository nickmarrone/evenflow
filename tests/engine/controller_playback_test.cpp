// SPDX-License-Identifier: AGPL-3.0-or-later

// A controller moves what it is mapped to (MAP-1, MAP-2, MAP-5). The loopback device is the
// virtual controller (TEST-26).

#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;
using evenflow::test::TempFolder;

namespace {

constexpr std::uint32_t block_frames = 64;
constexpr std::uint8_t knob = 21;

// A MIDI Track that hears the port "Desk" and sends to "Out", and a knob of it mapped to the
// track's volume from -60 dB to 0 dB.
struct Rig {
    explicit Rig(bool remote = true)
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
        set_midi_outputs(engine, {{"Out"}});
        set_midi_inputs(engine, {{.name = "Desk", .remote = remote}});
        engine.update(project);
    }
    ~Rig() { device.stop(); }

    void turn(std::uint8_t to, std::uint8_t which = knob)
    {
        device.send_midi(0, device.frames_run(), MidiMessage::control_change(0, which, to));
        device.step(4 * block_frames);
    }

    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_midi_track("Pad");
    ModulationDestination volume = TrackVolumeDestination{track};
    ControllerMappingId mapping = project.add_controller_mapping({.port = "Desk",
                                                                  .control = {.number = knob},
                                                                  .destination = volume,
                                                                  .minimum = -60.0,
                                                                  .maximum = 0.0});
    Engine engine;
    LoopbackDevice device;
};

} // namespace

TEST_CASE("A knob says where it puts the parameter it is mapped to",
          "[engine][MAP-1][MAP-5][TEST-26]")
{
    Rig rig;
    rig.turn(127);
    CHECK(rig.engine.take_control_moves() == std::vector{ControlMove{rig.volume, 0.0}});
    CHECK(rig.engine.take_control_moves().empty()); // each once
    // Only where it is now counts.
    rig.turn(20);
    rig.turn(0);
    CHECK(rig.engine.take_control_moves() == std::vector{ControlMove{rig.volume, -60.0}});
}

TEST_CASE("A port moves nothing without Remote", "[engine][MAP-1][SYNC-4]")
{
    Rig rig(false);
    rig.turn(127);
    CHECK(rig.engine.take_control_moves().empty());
    CHECK(rig.device.midi_events(0).size() == 1); // and is played as ever
}

TEST_CASE("A mapped message does not reach the tracks, unless its mapping says so",
          "[engine][MAP-2]")
{
    Rig rig;
    rig.turn(64);
    CHECK(rig.device.midi_events(0).empty());
    rig.turn(64, knob + 1); // which nothing is mapped to
    CHECK(rig.device.midi_events(0).size() == 1);

    ControllerMapping mapping = rig.project.controller_mappings()[0];
    mapping.passes_on = true;
    rig.project.set_controller_mapping(mapping);
    rig.engine.update(rig.project);
    rig.turn(65);
    CHECK(rig.device.midi_events(0).size() == 2);
}

TEST_CASE("A knob takes over from a lane, and is released", "[engine][MAP-5][MOD-24]")
{
    Rig rig;
    AutomationPoints points{{.tick = Tick{0}, .value = -20.0}};
    rig.project.set_automation(rig.volume, points);
    rig.engine.update(rig.project);
    rig.engine.transport().play();
    rig.device.step(4 * block_frames);
    REQUIRE(rig.engine.driven_base(rig.volume) == Catch::Approx(-20.0));

    rig.turn(127);
    (void)rig.engine.take_control_moves();
    REQUIRE(rig.engine.held(rig.volume) != nullptr);
    CHECK(rig.engine.held(rig.volume)->value == 0.0);
    rig.device.step(4'800);
    CHECK(rig.engine.driven_base(rig.volume) == Catch::Approx(0.0).margin(0.01));

    rig.engine.release(rig.volume);
    rig.device.step(4'800);
    CHECK(rig.engine.driven_base(rig.volume) == Catch::Approx(-20.0));
}

TEST_CASE("A knob is heard at once, and lets go once the Base Value is where it put it",
          "[engine][MAP-5][MAP-10]")
{
    Rig rig;
    rig.turn(127);
    CHECK(rig.engine.driven_base(rig.volume) == Catch::Approx(0.0).margin(0.01));
    const std::vector<ControlMove> moves = rig.engine.take_control_moves();
    REQUIRE(moves.size() == 1);
    CHECK(rig.engine.held(rig.volume) == nullptr);
    rig.project.set_track_volume(rig.track, moves[0].value);
    rig.engine.update_mixer(rig.project);

    SECTION("and it stands")
    {
        CHECK(rig.engine.take_control_moves().empty());
        rig.device.step(4'800);
        CHECK_FALSE(rig.engine.driven_base(rig.volume)); // the control's own again
    }
    SECTION("but not while it is turned on")
    {
        rig.device.send_midi(0, rig.device.frames_run(),
                             MidiMessage::control_change(0, knob, 0));
        rig.device.step(4 * block_frames);
        CHECK(rig.engine.take_control_moves()
              == std::vector{ControlMove{rig.volume, -60.0}});
        rig.device.step(4'800);
        CHECK(rig.engine.driven_base(rig.volume) == Catch::Approx(-60.0).margin(0.01));
    }
}

TEST_CASE("What a knob does is recorded into a lane", "[engine][MAP-5][REC-1]")
{
    Rig rig;
    rig.engine.recorder().set_on(true);
    rig.engine.transport().play();
    rig.device.step(4 * block_frames);
    rig.turn(127);
    CHECK(rig.engine.take_control_moves().empty()); // its own value stays (REC-4)
    REQUIRE(rig.engine.held(rig.volume) != nullptr);
    CHECK(rig.engine.held(rig.volume)->alone);
    std::vector<double> recorded;
    while (const auto event = rig.engine.recorder().take_event()) {
        if (event->kind == RecordedEvent::Kind::moves && event->destination == rig.volume) {
            recorded.push_back(event->value);
        }
    }
    CHECK(recorded == std::vector{0.0});
}
