// SPDX-License-Identifier: AGPL-3.0-or-later

// Mapping by moving a control (MAP-3), and the list of what is mapped (MAP-11), without a
// window.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/controller_map_model.hpp>
#include <evenflow/app/pitch_names.hpp>
#include <evenflow/app/project_models.hpp>

#include <evenflow/engine/loopback_device.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>
#include <vector>

using evenflow::test::TempFolder;
using namespace evenflow::app;
using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using Mode = ControllerMapModel::Mode;

namespace {

struct Rig {
    Rig()
    {
        DeviceConnections connections = engine.connections();
        connections.midi_inputs = {{.name = "Desk", .remote = true}, {.name = "Keys"}};
        engine.connect(std::move(connections));
        map.set_commands({.mappings = &commands,
                          .changed = [this] { ++changed; },
                          .name = [](CommandId) { return std::string("Play"); }});
        engine.update(session.project());
        device.step(960);
    }
    ~Rig() { device.stop(); }
    // Sends it, and gives what there is to say.
    std::string send(const MidiMessage& message, std::uint32_t port = 0)
    {
        device.send_midi(port, device.frames_run(), message);
        device.step(960);
        return map.follow();
    }
    std::string turn(std::uint8_t number, std::uint8_t value)
    {
        return send(MidiMessage::control_change(0, number, value));
    }
    std::string press(std::uint8_t note)
    {
        const std::string said = send(MidiMessage::note_on(9, note, 100));
        return said + send(MidiMessage::note_off(9, note, 0));
    }

    TempFolder scratch;
    TempFolder settings;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    ProjectModels models{session, engine, catalog, settings.path()};
    OpenProjectModels& open = models.open();
    ControllerMapModel& map = open.controllers;
    CommandMappings commands;
    int changed = 0;
    LoopbackDevice device{engine, {.sample_rate = 48'000.0,
                                   .max_block_frames = 480,
                                   .output_channels = 2,
                                   .midi_input_ports = 2}};
    Project& project = session.project();
    TrackId track = project.tracks().at(open.grid.add_midi_track()).id;
    ModulationDestination volume = TrackVolumeDestination{track};
};

} // namespace

TEST_CASE("A click and a turn of a knob map it, as one undo step", "[app][MAP-3][MAP-11]")
{
    Rig rig;
    CHECK(rig.turn(21, 60).empty());
    CHECK(rig.map.last_moved().empty()); // it is off

    rig.map.start();
    REQUIRE(rig.open.modulation.mapping()); // the window offers its controls
    REQUIRE(rig.open.modulation.click(rig.volume).empty());
    CHECK(rig.open.modulation.mapping()); // it goes on
    CHECK_THAT(rig.map.prompt(), ContainsSubstring("Move the control"));
    CHECK(rig.send(MidiMessage::control_change(0, 21, 5), 1).empty()); // without Remote
    CHECK(rig.project.controller_mappings().empty());
    CHECK(rig.turn(21, 60).empty());
    REQUIRE(rig.project.controller_mappings().size() == 1);
    CHECK(rig.map.last_moved() == "Desk, ch 1, CC 21: 60");
    CHECK(rig.map.mark_of(rig.volume) == "CC 21");

    auto rows = rig.map.rows();
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].control == "CC 21");
    CHECK(rows[0].port == "Desk, ch 1");
    CHECK(rows[0].mode == Mode::wait);
    CHECK(rows[0].modes.size() == 6);
    CHECK_FALSE(rows[0].computer);
    CHECK_FALSE(rows[0].missing);
    REQUIRE(rows[0].from);
    CHECK_THAT(*rows[0].from, ContainsSubstring("-inf"));

    // The knob moves another thing too, and it says so.
    CHECK_THAT(rig.map.moves_already(), ContainsSubstring("Another click adds to it"));
    const ModulationDestination pan = TrackPanDestination{rig.track};
    REQUIRE(rig.open.modulation.click(pan).empty());
    CHECK(rig.turn(21, 61).empty());
    CHECK(rig.project.controller_mappings().size() == 2);
    REQUIRE(rig.open.modulation.click(pan).empty());
    CHECK_THAT(rig.turn(21, 62), ContainsSubstring("already"));

    REQUIRE(rig.session.undo());
    CHECK(rig.project.controller_mappings().size() == 1);
    REQUIRE(rig.session.undo());
    CHECK(rig.project.controller_mappings().empty());

    rig.map.end();
    CHECK_FALSE(rig.open.modulation.mapping());
    CHECK_FALSE(rig.open.modulation.click(rig.volume).empty());
}

