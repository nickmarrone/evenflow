// SPDX-License-Identifier: AGPL-3.0-or-later

// Controller mappings in the document (MAP-1, MAP-4, MAP-5), and what a controller's messages
// say to one (MAP-2).

#include "wav_writer.hpp"

#include <evenflow/engine/controller_mapping.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <stdexcept>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::TempFolder;

TEST_CASE("A knob is where its control change says, on its channel or on all", "[engine][MAP-2]")
{
    const ControlMessages knob{.kind = ControlKind::control_change, .number = 21, .channel = 3};
    CHECK(knob.position(MidiMessage::control_change(2, 21, 0)) == 0.0);
    CHECK(knob.position(MidiMessage::control_change(2, 21, 127)) == 1.0);
    CHECK_FALSE(knob.position(MidiMessage::control_change(2, 22, 64)));
    CHECK_FALSE(knob.position(MidiMessage::control_change(3, 21, 64)));
    CHECK_FALSE(knob.position(MidiMessage::note_on(2, 21, 64)));

    const ControlMessages anywhere{.kind = ControlKind::control_change, .number = 21};
    CHECK(anywhere.position(MidiMessage::control_change(9, 21, 127)) == 1.0);
}

TEST_CASE("Notes, bends, pressure and programs are controls too", "[engine][MAP-2]")
{
    const ControlMessages pad{.kind = ControlKind::note, .number = 36};
    CHECK(pad.position(MidiMessage::note_on(0, 36, 127)) == 1.0);
    CHECK(pad.position(MidiMessage::note_on(0, 36, 0)) == 0.0);
    CHECK(pad.position(MidiMessage::note_off(0, 36)) == 0.0);
    CHECK_FALSE(pad.position(MidiMessage::note_on(0, 37, 127)));

    const ControlMessages wheel{.kind = ControlKind::pitch_bend};
    CHECK(wheel.position(MidiMessage::pitch_bend(0, 0)) == 0.0);
    CHECK(wheel.position(MidiMessage::pitch_bend(0, MidiMessage::no_bend)) == 0.5);
    CHECK(wheel.position(MidiMessage::pitch_bend(0, 16'383)) == 1.0);

    const ControlMessages pressure{.kind = ControlKind::channel_pressure};
    CHECK(pressure.position(MidiMessage::channel_pressure(5, 127)) == 1.0);

    const ControlMessages program{.kind = ControlKind::program_change, .number = 4};
    CHECK(program.position(MidiMessage::program_change(0, 4)) == 1.0);
    CHECK_FALSE(program.position(MidiMessage::program_change(0, 5)));
    CHECK_FALSE(program.position(MidiMessage::clock()));
}

namespace {

struct Mapped {
    Project project{"controllers", 1};
    TrackId track = project.add_audio_track("Drums");
    ControllerMappingId knob = project.add_controller_mapping(volume(track));

    static ControllerMapping volume(TrackId track)
    {
        return {.port = "Desk",
                .control = {.number = 21, .channel = 1},
                .destination = TrackVolumeDestination{track},
                .minimum = -60.0,
                .maximum = 0.0};
    }
};

} // namespace

TEST_CASE("A control is mapped to a parameter, changed and removed", "[engine][MAP-1][MAP-5]")
{
    Mapped m;
    REQUIRE(m.project.controller_mappings().size() == 1);
    CHECK(m.project.controller_mappings()[0].id == m.knob);
    CHECK(m.project.controller_mappings()[0].port == "Desk");

    // The same control again moves something else too (MAP-3).
    ControllerMapping pan = Mapped::volume(m.track);
    pan.destination = TrackPanDestination{m.track};
    pan.minimum = 1.0; // upside down
    pan.maximum = -1.0;
    pan.id = m.project.add_controller_mapping(pan);
    CHECK(pan.id != m.knob);
    REQUIRE(m.project.controller_mappings().size() == 2);
    CHECK(m.project.controller_mappings()[1] == pan);

    pan.control = {.kind = ControlKind::pitch_bend};
    pan.passes_on = true;
    m.project.set_controller_mapping(pan);
    CHECK(m.project.controller_mappings()[1] == pan);

    m.project.remove_controller_mapping(m.knob);
    CHECK(m.project.controller_mappings() == std::vector{pan});
    CHECK_THROWS_AS(m.project.remove_controller_mapping(m.knob), std::out_of_range);
    CHECK_THROWS_AS(m.project.set_controller_mapping(Mapped::volume(m.track)), std::out_of_range);
}

TEST_CASE("A mapping that cannot be is refused", "[engine][MAP-2][MAP-5]")
{
    Mapped m;
    const auto refused = [&m](auto change) {
        ControllerMapping mapping = Mapped::volume(m.track);
        change(mapping);
        CHECK_THROWS_AS(m.project.add_controller_mapping(mapping), std::invalid_argument);
    };
    refused([](ControllerMapping& it) { it.port.clear(); });
    refused([](ControllerMapping& it) { it.control.number = 128; });
    refused([](ControllerMapping& it) { it.control.channel = 0; });
    refused([](ControllerMapping& it) { it.control.channel = 17; });
    refused([](ControllerMapping& it) { it.control.kind = ControlKind::pitch_bend; });
    refused([](ControllerMapping& it) { it.maximum = std::numeric_limits<double>::quiet_NaN(); });
    ControllerMapping nowhere = Mapped::volume(TrackId{999});
    CHECK_THROWS_AS(m.project.add_controller_mapping(nowhere), std::out_of_range);
    CHECK(m.project.controller_mappings().size() == 1);
}

TEST_CASE("A mapping goes with its track, comes back with undo, and is not copied",
          "[engine][MAP-3][MAP-11]")
{
    Mapped m;
    const ProjectSnapshot before = m.project.snapshot();
    m.project.duplicate_track(m.track);
    CHECK(m.project.controller_mappings().size() == 1);
    m.project.remove_track(m.track);
    CHECK(m.project.controller_mappings().empty());
    CHECK_FALSE(m.project.snapshot() == before);
    m.project.restore(before);
    REQUIRE(m.project.controller_mappings().size() == 1);
    CHECK(m.project.controller_mappings()[0].id == m.knob);
}

TEST_CASE("Mappings are saved with the Project", "[engine][MAP-4][PRJ-3]")
{
    const TempFolder folder;
    Mapped m;
    ControllerMapping wheel = Mapped::volume(m.track);
    wheel.control = {.kind = ControlKind::pitch_bend};
    wheel.minimum = -std::numeric_limits<double>::infinity(); // silence
    wheel.passes_on = true;
    m.project.add_controller_mapping(wheel);
    const Project opened = read_project_document(project_document(m.project), folder.path());
    CHECK(opened.controller_mappings() == m.project.controller_mappings());
    CHECK(opened.controller_mappings().size() == 2);
}

TEST_CASE("The two halves of 14 bits are one position", "[engine][MAP-2]")
{
    const ControlMessages control{.kind = ControlKind::fine_control_change, .number = 7};
    const auto change = [](std::uint8_t number, std::uint8_t to) {
        return MidiMessage::control_change(0, number, to);
    };
    ControlReader reader;
    CHECK_FALSE(reader.hear(control, change(8, 1)).mine);
    CHECK(reader.hear(control, change(7, 127)).position == 1.0); // it may never send the other
    CHECK(reader.hear(control, change(39, 0)).position == Catch::Approx(127 * 128 / 16383.0));
    // From now on the upper half waits for the lower.
    const ControlReader::Heard upper = reader.hear(control, change(7, 64));
    CHECK(upper.mine);
    CHECK_FALSE(upper.position);
    CHECK_FALSE(reader.wait(0.001));
    CHECK(reader.hear(control, change(39, 1)).position == Catch::Approx(8193 / 16383.0));
    CHECK_FALSE(reader.wait(1.0));
    (void)reader.hear(control, change(7, 0));
    CHECK(reader.wait(0.006) == 0.0);
}

TEST_CASE("How a control picks up and what its steps are is kept", "[engine][MAP-6][MAP-7]")
{
    Mapped m;
    CHECK(m.project.controller_mappings()[0].pick_up == PickUpMode::wait);
    ControllerMapping mapping = m.project.controller_mappings()[0];
    mapping.pick_up = PickUpMode::scale;
    mapping.steps = StepCoding::sign_and_size;
    mapping.step = 0.02;
    m.project.set_controller_mapping(mapping);
    ControllerMapping fine = Mapped::volume(m.track);
    fine.control = {.kind = ControlKind::fine_control_change, .number = 31};
    m.project.add_controller_mapping(fine);
    const TempFolder folder;
    CHECK(read_project_document(project_document(m.project), folder.path()).controller_mappings()
          == m.project.controller_mappings());

    ControllerMapping bad = mapping;
    bad.step = 0.0;
    CHECK_THROWS_AS(m.project.set_controller_mapping(bad), std::invalid_argument);
    bad = mapping;
    bad.control = {.kind = ControlKind::pitch_bend};
    CHECK_THROWS_AS(m.project.set_controller_mapping(bad), std::invalid_argument);
    fine.control.number = 32;
    CHECK_THROWS_AS(m.project.add_controller_mapping(fine), std::invalid_argument);
}

TEST_CASE("No message of a control starts with a byte that is not among its own",
          "[engine][MAP-1][PERF-21]")
{
    for (const ControlKind kind :
         {ControlKind::control_change, ControlKind::fine_control_change, ControlKind::note,
          ControlKind::pitch_bend, ControlKind::channel_pressure, ControlKind::program_change}) {
        for (const int number : {0, 5, 31}) {
            const ControlMessages control{.kind = kind, .number = static_cast<std::uint8_t>(number)};
            for (int data = 0; data < 128; ++data) {
                const auto first = static_cast<std::uint8_t>(data);
                for (const MidiMessage& message :
                     {MidiMessage::control_change(0, first, 1), MidiMessage::note_on(0, first, 1),
                      MidiMessage::note_off(0, first), MidiMessage::pitch_bend(0, data),
                      MidiMessage::channel_pressure(0, first),
                      MidiMessage::program_change(0, first)}) {
                    ControlReader reader;
                    if (reader.hear(control, message).mine) {
                        CHECK(control.can_start_with(message.data1));
                    }
                }
            }
        }
    }
}
