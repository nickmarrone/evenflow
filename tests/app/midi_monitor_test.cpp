// SPDX-License-Identifier: AGPL-3.0-or-later

// What is selected in the Grid decides which MIDI Track is heard live (TRK-11):
// notes come in on the loopback device and leave on the track's MIDI output.

#include "../engine/wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::TempFolder;
using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;

namespace {

constexpr std::uint32_t buffer = 64;

struct Rig {
    Rig()
        : device(engine, AudioFormat{.sample_rate = 48'000.0,
                                     .max_block_frames = buffer,
                                     .output_channels = 2,
                                     .midi_output_ports = 1,
                                     .midi_input_ports = 1})
    {
        set_midi_outputs(engine, {{"Synth"}});
        set_midi_inputs(engine, {{.name = "Keys"}});
        track = session.grid().add_midi_track();
        session.grid().clear_selection();
        session.project().set_track_midi_output(session.project().tracks().at(track).id,
                                                MidiOutputTarget{.port = "Synth", .channel = 1});
        engine.update(session.project());
        device.start();
    }
    ~Rig() { device.stop(); }

    // Whether a note played now is heard on the track.
    bool heard()
    {
        const std::size_t before = device.midi_events(0).size();
        device.send_midi(0, 0, MidiMessage::note_on(0, 60, 100));
        device.send_midi(0, 0, MidiMessage::note_off(0, 60));
        device.step(4 * buffer);
        return device.midi_events(0).size() > before;
    }

    TempFolder scratch;
    TempFolder elsewhere;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    LoopbackDevice device;
    std::size_t track = 0;
};

} // namespace

TEST_CASE("A MIDI Track is heard live while it is selected", "[app][TRK-11][MID-40]")
{
    Rig rig;
    GridModel& grid = rig.session.grid();
    CHECK_FALSE(rig.heard());

    grid.select_track(rig.track);
    CHECK(rig.heard());
    grid.select_track(0); // another track
    CHECK_FALSE(rig.heard());

    // A Slot of the track selects the track too: its chain is the one shown.
    grid.select_slot(rig.track, 0);
    CHECK(rig.heard());
    grid.select_scene(0);
    CHECK_FALSE(rig.heard());

    grid.select_track(rig.track);
    grid.clear_selection();
    CHECK_FALSE(rig.heard());
}

TEST_CASE("The selection of one Project is not heard in the next", "[app][TRK-11]")
{
    Rig rig;
    rig.session.save_as(rig.elsewhere.path() / "Song");
    rig.session.grid().select_track(rig.track);
    REQUIRE(rig.heard());

    // The same Project again: its tracks have the same ids, and none is selected.
    rig.session.open(rig.elsewhere.path() / "Song");
    REQUIRE(rig.session.grid().selection().kind == GridModel::Selection::Kind::none);
    CHECK_FALSE(rig.heard());
    rig.session.grid().select_track(rig.track);
    CHECK(rig.heard());
}
