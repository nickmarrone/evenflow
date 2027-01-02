// SPDX-License-Identifier: AGPL-3.0-or-later

// What a controller is told (MAP-13), and when (MAP-14).

#include "../engine/unity_level.hpp"
#include "../engine/wav_writer.hpp"

#include <evenflow/app/controller_answers.hpp>
#include <evenflow/app/grid_model.hpp>

#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
using engine::ControlKind;
using engine::MidiMessage;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using Messages = std::vector<MidiMessage>;

namespace {

constexpr std::uint32_t block_frames = 480; // 10 ms

struct Desk {
    Desk()
        : device(engine, {.sample_rate = 48'000.0,
                          .max_block_frames = block_frames,
                          .output_channels = 2,
                          .midi_output_ports = 2,
                          .midi_input_ports = 1})
    {
        const auto file = folder.write(
            "tone.wav", float_wav_file(48'000, {std::vector<float>(480'000, 0.5F)}));
        clip = project.import_audio_clip(track, 0, file).id;
        connect(true);
        REQUIRE(settings.set_choice(PortDirection::output, "Desk", {.remote = true}));
    }
    ~Desk() { device.stop(); }

    void connect(bool with_output)
    {
        engine::DeviceConnections connections = engine.connections();
        connections.midi_inputs = {{.name = "Desk", .remote = true}};
        connections.midi_outputs = {{"Synth"}};
        if (with_output) {
            connections.midi_outputs.push_back({"Desk"});
        }
        engine.connect(std::move(connections));
        engine.update(project);
    }
    void add_pad(std::uint8_t note, std::optional<engine::TrackId> of, std::size_t scene)
    {
        project.add_pad_mapping({.port = "Desk",
                                 .control = {.kind = ControlKind::note, .number = note, .channel = 10},
                                 .last = note,
                                 .track = of,
                                 .scene = project.scenes().at(scene).id});
    }
    engine::ControllerMappingId add_fader()
    {
        return project.add_controller_mapping(
            {.port = "Desk",
             .control = {.number = 7, .channel = 1},
             .destination = engine::TrackPanDestination{track},
             .minimum = -1.0,
             .maximum = 1.0,
             .pick_up = engine::PickUpMode::jump});
    }
    void run(double seconds)
    {
        device.step(static_cast<std::size_t>(seconds * 48'000.0));
    }
    // What it is told by the next call.
    Messages told()
    {
        device.clear_midi_events();
        answers.send(project, grid, commands, [this](CommandId) { return on; },
                     [this](const engine::SwitchTarget&) { return on; }, settings);
        run(0.02);
        Messages all;
        for (const auto& event : device.midi_events(1)) {
            all.push_back(event.message);
        }
        CHECK(device.midi_events(0).empty());
        return all;
    }
    static MidiMessage pad(std::uint8_t note, std::uint8_t value)
    {
        return MidiMessage::note_on(9, note, value);
    }

    TempFolder folder;
    engine::Project project{folder.path(), 2};
    engine::TrackId track = evenflow::test::add_unity_track(project, "Drums");
    engine::ClipId clip{};
    engine::Engine engine;
    engine::LoopbackDevice device;
    ProjectEditor editor{project, engine};
    GridModel grid{editor, engine};
    MidiPortSettings settings;
    CommandMappings commands;
    ControllerAnswers answers{engine};
    bool on = false;
};

} // namespace

TEST_CASE("A pad sees what its Slot and its Scene do", "[app][MAP-13][TEST-26][MAP-14]")
{
    Desk desk;
    desk.add_pad(36, desk.track, 0);
    desk.add_pad(37, desk.track, 1);
    desk.add_pad(48, std::nullopt, 0);
    desk.connect(true);
    desk.run(0.1);
    CHECK(desk.told() == Messages{Desk::pad(36, 5), Desk::pad(37, 0), Desk::pad(48, 5)});
    CHECK(desk.told().empty()); // nothing has changed

    REQUIRE(desk.engine.transport().play());
    desk.run(0.1);
    REQUIRE(desk.engine.launch_clip(desk.track, desk.clip)); // on the next bar
    desk.run(0.1);
    CHECK(desk.told() == Messages{Desk::pad(36, 14), Desk::pad(48, 14)});
    desk.run(2.0);
    CHECK(desk.told() == Messages{Desk::pad(36, 21), Desk::pad(48, 21)});
    REQUIRE(desk.engine.stop_track(desk.track));
    desk.run(0.1);
    CHECK(desk.told() == Messages{Desk::pad(36, 14), Desk::pad(48, 14)});
    desk.run(2.0);
    CHECK(desk.told() == Messages{Desk::pad(36, 5), Desk::pad(48, 5)});

    // Other values count at once, and a pad that is none any more goes dark.
    REQUIRE(desk.settings.set_choice(PortDirection::output, "Desk",
                                     {.remote = true, .answers = {.filled = 99}}));
    CHECK(desk.told() == Messages{Desk::pad(36, 99), Desk::pad(48, 99)});
    desk.project.remove_pad_mapping(desk.project.pad_mappings()[0].id);
    CHECK(desk.told() == Messages{Desk::pad(36, 0)});
    CHECK(desk.told().empty());
}

