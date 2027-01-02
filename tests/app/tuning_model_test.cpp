// SPDX-License-Identifier: AGPL-3.0-or-later

// What the window Tuning shows and does (SCL-3, SCL-6), and the browser's Tunings (BRW-1, BRW-6).

#include "../engine/wav_writer.hpp"

#include <evenflow/app/browser_model.hpp>
#include <evenflow/app/project_models.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/tuning_model.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/engine.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
using evenflow::test::TempFolder;
using Section = BrowserModel::Section;
using At = BrowserModel::Place::Kind;

namespace {

struct Rig {
    TempFolder files;
    engine::Engine engine;
    ProjectSession session{engine, files.path() / "Untitled"};
    PluginCatalog catalog;
    ProjectModels models{session, engine, catalog, files.path() / "Settings"};
    OpenProjectModels& open = models.open();
    TuningModel& tunings = models.tunings;
    engine::TrackId keys{};

    Rig()
    {
        open.grid.add_midi_track();
        for (const engine::Track& track : project().tracks()) {
            if (track.kind == engine::TrackKind::midi) {
                keys = track.id;
            }
        }
    }
    std::filesystem::path write(const std::string& name, const std::string& text) const
    {
        const auto file = files.path() / "Downloads" / name;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
        return file;
    }
    engine::Project& project() { return session.project(); }
    // Of the Project, and of the MIDI Track.
    [[nodiscard]] TuningModel::Row row(bool of_track) const
    {
        const auto rows = tunings.rows();
        REQUIRE(rows.size() == 2);
        return rows[of_track ? 1 : 0];
    }
};

constexpr const char* fives = "Fives\n5\n240.\n480.\n720.\n960.\n2/1\n";

} // namespace

TEST_CASE("A tuning is loaded, kept for other Projects and chosen for a track", "[app][SCL-3]")
{
    Rig rig;
    CHECK(rig.row(false).name == "The Project");
    CHECK_FALSE(rig.row(false).scale);
    CHECK(rig.row(true).as_project);
    CHECK(rig.tunings.names().empty());

    const auto file = rig.write("fives.SCL", fives);
    REQUIRE(rig.tunings.load({}, file) == "");
    CHECK(rig.tunings.names() == std::vector<std::string>{"fives"});
    CHECK(rig.row(false).scale == "fives");
    CHECK(rig.row(false).about == "5 notes, C is 261.626 Hz");
    CHECK(rig.project().tuning().settings().scale->text == fives);
    CHECK(rig.row(true).scale == "fives"); // the Project's

    std::filesystem::remove(file); // the user's own folder has it
    REQUIRE(rig.tunings.choose_equal({}) == "");
    CHECK(rig.row(false).about == "12 notes to the octave");
    REQUIRE(rig.tunings.choose(rig.keys, "fives") == "");
    CHECK_FALSE(rig.row(true).as_project);
    CHECK(rig.row(true).scale == "fives");

    // A mapping for it, one by itself, and what is no tuning.
    const auto map = rig.write("few.kbm", "0\n60\n62\n60\n60\n300.\n0\n");
    REQUIRE(rig.tunings.load(rig.keys, map) == "");
    CHECK(rig.row(true).about == "5 notes, C is 300.000 Hz, keys by few");
    CHECK(rig.tunings.load({}, map)
          == "few.kbm is a keyboard mapping: choose a scale for it first.");
    CHECK(rig.tunings.load({}, rig.write("bad.scl", "Bad\n2\n3/2\n"))
          == "bad.scl was not loaded: Line 4: the file ends before all its notes are there.");
    CHECK_FALSE(rig.row(false).scale);
    CHECK_FALSE(rig.tunings.load({}, rig.write("song.mid", "x")).empty());
    CHECK(rig.tunings.names() == std::vector<std::string>{"fives"});

    REQUIRE(rig.session.undo());
    CHECK(rig.row(true).about == "5 notes, C is 261.626 Hz");
    REQUIRE(rig.tunings.choose_project(rig.keys) == "");
    CHECK(rig.row(true).as_project);
}

