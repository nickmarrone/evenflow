// SPDX-License-Identifier: AGPL-3.0-or-later

// The MIDI port choices the user's settings keep (SYNC-3, SYNC-4): defaults,
// the offset range, and saving to a file of the tests' own.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/midi_port_settings.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::app;
using evenflow::test::TempFolder;

TEST_CASE("A new input port has Track on and everything else is off", "[app][midi][SYNC-4]")
{
    const MidiPortSettings settings;

    const auto input = settings.choice(PortDirection::input, "Keys");
    CHECK(input.track);
    CHECK_FALSE(input.sync);
    CHECK(input.offset_tenths_ms == 0);

    const auto output = settings.choice(PortDirection::output, "Synth");
    CHECK_FALSE(output.track);
    CHECK_FALSE(output.sync);
    CHECK(output.offset_tenths_ms == 0);
    CHECK(settings.entries().empty());
}

TEST_CASE("An input and an output port of one name have their own choices",
          "[app][midi][SYNC-3][SYNC-4]")
{
    MidiPortSettings settings;
    REQUIRE(settings.set_choice(PortDirection::input, "Box", {false, true, 25}));
    REQUIRE(settings.set_choice(PortDirection::output, "Box", {true, false, -40}));

    CHECK(settings.choice(PortDirection::input, "Box") == MidiPortChoice{false, true, 25});
    CHECK(settings.choice(PortDirection::output, "Box") == MidiPortChoice{true, false, -40});
    CHECK(settings.choice(PortDirection::input, "Other").track);
}

TEST_CASE("The offset runs from -100 ms to +100 ms in 0.1 ms steps", "[app][midi][SYNC-3]")
{
    MidiPortSettings settings;
    CHECK(settings.set_choice(PortDirection::output, "A", {false, false, -1000}));
    CHECK(settings.set_choice(PortDirection::output, "A", {false, false, 1000}));
    CHECK_FALSE(settings.set_choice(PortDirection::output, "A", {false, false, 1001}));
    CHECK_FALSE(settings.set_choice(PortDirection::output, "A", {false, false, -1001}));
    CHECK(settings.choice(PortDirection::output, "A").offset_tenths_ms == 1000);
}

TEST_CASE("A choice equal to the default is not kept", "[app][midi][SYNC-4]")
{
    MidiPortSettings settings;
    settings.set_choice(PortDirection::input, "Keys", {false, false, 0});
    CHECK(settings.entries().size() == 1);
    CHECK_FALSE(settings.choice(PortDirection::input, "Keys").track);

    settings.set_choice(PortDirection::input, "Keys", default_midi_port_choice(PortDirection::input));
    CHECK(settings == MidiPortSettings{});

    // Choosing the default for a port never set keeps nothing either.
    CHECK(settings.set_choice(PortDirection::output, "Synth",
                              default_midi_port_choice(PortDirection::output)));
    CHECK(settings.entries().empty());
}

TEST_CASE("A port needs a name without line breaks", "[app][midi][SYNC-4]")
{
    MidiPortSettings settings;
    CHECK_FALSE(settings.set_choice(PortDirection::input, "", {true, true, 0}));
    CHECK_FALSE(settings.set_choice(PortDirection::input, "a\nb", {true, true, 0}));
    CHECK(settings.entries().empty());
}

TEST_CASE("Switches and offsets persist in the settings file", "[app][midi][SYNC-3][SYNC-4]")
{
    MidiPortSettings settings;
    settings.set_choice(PortDirection::input, "Keys\twith tab", {false, true, -1000});
    settings.set_choice(PortDirection::output, "Synth \\ one", {true, true, 123});
    settings.set_choice(PortDirection::output, "Sint\xc3\xa9", {false, true, 0});

    TempFolder folder;
    const auto file = midi_port_settings_file(folder.path() / "nested");
    std::string error;
    REQUIRE(save_midi_port_settings(file, settings, &error));

    const auto loaded = load_midi_port_settings(file, &error);
    REQUIRE(loaded);
    CHECK(*loaded == settings);
    CHECK(loaded->choice(PortDirection::output, "Synth \\ one") == MidiPortChoice{true, true, 123});
}