TEST_CASE("An output without Remote is told nothing, and one that appears all of it",
          "[app][MAP-13][MAP-14]")
{
    Desk desk;
    desk.add_pad(36, desk.track, 0);
    desk.connect(false);
    desk.run(0.1);
    CHECK(desk.told().empty());
    desk.connect(true);
    desk.run(0.1);
    CHECK(desk.told() == Messages{Desk::pad(36, 5)});
    desk.connect(false);
    CHECK(desk.told().empty());
    desk.connect(true);
    desk.run(0.1);
    CHECK(desk.told() == Messages{Desk::pad(36, 5)});

    REQUIRE(desk.settings.set_choice(PortDirection::output, "Desk", {}));
    desk.project.remove_pad_mapping(desk.project.pad_mappings()[0].id);
    CHECK(desk.told().empty());

    // The device is started anew.
    REQUIRE(desk.settings.set_choice(PortDirection::output, "Desk", {.remote = true}));
    desk.add_pad(36, desk.track, 0);
    CHECK(desk.told() == Messages{Desk::pad(36, 5)});
    desk.device.stop();
    desk.run(0.1);
    CHECK(desk.told() == Messages{Desk::pad(36, 5)});
}

TEST_CASE("A fader goes along with its parameter, and gets no answer while it is moved",
          "[app][MAP-14]")
{
    Desk desk;
    desk.add_fader();
    desk.connect(true);
    desk.run(1.0);
    const auto fader = [](std::uint8_t value) { return MidiMessage::control_change(0, 7, value); };
    CHECK(desk.told() == Messages{fader(64)});

    for (const int to : {70, 80, 90, 100}) {
        desk.device.send_midi(0, desk.device.frames_run(), MidiMessage::control_change(0, 7, static_cast<std::uint8_t>(to)));
        desk.run(0.03);
        CHECK(desk.told().empty());
    }
    // The document takes the value over, as the window does.
    for (const engine::ControlMove& move : desk.engine.controllers().take_moves()) {
        desk.project.set_track_pan(desk.track, move.value);
    }
    desk.engine.update(desk.project);
    desk.run(1.0);
    CHECK(desk.told().empty()); // it is where it was put

    desk.project.set_track_pan(desk.track, -1.0);
    desk.engine.update(desk.project);
    desk.run(0.2);
    CHECK(desk.told() == Messages{fader(0)});
}

TEST_CASE("A button is told whether its switch is on, and an output of another name of all",
          "[app][MAP-13]")
{
    Desk desk;
    REQUIRE(desk.commands
                .add({.port = "Desk",
                      .control = {.kind = ControlKind::control_change, .number = 20},
                      .command = loop_command})
                .empty());
    REQUIRE(desk.commands
                .add({.port = "Desk",
                      .control = {.kind = ControlKind::control_change, .number = 21},
                      .command = save_command}) // which is no switch
                .empty());
    desk.run(0.1);
    CHECK(desk.told() == Messages{MidiMessage::control_change(0, 20, 0)});
    desk.on = true;
    CHECK(desk.told() == Messages{MidiMessage::control_change(0, 20, 127)});

    REQUIRE(desk.settings.set_choice(PortDirection::output, "Desk", {}));
    REQUIRE(desk.settings.set_choice(PortDirection::output, "Synth", {.remote = true}));
    desk.device.clear_midi_events();
    desk.answers.send(desk.project, desk.grid, desk.commands, [](CommandId) { return true; },
                      [](const engine::SwitchTarget&) { return true; }, desk.settings);
    desk.run(0.02);
    REQUIRE(desk.device.midi_events(0).size() == 1);
    CHECK(desk.device.midi_events(0)[0].message == MidiMessage::control_change(0, 20, 127));
}

TEST_CASE("A button is told whether the switch of a track is on", "[app][MAP-13][MAP-15]")
{
    using Kind = engine::SwitchTarget::Kind;
    Desk desk;
    for (const auto& [kind, number] : {std::pair{Kind::solo, 30}, std::pair{Kind::stop, 31}}) {
        desk.project.add_switch_mapping(
            {.port = "Desk",
             .control = {.kind = ControlKind::note, .number = static_cast<std::uint8_t>(number),
                         .channel = 10},
             .target = {.kind = kind, .track = desk.track}});
    }
    desk.engine.update(desk.project);
    desk.run(0.1);
    CHECK(desk.told() == Messages{Desk::pad(30, 0)}); // a track's stop is nothing that is on
    desk.on = true;
    CHECK(desk.told() == Messages{Desk::pad(30, 127)});
}

TEST_CASE("A control is told where it is in its own kind of message", "[engine][MAP-13]")
{
    using engine::messages_at;
    CHECK(messages_at({.number = 7, .channel = 3}, 1.0)
          == Messages{MidiMessage::control_change(2, 7, 127)});
    CHECK(messages_at({.kind = ControlKind::note, .number = 7}, 0.0)
          == Messages{MidiMessage::note_on(0, 7, 0)});
    CHECK(messages_at({.kind = ControlKind::pitch_bend}, 1.0)
          == Messages{MidiMessage::pitch_bend(0, 16'383)});
    CHECK(messages_at({.kind = ControlKind::fine_control_change, .number = 7}, 1.0)
          == Messages{MidiMessage::control_change(0, 7, 127), MidiMessage::control_change(0, 39, 127)});
    CHECK(messages_at({.kind = ControlKind::program_change}, 1.0).empty());
}
