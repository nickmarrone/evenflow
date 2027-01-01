// SPDX-License-Identifier: AGPL-3.0-or-later

// The step sequencers of a track and of the Project in the modulation area, their
// steps and their settings (SEQ-1 to SEQ-7), without widgets.

#include "../engine/wav_writer.hpp"

#include "module_views.hpp"

#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <string>
#include <vector>

using namespace evenflow::app;
using Catch::Approx;
using evenflow::engine::Engine;
using evenflow::engine::LfoCycle;
using evenflow::engine::ModulationSource;
using evenflow::engine::StepDirection;
using evenflow::test::TempFolder;
using SequencerSetting = evenflow::engine::StepSequencerSetting;
namespace engine = evenflow::engine;
using evenflow::test::of_kind;
using evenflow::test::place_of;
using evenflow::test::started_by;

namespace {

struct Rig {
    TempFolder scratch;
    Engine engine;
    std::chrono::steady_clock::time_point now{};
    ProjectSession session{engine, scratch.path() / "Untitled", {}, [this] { return now; }};
    ModulationModel modulation{session, engine};
    std::size_t track = 0;

    Rig()
    {
        track = session.grid().add_midi_track("Keys");
        session.grid().select_track(track);
    }

    ModulationModel::Target target()
    {
        return {session.generation(), session.project().tracks().at(track).id};
    }
    ModulationModel::Target the_project() { return {session.generation(), std::nullopt}; }
    evenflow::test::ShownModule<engine::StepSequencer> sequencer(std::size_t n = 0)
    {
        return of_kind<engine::StepSequencer>(modulation.view()).at(n);
    }
    // The values of its steps, in percent, as many as it plays.
    std::vector<long> steps(std::size_t n = 0)
    {
        const engine::StepSequencer settings = sequencer(n).settings();
        std::vector<long> all;
        for (int s = 0; s < settings.count; ++s) {
            all.push_back(std::lround(100.0 * settings.steps[static_cast<std::size_t>(s)]));
        }
        return all;
    }
};

} // namespace

TEST_CASE("Step sequencers are added to a track and to the Project, and removed",
          "[app][SEQ-1][UI-5]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(), engine::StepSequencer{}).empty());
    CHECK(rig.session.history().undo_name() == "Add Sequencer");
    auto view = rig.modulation.view();
    CHECK(of_kind<engine::Lfo>(view).empty());
    CHECK(of_kind<engine::Envelope>(view).empty());
    REQUIRE(of_kind<engine::StepSequencer>(view).size() == 1);
    CHECK(of_kind<engine::StepSequencer>(view)[0].name == "SEQ 1");
    CHECK(of_kind<engine::StepSequencer>(view)[0].settings().count == 8);
    CHECK(started_by(rig.modulation, of_kind<engine::StepSequencer>(view)[0].id).name
          == "Transport");
    REQUIRE(view.selected);
    CHECK(*view.selected == ModulationSource{of_kind<engine::StepSequencer>(view)[0].id});

    REQUIRE(rig.modulation.add_module(rig.the_project(), engine::StepSequencer{}).empty());
    view = rig.modulation.view();
    REQUIRE(of_kind<engine::StepSequencer>(view).size() == 2);
    CHECK(of_kind<engine::StepSequencer>(view)[0].name == "Project SEQ 2");

    REQUIRE(rig.modulation
                .remove_modulator(rig.the_project(), of_kind<engine::StepSequencer>(view)[0].id)
                .empty());
    CHECK(rig.session.history().undo_name() == "Remove Sequencer");
    CHECK(of_kind<engine::StepSequencer>(rig.modulation.view()).size() == 1);
}

TEST_CASE("A stroke drawing steps is one undo step, and a typed value another",
          "[app][SEQ-1][SEQ-7][PRJ-30]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(), engine::StepSequencer{}).empty());
    const auto id = rig.sequencer().id;
    const Gesture stroke = Gesture::start();
    for (int step = 0; step < 4; ++step) {
        REQUIRE(rig.modulation.set_step(rig.target(), id, step, 25.0 * step, stroke).empty());
    }
    CHECK(rig.steps() == std::vector<long>{0, 25, 50, 75, 0, 0, 0, 0});
    CHECK(rig.session.history().undo_name() == "Change Sequencer Step");
    REQUIRE(rig.modulation.set_step(rig.target(), id, 7, -250.0).empty()); // clamped
    CHECK(rig.steps().back() == -100);
    REQUIRE(rig.session.undo());
    CHECK(rig.steps() == std::vector<long>{0, 25, 50, 75, 0, 0, 0, 0});
    REQUIRE(rig.session.undo());
    CHECK(rig.steps() == std::vector<long>(8, 0));
    CHECK(rig.session.history().undo_name() == "Add Sequencer");
    REQUIRE(rig.session.redo());
    CHECK(rig.steps() == std::vector<long>{0, 25, 50, 75, 0, 0, 0, 0});

    CHECK_FALSE(rig.modulation.set_step(rig.target(), id, 8, 10.0).empty());
    CHECK_FALSE(rig.modulation.set_step(rig.target(), id, -1, 10.0).empty());
}