TEST_CASE("A missing settings file is no error and an invalid one says why",
          "[app][midi][SYNC-4]")
{
    TempFolder folder;
    const auto file = midi_port_settings_file(folder.path());
    std::string error = "x";
    CHECK_FALSE(load_midi_port_settings(file, &error));
    CHECK(error.empty());

    CHECK_FALSE(midi_port_settings_from_text("garbage\n", &error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(midi_port_settings_from_text("evenflow-midi-port-settings\t9\n", &error));
    CHECK_FALSE(midi_port_settings_from_text(
        "evenflow-midi-port-settings\t1\nport\tin\ton\toff\t5000\tKeys\n", &error));
    CHECK_FALSE(midi_port_settings_from_text(
        "evenflow-midi-port-settings\t1\nport\tin\tmaybe\toff\t0\tKeys\n", &error));
}

TEST_CASE("Unknown lines are ignored and a repeated port keeps the first", "[app][midi][SYNC-4]")
{
    const auto settings = midi_port_settings_from_text(
        "evenflow-midi-port-settings\t1\n"
        "future\tthing\n"
        "port\tout\ton\ton\t10\tA\n"
        "port\tout\toff\toff\t20\tA\n");
    REQUIRE(settings);
    CHECK(settings->choice(PortDirection::output, "A") == MidiPortChoice{true, true, 10});
}

TEST_CASE("The engine gets the device's inputs with their Track switches and offsets",
          "[app][midi][SYNC-3][SYNC-4][TRK-10]")
{
    MidiPortSettings settings;
    REQUIRE(settings.set_choice(PortDirection::input, "Pads",
                                {.track = false, .offset_tenths_ms = 15}));
    // An output of the same name has its own switch.
    REQUIRE(settings.set_choice(PortDirection::output, "Keys", {.track = true}));

    const auto ports = evenflow::app::engine_midi_inputs({"Keys", "Pads"}, settings);
    REQUIRE(ports.size() == 2);
    CHECK(ports[0].name == "Keys");
    CHECK(ports[0].track);
    CHECK(ports[1].name == "Pads");
    CHECK_FALSE(ports[1].track);
    CHECK(ports[0].offset_ms == 0.0);
    CHECK(ports[1].offset_ms == 1.5);
    CHECK_FALSE(ports[0].sync);
    CHECK_FALSE(ports[1].sync);

    REQUIRE(settings.set_choice(PortDirection::input, "Keys", {.track = true, .sync = true}));
    CHECK(evenflow::app::engine_midi_inputs({"Keys", "Pads"}, settings)[0].sync);
}

TEST_CASE("At most one input is the clock source", "[app][midi][SYNC-5][SYNC-10]")
{
    MidiPortSettings settings;
    REQUIRE(settings.set_choice(PortDirection::input, "Keys", {.track = true, .sync = true}));
    REQUIRE(settings.set_choice(PortDirection::input, "Pads", {.track = false}));
    REQUIRE(settings.set_choice(PortDirection::output, "Synth", {.sync = true}));
    REQUIRE(settings.set_choice(PortDirection::input, "Pads", {.track = false, .sync = true}));
    CHECK_FALSE(settings.choice(PortDirection::input, "Keys").sync);
    CHECK(settings.choice(PortDirection::input, "Pads").sync);
    CHECK(settings.choice(PortDirection::output, "Synth").sync);
    // "Keys" has its defaults again, so nothing is kept for it.
    CHECK(settings.entries().size() == 2);
}

TEST_CASE("A port is not both the clock source and a clock destination", "[app][midi][SYNC-5]")
{
    MidiPortSettings settings;
    REQUIRE(settings.set_choice(PortDirection::output, "Box", {.sync = true}));
    const MidiPortSettings before = settings;
    CHECK_FALSE(settings.set_choice(PortDirection::input, "Box", {.track = true, .sync = true}));
    CHECK(settings == before);
    REQUIRE(settings.set_choice(PortDirection::output, "Box", {}));
    REQUIRE(settings.set_choice(PortDirection::input, "Box", {.track = true, .sync = true}));
    CHECK_FALSE(settings.set_choice(PortDirection::output, "Box", {.sync = true}));
    CHECK(settings.set_choice(PortDirection::output, "Other", {.sync = true}));
}

TEST_CASE("A file with clock choices that rule each other out keeps the first",
          "[app][midi][SYNC-5]")
{
    const auto settings = midi_port_settings_from_text(
        "evenflow-midi-port-settings\t1\n"
        "port\tout\ton\ton\t10\tBox\n"
        "port\tin\toff\ton\t20\tBox\n"
        "port\tin\ton\ton\t30\tKeys\n"
        "port\tin\ton\ton\t40\tPads\n"
        "port\tout\toff\ton\t50\tPads\n");
    REQUIRE(settings);
    CHECK(settings->choice(PortDirection::output, "Box") == MidiPortChoice{true, true, 10});
    CHECK(settings->choice(PortDirection::input, "Box") == MidiPortChoice{false, false, 20});
    CHECK(settings->choice(PortDirection::input, "Keys") == MidiPortChoice{true, true, 30});
    CHECK(settings->choice(PortDirection::input, "Pads") == MidiPortChoice{true, false, 40});
    CHECK(settings->choice(PortDirection::output, "Pads") == MidiPortChoice{false, true, 50});
}

TEST_CASE("The engine gets the device's outputs with their Sync switches and offsets",
          "[app][midi][SYNC-1][SYNC-3][SYNC-4]")
{
    MidiPortSettings settings;
    REQUIRE(settings.set_choice(PortDirection::output, "Drums",
                                {.sync = true, .offset_tenths_ms = -1000}));
    // An input of the same name has its own switch.
    REQUIRE(settings.set_choice(PortDirection::input, "Synth", {.sync = true}));

    const auto ports = evenflow::app::engine_midi_outputs({"Synth", "Drums"}, settings);
    REQUIRE(ports.size() == 2);
    CHECK(ports[0].name == "Synth");
    CHECK_FALSE(ports[0].sync);
    CHECK(ports[1].name == "Drums");
    CHECK(ports[1].sync);
    CHECK(ports[0].offset_ms == 0.0);
    CHECK(ports[1].offset_ms == -100.0);
}

TEST_CASE("An input is set to MPE, which is kept and told to the engine",
          "[app][midi][MPE-1]")
{
    MidiPortSettings settings;
    CHECK_FALSE(settings.choice(PortDirection::input, "Keys").mpe);
    REQUIRE(settings.set_choice(PortDirection::input, "Keys", {.track = true, .mpe = true}));
    REQUIRE(settings.set_choice(PortDirection::input, "Desk",
                                {.track = true, .remote = true, .mpe = true}));
    const auto read = midi_port_settings_from_text(to_text(settings));
    REQUIRE(read);
    CHECK(*read == settings);
    const auto ports = evenflow::app::engine_midi_inputs({"Keys", "Other"}, *read);
    CHECK(ports[0].mpe);
    CHECK_FALSE(ports[0].remote);
    CHECK_FALSE(ports[1].mpe);
    // An output has no such thing.
    CHECK_FALSE(midi_port_settings_from_text(
        "evenflow-midi-port-settings\t1\nport\tout\toff\toff\t0\tDesk\t-\tmpe\n"));
}

TEST_CASE("Remote is kept, the engine is told of an input's, and an output has its answers",
          "[app][midi][MAP-1][MAP-13][SYNC-4]")
{
    MidiPortSettings settings;
    CHECK_FALSE(settings.choice(PortDirection::input, "Desk").remote);
    REQUIRE(settings.set_choice(PortDirection::input, "Desk", {.track = true, .remote = true}));
    REQUIRE(settings.set_choice(PortDirection::output, "Desk",
                                {.remote = true, .answers = {.filled = 1, .playing = 127}}));
    REQUIRE(settings.set_choice(PortDirection::output, "Synth", {.answers = {.empty = 3}}));
    CHECK_FALSE(settings.set_choice(PortDirection::output, "Keys", {.answers = {.empty = 128}}));

    const auto read = midi_port_settings_from_text(to_text(settings));
    REQUIRE(read);
    CHECK(*read == settings);
    CHECK(read->choice(PortDirection::input, "Desk").remote);
    const auto ports = evenflow::app::engine_midi_inputs({"Desk", "Keys"}, settings);
    CHECK(ports[0].remote);
    CHECK_FALSE(ports[1].remote);

    for (const char* broken : {"remote\t1,2,3", "remote\t1,2,3,4,128", "remote\t1,2,3,4,5,6", "-", "x\t1,2,3,4,5"}) {
        CHECK_FALSE(midi_port_settings_from_text(
            std::string("evenflow-midi-port-settings\t1\nport\tout\toff\toff\t0\tDesk\t") + broken + "\n"));
    }

    // One from before there was the switch.
    const auto old = midi_port_settings_from_text(
        "evenflow-midi-port-settings\t1\nport\tin\toff\toff\t20\tDesk\n");
    REQUIRE(old);
    CHECK(old->choice(PortDirection::input, "Desk") == MidiPortChoice{false, false, 20});
}