TEST_CASE("One's own tunings are renamed and taken away, and a Project keeps its own",
          "[app][DEV-10][SCL-3]")
{
    Rig rig;
    (void)rig.write("fives.kbm", "0\n60\n62\n60\n60\n300.\n0\n"); // beside the scale
    REQUIRE(rig.tunings.load({}, rig.write("fives.scl", fives)) == "");
    REQUIRE(rig.tunings.load(rig.keys, rig.write("other.scl", fives)) == "");
    const std::string about = "5 notes, C is 300.000 Hz, keys by fives";
    REQUIRE(rig.row(false).about == about);
    const auto before = rig.tunings.version();

    CHECK_FALSE(rig.tunings.rename("fives", "other").empty());
    CHECK_FALSE(rig.tunings.rename("fives", "a/b").empty());
    REQUIRE(rig.tunings.rename("fives", "Slendro") == "");
    CHECK(rig.tunings.version() > before);
    CHECK(rig.tunings.names() == std::vector<std::string>{"Slendro", "other"});
    CHECK(rig.row(false).scale == "fives"); // the Project's copy
    // Its mapping went with it.
    REQUIRE(rig.tunings.choose(rig.keys, "Slendro") == "");
    CHECK(rig.row(true).scale == "Slendro");
    CHECK(rig.row(true).about.starts_with("5 notes, C is 300.000 Hz"));

    const auto remove = [](const std::filesystem::path& file) {
        return std::filesystem::remove(file);
    };
    REQUIRE(rig.tunings.remove("Slendro", remove) == "");
    CHECK(rig.tunings.names() == std::vector<std::string>{"other"});
    CHECK(rig.row(true).scale == "Slendro");
    CHECK_FALSE(rig.tunings.remove("Slendro", remove).empty());
    // Nor is its mapping left for the next of that name.
    REQUIRE(rig.tunings.rename("other", "Slendro") == "");
    REQUIRE(rig.tunings.choose({}, "Slendro") == "");
    CHECK(rig.row(false).about == "5 notes, C is 261.626 Hz");
}

TEST_CASE("One reference moves all tunings of the Project", "[app][SCL-3]")
{
    Rig rig;
    REQUIRE(rig.tunings.load(rig.keys, rig.write("fives.scl", fives)) == "");
    const std::size_t steps = rig.session.history().size();
    REQUIRE(rig.tunings.set_reference(300.0) == "");
    CHECK(rig.tunings.reference() == 400.0);
    CHECK(rig.project().track(rig.keys).tuning->settings().reference_hz == 400.0);
    CHECK(rig.session.history().size() == steps + 1);
    REQUIRE(rig.tunings.set_reference(400.0) == "");
    CHECK(rig.session.history().size() == steps + 1); // nothing changed
}

TEST_CASE("It is said what takes no tunings, until it is tuned by pitch bend", "[app][SCL-6]")
{
    Rig rig;
    rig.project().rename_track(rig.keys, "Pad");
    rig.project().set_track_midi_output(rig.keys, engine::MidiOutputTarget{.port = "Synth"});
    CHECK(rig.row(true).warning.empty()); // there is no tuning yet
    CHECK(rig.row(true).can_bend);
    REQUIRE(rig.tunings.set_reference(432.0) == "");
    CHECK(rig.row(true).warning == "The MIDI output of Pad takes no tunings.");
    REQUIRE(rig.tunings.set_bend_range(rig.keys, 2.0) == "");
    CHECK(rig.row(true).warning.empty());
    CHECK(rig.row(true).bend_range == 2.0);
    REQUIRE(rig.tunings.set_bend_range(rig.keys, std::nullopt) == "");
    // A pitch and gate device plays any pitch.
    rig.project().set_track_midi_output(rig.keys, std::nullopt);
    (void)rig.project().add_device(rig.keys, engine::PitchGateDevice{});
    CHECK(rig.row(true).warning.empty());
    CHECK_FALSE(rig.row(true).can_bend);
}

TEST_CASE("The browser has the user's tunings, for MIDI Tracks", "[app][BRW-1][BRW-6]")
{
    Rig rig;
    REQUIRE(rig.tunings.load({}, rig.write("fives.scl", fives)) == "");
    rig.open.grid.add_audio_track();
    BrowserLibrary library{rig.files.path() / "Settings"};
    BrowserModel browser{library, rig.models};
    browser.show(Section::tunings);
    REQUIRE(browser.size() == 1);
    const BrowserModel::Item item = browser.item(0);
    CHECK(item.name == "fives");
    for (std::size_t n = 0; n < rig.project().tracks().size(); ++n) {
        const engine::Track& track = rig.project().tracks()[n];
        const bool midi = track.kind == engine::TrackKind::midi;
        CHECK(browser.refused(item, {.kind = At::track, .track = n}).empty() == midi);
        if (midi) {
            CHECK(browser.put(item, {.kind = At::track, .track = n}) == "");
        }
    }
    CHECK_FALSE(browser.refused(item, {.kind = At::free}).empty());
    CHECK(rig.project().track(rig.keys).tuning->settings().scale->name == "fives");
}
