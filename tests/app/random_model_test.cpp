// SPDX-License-Identifier: AGPL-3.0-or-later

// The random Modulators of a track and of the Project in the modulation area, and
// their settings (RND-1 to RND-8), without widgets.

#include "../engine/wav_writer.hpp"

#include "module_views.hpp"

#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>

using namespace evenflow::app;
using Catch::Approx;
using evenflow::engine::Engine;
using evenflow::engine::LfoCycle;
using evenflow::engine::ModulationSource;
using evenflow::engine::RandomAlgorithm;
using evenflow::test::TempFolder;
using RandomSetting = evenflow::engine::RandomSetting;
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
    evenflow::test::ShownModule<engine::RandomModulator> random(std::size_t n = 0)
    {
        return of_kind<engine::RandomModulator>(modulation.view()).at(n);
    }
};

} // namespace

TEST_CASE("Random Modulators are added to a track and to the Project, and removed",
          "[app][RND-1][UI-5]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(), engine::RandomModulator{}).empty());
    CHECK(rig.session.history().undo_name() == "Add Random");
    auto view = rig.modulation.view();
    CHECK(of_kind<engine::Lfo>(view).empty());
    REQUIRE(of_kind<engine::RandomModulator>(view).size() == 1);
    CHECK(of_kind<engine::RandomModulator>(view)[0].name == "RND 1");
    CHECK(started_by(rig.modulation, of_kind<engine::RandomModulator>(view)[0].id).name
          == "Transport");
    REQUIRE(view.selected);
    CHECK(*view.selected == ModulationSource{of_kind<engine::RandomModulator>(view)[0].id});

    REQUIRE(rig.modulation.add_module(rig.the_project(), engine::RandomModulator{}).empty());
    view = rig.modulation.view();
    REQUIRE(of_kind<engine::RandomModulator>(view).size() == 2);
    CHECK(of_kind<engine::RandomModulator>(view)[0].name == "Project RND 2");
    REQUIRE(rig.modulation
                .remove_modulator(rig.the_project(), of_kind<engine::RandomModulator>(view)[0].id)
                .empty());
    CHECK(rig.session.history().undo_name() == "Remove Random");
    CHECK(of_kind<engine::RandomModulator>(rig.modulation.view()).size() == 1);
}

TEST_CASE("A random Modulator's Algorithm, rate, Glide and Step Size are set",
          "[app][RND-1][RND-2][RND-3][RND-4]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(), engine::RandomModulator{}).empty());
    const auto id = rig.random().id;
    REQUIRE(rig.modulation
                .set_setting(id, RandomSetting::algorithm, static_cast<double>(RandomAlgorithm::hold))
                .empty());
    CHECK(rig.session.history().undo_name() == "Change Random Algorithm");
    CHECK(rig.random().settings().algorithm == RandomAlgorithm::hold);
    CHECK(rig.modulation.setting(rig.random().modulator, RandomSetting::algorithm).shown.choices.at(3)
          == "Hold");
    CHECK(ModulationModel::uses(RandomAlgorithm::hold, RandomSetting::glide));
    CHECK_FALSE(ModulationModel::uses(RandomAlgorithm::drift, RandomSetting::glide));
    CHECK(ModulationModel::uses(RandomAlgorithm::wander, RandomSetting::step_size));
    CHECK_FALSE(ModulationModel::uses(RandomAlgorithm::hold, RandomSetting::step_size));
    CHECK(ModulationModel::uses(RandomAlgorithm::turbulence, engine::ModulatorSetting::level));

    REQUIRE(rig.modulation.set_setting(id, RandomSetting::rate, 100.0).empty());
    CHECK(rig.random().settings().rate_hz == 20.0);
    CHECK_FALSE(rig.random().settings().synced);
    REQUIRE(rig.modulation.set_setting(id, RandomSetting::length, place_of(LfoCycle{.bars = 2}))
                .empty());
    CHECK(rig.random().settings().synced);
    CHECK(rig.random().settings().length == LfoCycle{.bars = 2});
    CHECK(rig.random().settings().rate_hz == 20.0);
    REQUIRE(rig.modulation.set_setting(id, RandomSetting::synced, 0.0).empty());
    CHECK(rig.session.history().undo_name() == "Unsync Random");
    REQUIRE(rig.modulation.set_setting(id, RandomSetting::glide, 0.4).empty());
    CHECK(rig.random().settings().glide == Approx(0.4));
    REQUIRE(rig.modulation.set_setting(id, RandomSetting::step_size, 0.0).empty());
    CHECK(rig.random().settings().step_size == Approx(0.01));
    CHECK(rig.session.history().undo_name() == "Change Random Step Size");

    // Its settings can be mapped from another Modulator, and from itself (TOOL-5).
    REQUIRE(rig.modulation.add_module(rig.target(), engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;
    rig.modulation.start_mapping(ModulationSource{id});
    REQUIRE(rig.modulation.click_setting(id, RandomSetting::glide).empty());
    rig.modulation.start_mapping(ModulationSource{lfo});
    REQUIRE(rig.modulation.click_setting(id, RandomSetting::glide).empty());
    CHECK(rig.modulation.setting(rig.random().modulator, RandomSetting::glide).shown.modulation.modulated);

    // An LFO is not a random Modulator.
    CHECK_FALSE(rig.modulation.reseed(rig.target(), lfo).empty());
}

TEST_CASE("Reseeding gives a new sequence, and undo brings the old one back",
          "[app][RND-8][PRJ-30]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(), engine::RandomModulator{}).empty());
    const auto id = rig.random().id;
    REQUIRE(rig.modulation
                .set_setting(id, RandomSetting::algorithm, static_cast<double>(RandomAlgorithm::wander))
                .empty());
    const auto before = rig.random().settings();
    REQUIRE(rig.modulation.reseed(rig.target(), id).empty());
    CHECK(rig.session.history().undo_name() == "Reseed Random");
    auto after = rig.random().settings();
    CHECK(after.sequence != before.sequence);
    after.sequence = before.sequence;
    CHECK(after == before); // nothing else
    REQUIRE(rig.session.undo());
    CHECK(rig.random().settings() == before);
}
