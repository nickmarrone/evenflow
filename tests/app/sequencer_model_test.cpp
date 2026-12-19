// SPDX-License-Identifier: AGPL-3.0-or-later

// The step sequencers of a track and of the Project in the modulation area, their
// steps and their settings (SEQ-1 to SEQ-7), without widgets.

#include "../engine/wav_writer.hpp"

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
using evenflow::engine::TriggerKind;
using evenflow::test::TempFolder;
using SequencerSetting = ModulationModel::SequencerSetting;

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
    const ModulationModel::SequencerView& sequencer(std::size_t n = 0)
    {
        view_ = modulation.view();
        return view_.sequencers.at(n);
    }
    // The values of its steps, in percent, as many as it plays.
    std::vector<long> steps(std::size_t n = 0)
    {
        const auto& settings = sequencer(n).settings();
        std::vector<long> all;
        for (int s = 0; s < settings.count; ++s) {
            all.push_back(std::lround(100.0 * settings.steps[static_cast<std::size_t>(s)]));
        }
        return all;
    }

private:
    ModulationModel::View view_;
};

} // namespace

TEST_CASE("Step sequencers are added to a track and to the Project, and removed",
          "[app][SEQ-1][UI-5]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_step_sequencer(rig.target()).empty());
    CHECK(rig.session.history().undo_name() == "Add Sequencer");
    auto view = rig.modulation.view();
    CHECK(view.lfos.empty());
    CHECK(view.envelopes.empty());
    REQUIRE(view.sequencers.size() == 1);
    CHECK(view.sequencers[0].name == "Sequencer 1");
    CHECK(view.sequencers[0].settings().count == 8);
    CHECK(view.sequencers[0].modulator.trigger.kind == TriggerKind::transport);
    REQUIRE(view.selected);
    CHECK(*view.selected == ModulationSource{view.sequencers[0].id});

    REQUIRE(rig.modulation.add_step_sequencer(rig.the_project()).empty());
    view = rig.modulation.view();
    REQUIRE(view.sequencers.size() == 2);
    CHECK(view.sequencers[0].name == "Project Sequencer 1");

    REQUIRE(rig.modulation.remove_modulator(rig.the_project(), view.sequencers[0].id).empty());
    CHECK(rig.session.history().undo_name() == "Remove Sequencer");
    CHECK(rig.modulation.view().sequencers.size() == 1);
}

TEST_CASE("A stroke drawing steps is one undo step, and a typed value another",
          "[app][SEQ-1][SEQ-7][PRJ-30]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_step_sequencer(rig.target()).empty());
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

    CHECK_FALSE(rig.modulation.set_step(rig.target(), id, 8, 10.0).empty());
    CHECK_FALSE(rig.modulation.set_step(rig.target(), id, -1, 10.0).empty());
}

TEST_CASE("Steps are shifted round, and a shorter list keeps the steps it leaves out",
          "[app][SEQ-1][SEQ-7]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_step_sequencer(rig.target()).empty());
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
    REQUIRE(rig.modulation.add_step_sequencer(rig.target()).empty());
    const auto id = rig.sequencer().id;
    REQUIRE(rig.modulation.set_sequencer(rig.target(), id, SequencerSetting::rate, 100.0).empty());
    CHECK(rig.sequencer().settings().rate_hz == 40.0);
    CHECK_FALSE(rig.sequencer().settings().synced);
    REQUIRE(rig.modulation.set_sequencer_length(rig.target(), id, LfoCycle{.bars = 0, .note = 8})
                .empty());
    CHECK(rig.sequencer().settings().synced);
    CHECK(rig.sequencer().settings().length == LfoCycle{.bars = 0, .note = 8});
    // The rate is kept while synced.
    CHECK(rig.sequencer().settings().rate_hz == 40.0);
    REQUIRE(rig.modulation.set_sequencer_synced(rig.target(), id, false).empty());
    CHECK(rig.session.history().undo_name() == "Unsync Sequencer");

    REQUIRE(rig.modulation
                .set_sequencer_direction(rig.target(), id, StepDirection::there_and_back)
                .empty());
    CHECK(rig.sequencer().settings().direction == StepDirection::there_and_back);
    CHECK(ModulationModel::direction_name(StepDirection::there_and_back) == "There and back");

    REQUIRE(rig.modulation.set_sequencer(rig.target(), id, SequencerSetting::glide, 40.0).empty());
    CHECK(rig.sequencer().settings().glide == Approx(0.4));
    CHECK(rig.session.history().undo_name() == "Change Sequencer Glide");
    REQUIRE(
        rig.modulation.set_sequencer(rig.target(), id, SequencerSetting::randomness, 150.0)
            .empty());
    CHECK(rig.sequencer().settings().randomness == 1.0);
    CHECK(ModulationModel::sequencer_control_value(rig.sequencer().modulator,
                                                   SequencerSetting::randomness)
          == 100.0);

    // Its settings can be mapped from another Modulator, but not from itself.
    REQUIRE(rig.modulation.add_lfo(rig.target()).empty());
    const auto lfo = rig.modulation.view().lfos.at(0).id;
    rig.modulation.start_mapping(ModulationSource{id});
    CHECK_FALSE(rig.modulation.click_sequencer_setting(id, SequencerSetting::glide).empty());
    rig.modulation.start_mapping(ModulationSource{lfo});
    REQUIRE(rig.modulation.click_sequencer_setting(id, SequencerSetting::glide).empty());
    CHECK(rig.sequencer().modulation[1].modulated);

    // An LFO is not a step sequencer.
    CHECK_FALSE(rig.modulation.set_step(rig.target(), lfo, 0, 10.0).empty());
}