TEST_CASE("Steps are shifted round, and a shorter list keeps the steps it leaves out",
          "[app][SEQ-1][SEQ-7]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(), engine::StepSequencer{}).empty());
    const auto id = rig.sequencer().id;
    for (int step = 0; step < 8; ++step) {
        REQUIRE(rig.modulation.set_step(rig.target(), id, step, 10.0 * step).empty());
    }
    REQUIRE(rig.modulation.shift_steps(rig.target(), id, 1).empty());
    CHECK(rig.session.history().undo_name() == "Shift Steps Right");
    CHECK(rig.steps() == std::vector<long>{70, 0, 10, 20, 30, 40, 50, 60});
    REQUIRE(rig.modulation.shift_steps(rig.target(), id, -2).empty());
    CHECK(rig.session.history().undo_name() == "Shift Steps Left");
    CHECK(rig.steps() == std::vector<long>{10, 20, 30, 40, 50, 60, 70, 0});

    REQUIRE(rig.modulation.set_step_count(rig.target(), id, 3).empty());
    CHECK(rig.steps() == std::vector<long>{10, 20, 30});
    // Only the steps it plays shift.
    REQUIRE(rig.modulation.shift_steps(rig.target(), id, 1).empty());
    CHECK(rig.steps() == std::vector<long>{30, 10, 20});
    REQUIRE(rig.modulation.set_step_count(rig.target(), id, 8).empty());
    CHECK(rig.steps() == std::vector<long>{30, 10, 20, 40, 50, 60, 70, 0});
    REQUIRE(rig.modulation.set_step_count(rig.target(), id, 100).empty());
    CHECK(rig.sequencer().settings().count == 64);
    REQUIRE(rig.modulation.set_step_count(rig.target(), id, 0).empty());
    CHECK(rig.sequencer().settings().count == 1);
}

TEST_CASE("A step sequencer's rate, direction, glide and randomness are set",
          "[app][SEQ-2][SEQ-4][SEQ-5][SEQ-6]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(), engine::StepSequencer{}).empty());
    const auto id = rig.sequencer().id;
    REQUIRE(rig.modulation.set_setting(id, SequencerSetting::rate, 100.0).empty());
    CHECK(rig.sequencer().settings().rate_hz == 40.0);
    CHECK_FALSE(rig.sequencer().settings().synced);
    REQUIRE(rig.modulation.set_setting(id, SequencerSetting::length, place_of(LfoCycle{.bars =
        0, .note = 8}))
                .empty());
    CHECK(rig.sequencer().settings().synced);
    CHECK(rig.sequencer().settings().length == LfoCycle{.bars = 0, .note = 8});
    // The rate is kept while synced.
    CHECK(rig.sequencer().settings().rate_hz == 40.0);
    REQUIRE(rig.modulation.set_setting(id, SequencerSetting::synced, 0.0).empty());
    CHECK(rig.session.history().undo_name() == "Unsync Sequencer");

    REQUIRE(rig.modulation
                .set_setting(id, SequencerSetting::direction, static_cast<double>(StepDirection::there_and_back))
                .empty());
    CHECK(rig.sequencer().settings().direction == StepDirection::there_and_back);

    REQUIRE(rig.modulation.set_setting(id, SequencerSetting::glide, 0.4).empty());
    CHECK(rig.sequencer().settings().glide == Approx(0.4));
    CHECK(rig.session.history().undo_name() == "Change Sequencer Glide");
    REQUIRE(
        rig.modulation.set_setting(id, SequencerSetting::randomness, 1.5)
            .empty());
    CHECK(rig.sequencer().settings().randomness == 1.0);

    // Its settings can be mapped from another Modulator, and from itself (TOOL-5).
    REQUIRE(rig.modulation.add_module(rig.target(), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    rig.modulation.start_mapping(ModulationSource{id});
    REQUIRE(rig.modulation.click_setting(id, SequencerSetting::glide).empty());
    rig.modulation.start_mapping(ModulationSource{lfo});
    REQUIRE(rig.modulation.click_setting(id, SequencerSetting::glide).empty());
    CHECK(rig.modulation.setting(rig.sequencer().modulator, SequencerSetting::glide).shown.modulation.modulated);

    // An LFO is not a step sequencer.
    CHECK_FALSE(rig.modulation.set_step(rig.target(), lfo, 0, 10.0).empty());
}
