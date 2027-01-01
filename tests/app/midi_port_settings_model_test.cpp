// SPDX-License-Identifier: AGPL-3.0-or-later

// What the MIDI ports page shows and does (SYNC-3, SYNC-4), with no widgets
// and settings in a folder of the tests' own.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/midi_port_settings_model.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <limits>

using namespace evenflow::app;
using evenflow::test::TempFolder;
using Catch::Matchers::ContainsSubstring;

namespace {

MidiPortSettingsModel make(const TempFolder& folder)
{
    std::string trouble;
    const auto file = midi_port_settings_file(folder.path());
    auto saved = load_midi_port_settings(file, &trouble).value_or(MidiPortSettings{});
    return MidiPortSettingsModel({std::move(saved), file, std::move(trouble)});
}

} // namespace

TEST_CASE("The page lists inputs then outputs with the defaults", "[app][midi][SYNC-3][SYNC-4]")
{
    TempFolder folder;
    auto model = make(folder);
    model.set_ports({"Keys", "Pads"}, {"Synth"});

    const auto rows = model.rows();
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].direction == PortDirection::input);
    CHECK(rows[0].port == "Keys");
    CHECK(rows[0].choice == MidiPortChoice{true, false, 0});
    CHECK(rows[1].choice == MidiPortChoice{true, false, 0});
    CHECK(rows[2].direction == PortDirection::output);
    CHECK(rows[2].choice == MidiPortChoice{false, false, 0});
    CHECK(rows[2].connected);
}

TEST_CASE("Edits are saved at once and hold after a restart", "[app][midi][SYNC-3][SYNC-4]")
{
    TempFolder folder;
    {
        auto model = make(folder);
        model.set_ports({"Keys"}, {"Synth"});
        CHECK(model.set_track(0, false).empty());
        CHECK(model.set_sync(0, true).empty());
        CHECK(model.set_offset_ms(0, -12.34).empty()); // rounds to -12.3 ms
        CHECK(model.set_track(1, true).empty());
        CHECK(model.set_offset_ms(1, 100.0).empty());
    }
    auto again = make(folder);
    again.set_ports({"Keys"}, {"Synth"});
    const auto rows = again.rows();
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].choice == MidiPortChoice{false, true, -123});
    CHECK(rows[1].choice == MidiPortChoice{true, false, 1000});
}

TEST_CASE("An offset outside +-100 ms is refused and changes nothing", "[app][midi][SYNC-3]")
{
    TempFolder folder;
    auto model = make(folder);
    model.set_ports({}, {"Synth"});
    CHECK_FALSE(model.set_offset_ms(0, 100.1).empty());
    CHECK_FALSE(model.set_offset_ms(0, -100.06).empty());
    CHECK_FALSE(model.set_offset_ms(0, std::numeric_limits<double>::infinity()).empty());
    // Far out of range: refused with the range, before any conversion.
    CHECK_THAT(model.set_offset_ms(0, 1e12), ContainsSubstring("-100 ms and +100 ms"));
    CHECK(model.rows()[0].choice.offset_tenths_ms == 0);
    CHECK(model.set_offset_ms(0, -100.04).empty()); // rounds to -100.0
    CHECK(model.rows()[0].choice.offset_tenths_ms == -1000);
}

TEST_CASE("A row that does not exist is refused", "[app][midi][SYNC-4]")
{
    TempFolder folder;
    auto model = make(folder);
    model.set_ports({"Keys"}, {});
    CHECK_FALSE(model.set_track(5, true).empty());
    CHECK_FALSE(model.set_sync(5, true).empty());
    CHECK_FALSE(model.set_offset_ms(5, 1).empty());
}

TEST_CASE("A port that disappears keeps its choices and is listed as not connected",
          "[app][midi][SYNC-4]")
{
    TempFolder folder;
    auto model = make(folder);
    model.set_ports({"Keys"}, {"Synth"});
    model.set_sync(1, true);
    model.set_offset_ms(0, 5);

    model.set_ports({"Pads"}, {});
    auto rows = model.rows();
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].port == "Pads");
    CHECK(rows[0].connected);
    CHECK(rows[1].port == "Keys");
    CHECK_FALSE(rows[1].connected);
    CHECK(rows[1].choice.offset_tenths_ms == 50);
    CHECK(rows[2].port == "Synth");
    CHECK_FALSE(rows[2].connected);

    model.set_ports({"Keys"}, {"Synth"});
    rows = model.rows();
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].connected);
    CHECK(rows[0].choice.offset_tenths_ms == 50);
    CHECK(rows[1].choice.sync);
}