TEST_CASE("The first turns of a knob say whether it has ends and 14 bits", "[app][MAP-3][MAP-7]")
{
    Rig rig;
    rig.map.start();
    REQUIRE(rig.open.modulation.click(rig.volume).empty());
    for (const int value : {1, 1, 2, 127, 127}) {
        CHECK(rig.turn(30, static_cast<std::uint8_t>(value)).empty());
    }
    REQUIRE(rig.project.controller_mappings().size() == 1);
    CHECK(rig.project.controller_mappings()[0].steps == StepCoding::twos_complement);
    CHECK(rig.map.rows()[0].step == Catch::Approx(1.0));
    REQUIRE(rig.session.undo()); // all of it is one step
    CHECK(rig.project.controller_mappings().empty());

    REQUIRE(rig.open.modulation.click(rig.volume).empty());
    for (const int value : {3, 9, 20, 30, 100, 110}) { // a fader, moved fast
        CHECK(rig.turn(7, static_cast<std::uint8_t>(value)).empty());
    }
    CHECK_FALSE(rig.project.controller_mappings().at(0).steps);

    REQUIRE(rig.open.modulation.click(TrackPanDestination{rig.track}).empty());
    CHECK(rig.turn(8, 64).empty());
    CHECK(rig.turn(40, 12).empty());
    CHECK(rig.project.controller_mappings().at(1).control.kind == ControlKind::fine_control_change);
}

TEST_CASE("A mapping's range, mode and step are changed, and it is removed", "[app][MAP-5][MAP-11]")
{
    Rig rig;
    rig.map.start();
    const ModulationDestination pan = TrackPanDestination{rig.track};
    REQUIRE(rig.open.modulation.click(pan).empty());
    REQUIRE(rig.turn(21, 60).empty());
    const auto id = rig.map.rows().at(0).id;
    const auto mapping = [&] { return rig.project.controller_mappings().at(0); };

    const auto before = rig.map.rows()[0];
    REQUIRE(rig.map.set_from(id, *before.to).empty()); // upside down
    REQUIRE(rig.map.set_to(id, *before.from).empty());
    CHECK(mapping().minimum > mapping().maximum);
    CHECK_FALSE(rig.map.set_to(id, "much").empty());
    REQUIRE(rig.map.set_mode(id, Mode::scale).empty());
    CHECK(mapping().pick_up == PickUpMode::scale);
    REQUIRE(rig.map.set_mode(id, Mode::steps_around_64).empty());
    CHECK(mapping().steps == StepCoding::around_64);
    REQUIRE(rig.map.set_step(id, "2.5").empty());
    CHECK(mapping().step == Catch::Approx(0.025));
    CHECK_FALSE(rig.map.set_step(id, "x").empty());
    REQUIRE(rig.map.set_mode(id, Mode::jump).empty());
    CHECK_FALSE(mapping().steps);

    REQUIRE(rig.map.remove(id).empty());
    CHECK(rig.map.rows().empty());
    CHECK_FALSE(rig.map.remove(id).empty()); // it is gone
    CHECK_FALSE(rig.map.set_mode(id, Mode::wait).empty());
}

