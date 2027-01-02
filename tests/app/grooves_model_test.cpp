// SPDX-License-Identifier: AGPL-3.0-or-later

// Which grooves there are, removing one, and the Project's amount of them (GRV-2, GRV-4, GRV-8).

#include "../engine/wav_writer.hpp"
#include "plugin_test_support.hpp"

#include <evenflow/app/grooves_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/groove_file.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

using Catch::Approx;
using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::TempFolder;
using From = GroovesModel::From;

namespace {

Groove groove_of_mine(const std::string& name, Tick move = 3'000)
{
    return {.name = name, .steps = {{}, {.move = move}, {}, {.move = move}}};
}

struct Rig {
    TempFolder files;
    std::filesystem::path folder = files.path() / "Grooves";
    Engine engine;
    EditLock lock;
    ProjectSession session{engine, files.path() / "Untitled"};
    LoopbackDevice device{engine, {.sample_rate = 48'000.0,
                                   .max_block_frames = 64,
                                   .input_channels = 0,
                                   .output_channels = 2}};
    GroovesModel grooves{session, engine};
    TrackId track = session.project().add_midi_track("Keys");

    Rig() { grooves.set_folder(folder); }
    Project& project() { return session.project(); }
    // A clip that plays with it.
    ClipId clip_with(const Groove& groove, std::size_t scene)
    {
        const ClipId clip = project().create_midi_clip(track, scene).id;
        project().set_clip_groove(clip, GrooveUse{.groove = project().add_groove(groove)});
        return clip;
    }
    [[nodiscard]] bool has_groove(ClipId clip)
    {
        return project().find_clip(clip)->midi->groove.has_value();
    }
    // The labels of those that are not Evenflow's.
    [[nodiscard]] std::vector<std::string> labels() const
    {
        std::vector<std::string> all;
        for (const auto& each : grooves.choices()) {
            if (each.from != From::evenflow) {
                all.push_back(each.label());
            }
        }
        return all;
    }
    [[nodiscard]] GroovesModel::Choice choice(const std::string& label) const
    {
        const auto all = grooves.choices();
        const auto found = std::ranges::find(all, label, &GroovesModel::Choice::label);
        REQUIRE(found != all.end());
        return *found;
    }
};

} // namespace

TEST_CASE("Two grooves of one name are both to choose", "[app][GRV-2]")
{
    Rig rig;
    write_groove_file(rig.folder, groove_of_mine("MIDI clip 1-16"));
    // The same one, copied into the Project to be used, is listed once.
    (void)rig.clip_with(groove_of_mine("MIDI clip 1-16"), 0);
    CHECK(rig.labels() == std::vector<std::string>{"MIDI clip 1-16"});
    // But this came with a Project from elsewhere.
    const ClipId other = rig.clip_with(groove_of_mine("MIDI clip 1-16", -2'000), 1);
    CHECK(rig.labels()
          == std::vector<std::string>{"MIDI clip 1-16", "MIDI clip 1-16 (this Project)"});
    const auto its = rig.choice("MIDI clip 1-16 (this Project)");
    CHECK(its.from == From::project);
    CHECK(its.groove.steps[1].move == -2'000);
    CHECK(its.is(*rig.project().groove(rig.project().find_clip(other)->midi->groove->groove)));
}

TEST_CASE("A groove of the user's is removed, and clips play without it", "[app][GRV-8][PRJ-30]")
{
    Rig rig;
    write_groove_file(rig.folder, groove_of_mine("Mine"));
    write_groove_file(rig.folder, groove_of_mine("Another"));
    const ClipId one = rig.clip_with(groove_of_mine("Mine"), 0);
    const ClipId two = rig.clip_with(groove_of_mine("Mine"), 1);
    const ClipId kept = rig.clip_with(groove_of_mine("Another"), 2);
    (void)rig.session.editor().edit("Set Up", [] {});
    const auto mine = rig.choice("Mine");

    CHECK(rig.grooves.question(mine)
          == "2 clips of this Project play with it, and then play without. An undo does not bring "
             "its file back.");
    CHECK(rig.grooves.remove(mine).empty());
    CHECK(rig.labels() == std::vector<std::string>{"Another"});
    CHECK_FALSE(std::filesystem::exists(rig.folder / "Mine.json"));
    CHECK_FALSE(rig.has_groove(one));
    CHECK_FALSE(rig.has_groove(two));
    CHECK(rig.has_groove(kept));

    // The Project has it again, in one step. Its file is gone.
    CHECK(rig.session.editor().history().undo_name() == "Remove Groove");
    REQUIRE(rig.session.undo());
    CHECK(rig.has_groove(one));
    CHECK(rig.has_groove(two));
    CHECK(rig.labels() == std::vector<std::string>{"Another", "Mine (this Project)"});
    CHECK(rig.grooves.question(rig.choice("Mine (this Project)"))
          == "2 clips of this Project play with it, and then play without.");
}

TEST_CASE("Nothing is asked where an undo brings all back", "[app][GRV-8]")
{
    Rig rig;
    (void)rig.project().add_groove(groove_of_mine("Spare"));
    write_groove_file(rig.folder, groove_of_mine("Mine"));
    CHECK(rig.grooves.question(rig.choice("Spare (this Project)")).empty());
    CHECK(rig.grooves.question(rig.choice("Mine")) == "An undo does not bring its file back.");
}

TEST_CASE("What cannot be removed stays as it is", "[app][GRV-8][FRZ-4][UI-110]")
{
    Rig rig;
    SECTION("a groove of Evenflow")
    {
        const auto swing = rig.grooves.choices().front();
        REQUIRE(swing.from == From::evenflow);
        CHECK_FALSE(GroovesModel::can_remove(swing));
        CHECK(rig.grooves.remove(swing) == "The grooves of Evenflow stay.");
        CHECK(rig.grooves.choices().front() == swing);
    }
    SECTION("one that a frozen track plays with")
    {
        write_groove_file(rig.folder, groove_of_mine("Mine"));
        const ClipId clip = rig.clip_with(groove_of_mine("Mine"), 0);
        (void)rig.project().set_instrument(
            rig.track, evenflow::test::found_plugin(evenflow::test_plugins::Kind::recorder_instrument));
        const auto file = rig.files.write(
            "rendered.wav",
            evenflow::test::float_wav_file(48'000, {std::vector<float>(48'000, 0.1F)}));
        rig.project().freeze(rig.track, {{.file = file, .in_slot = clip, .length = 48'000}});
        // What a refused edit goes back to.
        (void)rig.session.editor().edit("Set Up", [] {});
        CHECK(rig.grooves.remove(rig.choice("Mine")).starts_with("The track is frozen."));
        CHECK(rig.has_groove(clip));
        CHECK(std::filesystem::exists(rig.folder / "Mine.json"));
    }
    SECTION("any while Lock is on")
    {
        write_groove_file(rig.folder, groove_of_mine("Mine"));
        const auto mine = rig.choice("Mine");
        rig.session.edit_lock().set(true);
        CHECK(rig.grooves.remove(mine) == EditLock::message);
        CHECK(std::filesystem::exists(rig.folder / "Mine.json"));
    }
}

TEST_CASE("The amount of groove shows what moves it, and is taken over by hand",
          "[app][GRV-4][AUT-9][AUT-10]")
{
    Rig rig;
    rig.project().set_automation(GrooveAmountDestination{}, {{.tick = 0, .value = 0.5}});
    (void)rig.session.editor().edit("Automation", [] {});
    rig.engine.update(rig.project());
    rig.grooves.set_amount(0.9); // the Lane rests
    CHECK(rig.grooves.heard_amount() == 0.9);
    rig.engine.transport().play();
    rig.device.step(4'800);
    CHECK(rig.grooves.amount() == 0.9);
    CHECK(rig.grooves.amount_modulation().automated);
    CHECK(rig.grooves.heard_amount() == Approx(0.5));

    rig.grooves.set_amount(1.2);
    rig.device.step(4'800);
    CHECK(rig.grooves.amount() == 0.9); // the Project's stays
    CHECK(rig.grooves.amount_modulation().held);
    CHECK(rig.grooves.heard_amount() == Approx(1.2));
    rig.engine.controllers().release(GrooveAmountDestination{});
    rig.device.step(4'800);
    CHECK(rig.grooves.heard_amount() == Approx(0.5));
}