TEST_CASE("A settings file that cannot be read means defaults and says why",
          "[app][midi][SYNC-4]")
{
    TempFolder folder;
    {
        std::ofstream out(midi_port_settings_file(folder.path()), std::ios::binary);
        out << "not settings\n";
    }
    auto model = make(folder);
    CHECK_FALSE(model.load_trouble().empty());
    model.set_ports({"Keys"}, {});
    CHECK(model.rows()[0].choice.track);
}

TEST_CASE("A save that fails is reported, not thrown", "[app][midi][SYNC-4]")
{
    TempFolder folder;
    // The settings "file" is a folder, so it cannot be written.
    const auto blocked = folder.path() / "midi-ports.conf";
    std::filesystem::create_directory(blocked);
    MidiPortSettingsModel model({MidiPortSettings{}, blocked, {}});
    model.set_ports({}, {"Synth"});
    CHECK_FALSE(model.set_sync(0, true).empty());
}

TEST_CASE("Whoever uses the choices is told of every edit", "[app][midi][SYNC-4]")
{
    const TempFolder folder;
    int told = 0;
    MidiPortSettingsModel model(MidiPortSettingsModel::Setup{
        .settings_file = midi_port_settings_file(folder.path()), .changed = [&told] { ++told; }});
    model.set_ports({"Keys"}, {});
    CHECK(model.set_track(0, false).empty());
    CHECK(told == 1);
    // A refused edit changes nothing.
    CHECK_FALSE(model.set_offset_ms(0, 200.0).empty());
    CHECK(told == 1);
}

TEST_CASE("One input gives the clock, and a port never both gives and gets it",
          "[app][midi][SYNC-5][SYNC-10]")
{
    const TempFolder folder;
    auto model = make(folder);
    model.set_ports({"Keys", "Box"}, {"Box"});
    CHECK(model.set_sync(0, true).empty());
    CHECK(model.set_sync(1, true).empty());
    CHECK_FALSE(model.rows()[0].choice.sync);
    CHECK(model.rows()[1].choice.sync);

    CHECK_THAT(model.set_sync(2, true), ContainsSubstring("already gives the clock"));
    CHECK_FALSE(model.rows()[2].choice.sync);
    CHECK(model.set_sync(1, false).empty());
    CHECK(model.set_sync(2, true).empty());
    CHECK_THAT(model.set_sync(1, true), ContainsSubstring("already sends clock"));
    CHECK_FALSE(model.rows()[1].choice.sync);
    // Other edits of the port go on.
    CHECK(model.set_offset_ms(1, 3.0).empty());
}

TEST_CASE("Remote is switched, and what pads get is typed", "[app][midi][MAP-1][MAP-13]")
{
    TempFolder folder;
    auto model = make(folder);
    model.set_ports({"Desk"}, {"Synth"});
    CHECK(model.set_remote(0, true).empty());
    CHECK(model.set_remote(1, true).empty());
    CHECK(model.set_answer(1, &evenflow::app::PadAnswers::playing, "99").empty());
    for (const char* wrong : {"128", "", "-1", "5x"}) {
        CHECK_THAT(model.set_answer(1, &evenflow::app::PadAnswers::playing, wrong),
                   ContainsSubstring("0 to 127"));
    }
    auto again = make(folder);
    again.set_ports({"Desk"}, {"Synth"});
    CHECK(again.rows()[0].choice.remote);
    CHECK(again.rows()[1].choice.remote);
    CHECK(again.rows()[1].choice.answers.playing == 99);
}

TEST_CASE("Only an input is set to MPE", "[app][midi][MPE-1]")
{
    TempFolder folder;
    auto model = make(folder);
    model.set_ports({"Keys"}, {"Synth"});
    CHECK(model.set_mpe(0, true).empty());
    CHECK_THAT(model.set_mpe(1, true), ContainsSubstring("Only an input"));
    CHECK(model.rows()[0].choice.mpe);
    CHECK_FALSE(model.rows()[1].choice.mpe);
}