TEST_CASE("Pads are mapped to a Slot, a Scene and a block of Slots", "[app][MAP-3][GRID-80]")
{
    Rig rig;
    const TrackId other = rig.project.tracks().at(rig.open.grid.add_midi_track()).id;
    const auto scene = [&](std::size_t n) { return rig.project.scenes().at(n).id; };
    REQUIRE(rig.project.scenes().size() >= 2);
    rig.map.start();
    REQUIRE(rig.map.pick(ControllerMapModel::Slot{other, scene(1)}).empty());
    CHECK(rig.press(40).empty());
    REQUIRE(rig.map.pick(scene(0)).empty());
    CHECK(rig.press(41).empty());
    REQUIRE(rig.project.pad_mappings().size() == 2);
    CHECK(rig.map.pad_of({other, scene(1)}) == 1);
    CHECK_FALSE(rig.map.pad_of({rig.track, scene(1)}));
    CHECK(rig.map.mark_of(scene(0)) == "Note " + pitch_name(41));

    rig.map.pick_block();
    REQUIRE(rig.map.picks_block());
    CHECK_THAT(rig.map.prompt(), ContainsSubstring("first Slot"));
    REQUIRE(rig.map.pick(ControllerMapModel::Slot{rig.track, scene(0)}).empty());
    REQUIRE(rig.map.pick(ControllerMapModel::Slot{other, scene(1)}).empty());
    CHECK(rig.press(52).empty()); // the row below has lower notes
    CHECK_THAT(rig.map.prompt(), ContainsSubstring("last Slot"));
    CHECK(rig.press(49).empty());
    REQUIRE(rig.project.pad_mappings().size() == 3);
    const PadMapping& block = rig.project.pad_mappings()[2];
    CHECK(block.across == 2);
    CHECK(block.down == 2);
    CHECK(block.row_step() == -4);
    CHECK(rig.map.pad_of({rig.track, scene(1)}) == 3);

    // One that no block of that size has.
    rig.map.pick_block();
    REQUIRE(rig.map.pick(ControllerMapModel::Slot{rig.track, scene(0)}).empty());
    REQUIRE(rig.map.pick(ControllerMapModel::Slot{other, scene(1)}).empty());
    CHECK(rig.press(60).empty());
    CHECK_THAT(rig.press(61), ContainsSubstring("cannot be mapped"));

    const auto rows = rig.map.rows();
    REQUIRE(rows.size() == 3);
    CHECK(rows[2].mode == Mode::fixed_scenes);
    REQUIRE(rig.map.set_mode(rows[2].id, Mode::follow_selected).empty());
    CHECK_FALSE(rig.project.pad_mappings()[2].scene);
    REQUIRE(rig.map.remove(rows[2].id).empty());
    CHECK(rig.project.pad_mappings().size() == 2);
}

