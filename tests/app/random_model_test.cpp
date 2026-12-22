// SPDX-License-Identifier: AGPL-3.0-or-later

// The random Modulators of a track and of the Project in the modulation area, and
// their settings (RND-1 to RND-8), without widgets.

#include "../engine/wav_writer.hpp"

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
using evenflow::engine::RandomCharacter;
using evenflow::test::TempFolder;
using RandomSetting = ModulationModel::RandomSetting;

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
    const ModulationModel::RandomView& random(std::size_t n = 0)
    {
        view_ = modulation.view();
        return view_.randoms.at(n);
    }

private:
    ModulationModel::View view_;
};

} // namespace

TEST_CASE("Random Modulators are added to a track and to the Project, and removed",
          "[app][RND-1][UI-5]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_random(rig.target()).empty());
    CHECK(rig.session.history().undo_name() == "Add Random");
    auto view = rig.modulation.view();
    CHECK(view.lfos.empty());
    REQUIRE(view.randoms.size() == 1);
    CHECK(view.randoms[0].name == "Random 1");
    CHECK(view.randoms[0].trigger_name == "Transport");
    REQUIRE(view.selected);
    CHECK(*view.selected == ModulationSource{view.randoms[0].id});

    REQUIRE(rig.modulation.add_random(rig.the_project()).empty());
    view = rig.modulation.view();
    REQUIRE(view.randoms.size() == 2);
    CHECK(view.randoms[0].name == "Project Random 1");
    REQUIRE(rig.modulation.remove_modulator(rig.the_project(), view.randoms[0].id).empty());
    CHECK(rig.session.history().undo_name() == "Remove Random");
    CHECK(rig.modulation.view().randoms.size() == 1);
}

TEST_CASE("A random Modulator's Character, rate, Glide and Step Size are set",
          "[app][RND-1][RND-2][RND-3][RND-4]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_random(rig.target()).empty());
    const auto id = rig.random().id;
    REQUIRE(rig.modulation.set_random_character(rig.target(), id, RandomCharacter::hold).empty());
    CHECK(rig.session.history().undo_name() == "Change Random Character");
    CHECK(rig.random().settings().character == RandomCharacter::hold);
    CHECK(ModulationModel::character_name(RandomCharacter::hold) == "Hold");
    CHECK(ModulationModel::uses(RandomCharacter::hold, RandomSetting::glide));
    CHECK_FALSE(ModulationModel::uses(RandomCharacter::drift, RandomSetting::glide));
    CHECK(ModulationModel::uses(RandomCharacter::wander, RandomSetting::step_size));
    CHECK_FALSE(ModulationModel::uses(RandomCharacter::hold, RandomSetting::step_size));
    CHECK(ModulationModel::uses(RandomCharacter::turbulence, RandomSetting::level));

    REQUIRE(rig.modulation.set_random(rig.target(), id, RandomSetting::rate, 100.0).empty());
    CHECK(rig.random().settings().rate_hz == 20.0);
    CHECK_FALSE(rig.random().settings().synced);
    REQUIRE(rig.modulation.set_random_length(rig.target(), id, LfoCycle{.bars = 2}).empty());
    CHECK(rig.random().settings().synced);
    CHECK(rig.random().settings().length == LfoCycle{.bars = 2});
    CHECK(rig.random().settings().rate_hz == 20.0);
    REQUIRE(rig.modulation.set_random_synced(rig.target(), id, false).empty());
    CHECK(rig.session.history().undo_name() == "Unsync Random");
    REQUIRE(rig.modulation.set_random(rig.target(), id, RandomSetting::glide, 40.0).empty());
    CHECK(rig.random().settings().glide == Approx(0.4));
    REQUIRE(rig.modulation.set_random(rig.target(), id, RandomSetting::step_size, 0.0).empty());
    CHECK(rig.random().settings().step_size == Approx(0.01));
    CHECK(rig.session.history().undo_name() == "Change Random Step Size");

    // Its settings can be mapped from another Modulator, but not from itself.
    REQUIRE(rig.modulation.add_lfo(rig.target()).empty());
    const auto lfo = rig.modulation.view().lfos.at(0).id;
    rig.modulation.start_mapping(ModulationSource{id});
    CHECK_FALSE(rig.modulation.click_random_setting(id, RandomSetting::glide).empty());
    rig.modulation.start_mapping(ModulationSource{lfo});
    REQUIRE(rig.modulation.click_random_setting(id, RandomSetting::glide).empty());
    CHECK(rig.random().modulation[1].modulated);

    // An LFO is not a random Modulator.
    CHECK_FALSE(rig.modulation.reseed(rig.target(), lfo).empty());
}

TEST_CASE("Reseeding gives a new sequence, and undo brings the old one back",
          "[app][RND-8][PRJ-30]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_random(rig.target()).empty());
    const auto id = rig.random().id;
    REQUIRE(rig.modulation.set_random_character(rig.target(), id, RandomCharacter::wander).empty());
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