TEST_CASE("A button is mapped to a switch of a track, which can follow it and pass it on",
          "[app][MAP-15][MAP-2][MAP-11]")
{
    using Kind = SwitchTarget::Kind;
    Rig rig;
    rig.map.start();
    REQUIRE(rig.map.pick(SwitchTarget{.kind = Kind::solo, .track = rig.track}).empty());
    CHECK(rig.press(40).empty());
    REQUIRE(rig.project.switch_mappings().size() == 1);
    CHECK(rig.project.switch_mappings()[0].control.kind == ControlKind::note);
    CHECK_THAT(rig.map.moves_already(), ContainsSubstring("Solo"));

    auto rows = rig.map.rows();
    REQUIRE(rows.size() == 1);
    CHECK_THAT(rows[0].moves, ContainsSubstring(": Solo"));
    CHECK(rows[0].mode == Mode::press);
    CHECK(rows[0].modes == std::vector{Mode::press, Mode::follow});
    CHECK(rows[0].passes_on == false);
    CHECK(rig.map.set_mode(rows[0].id, Mode::follow).empty());
    CHECK(rig.map.set_passes_on(rows[0].id, true).empty());
    CHECK(rig.project.switch_mappings()[0].follows);
    CHECK(rig.project.switch_mappings()[0].passes_on);
    REQUIRE(rig.session.undo());
    CHECK_FALSE(rig.project.switch_mappings()[0].passes_on);

    REQUIRE(rig.map.pick(SwitchTarget{.kind = Kind::stop, .track = rig.track}).empty());
    CHECK(rig.press(41).empty());
    rows = rig.map.rows();
    REQUIRE(rows.size() == 2);
    CHECK(rows[1].modes == std::vector{Mode::press});
    CHECK(rig.map.remove(rows[0].id).empty());
    CHECK(rig.project.switch_mappings().size() == 1);
    CHECK_FALSE(rig.map.remove(rows[0].id).empty()); // it is gone
    CHECK_FALSE(rig.map.pick(SwitchTarget{.track = TrackId{99'999}}).empty());

    // A knob's messages too can go on to the tracks.
    REQUIRE(rig.open.modulation.click(rig.volume).empty());
    CHECK(rig.turn(21, 60).empty());
    const auto all = rig.map.rows();
    CHECK(all[0].passes_on == false);
    CHECK(rig.map.set_passes_on(all[0].id, true).empty());
    CHECK(rig.project.controller_mappings()[0].passes_on);
}

TEST_CASE("A button is mapped to a command, which the computer keeps", "[app][MAP-3][MAP-4]")
{
    Rig rig;
    rig.map.start();
    REQUIRE(rig.map.pick(loop_command).empty());
    CHECK(rig.press(20).empty());
    CHECK(rig.commands.entries().size() == 1);
    CHECK(rig.changed == 1);
    CHECK(rig.map.mark_of(loop_command) == "Note " + pitch_name(20));
    const auto rows = rig.map.rows();
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].computer);
    REQUIRE(rig.map.set_mode(rows[0].id, Mode::follow).empty());
    CHECK(rig.commands.entries()[0].mapping.follows);
    REQUIRE(rig.map.remove(rows[0].id).empty());
    CHECK(rig.commands.entries().empty());
    CHECK(rig.changed == 3);
}

TEST_CASE("Lock holds back mapping, but not what is mapped", "[app][MAP-12][UI-168]")
{
    Rig rig;
    rig.map.start();
    REQUIRE(rig.open.modulation.click(rig.volume).empty());
    REQUIRE(rig.turn(21, 60).empty());
    REQUIRE(rig.map.set_mode(rig.map.rows().at(0).id, Mode::jump).empty());
    const auto id = rig.map.rows()[0].id;
    rig.map.end();

    rig.session.edit_lock().set(true);
    rig.map.start();
    CHECK_FALSE(rig.map.on());
    (void)rig.map.set_mode(id, Mode::scale);
    (void)rig.map.remove(id);
    REQUIRE(rig.project.controller_mappings().size() == 1);
    CHECK(rig.project.controller_mappings()[0].pick_up == PickUpMode::jump);
    rig.engine.update(rig.project);
    rig.device.step(960);
    (void)rig.engine.controllers().take_moves();
    (void)rig.turn(21, 90);
    CHECK(rig.engine.controllers().take_moves().size() == 1);
}

TEST_CASE("A knob that waits says where it stands and which way to turn it", "[app][MAP-8]")
{
    Rig rig;
    rig.map.start();
    const ModulationDestination pan = TrackPanDestination{rig.track};
    REQUIRE(rig.open.modulation.click(pan).empty());
    REQUIRE(rig.turn(21, 10).empty());
    rig.engine.update(rig.project);
    rig.device.step(960);
    REQUIRE(rig.turn(21, 12).empty());
    (void)rig.engine.controllers().take_moves();
    const auto stands = rig.map.waits_at(pan);
    REQUIRE(stands);
    CHECK(*stands < rig.open.modulation.control(pan)->value);
    CHECK(rig.map.rows().at(0).now == "Waits, turn it up");
    CHECK_FALSE(rig.map.waits_at(rig.volume));

    // Its port goes: the mapping stays, and says so (MAP-4).
    DeviceConnections connections = rig.engine.connections();
    connections.midi_inputs[0].name = "Other";
    rig.engine.connect(std::move(connections));
    CHECK(rig.map.rows().at(0).missing);
}
