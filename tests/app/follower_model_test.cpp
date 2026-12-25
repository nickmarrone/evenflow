// SPDX-License-Identifier: AGPL-3.0-or-later

// The followers of a track and of the Project in the modulation area, what they
// listen to and their settings (FOL-1 to FOL-6), and how late each Amount is
// (FOL-7, FOL-8, UI-37), without widgets.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/control_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <string>

using namespace evenflow::app;
using Catch::Approx;
using evenflow::engine::AudioFormat;
using evenflow::engine::CompressorSetting;
using evenflow::engine::EffectDevice;
using evenflow::engine::EffectKind;
using evenflow::engine::EffectSettingDestination;
using evenflow::engine::Engine;
using evenflow::engine::FollowerDetect;
using evenflow::engine::FollowerSetting;
using evenflow::engine::LookAheadChoice;
using evenflow::engine::ModulationSource;
using evenflow::engine::ModulatorSetting;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::TapPoint;
using evenflow::engine::TrackVolumeDestination;
using evenflow::test::TempFolder;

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
        track = session.grid().add_audio_track("Bass");
        session.grid().select_track(track);
    }

    evenflow::engine::TrackId track_id() { return session.project().tracks().at(track).id; }
    ModulationModel::Target target() { return {session.generation(), track_id()}; }
    ModulationModel::Target the_project() { return {session.generation(), std::nullopt}; }
    const ModulationModel::FollowerView& follower(std::size_t n = 0)
    {
        view_ = modulation.view();
        return view_.followers.at(n);
    }

private:
    ModulationModel::View view_;
};

} // namespace

TEST_CASE("Followers are added to a track and to the Project, and removed",
          "[app][FOL-1][UI-5]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_follower(rig.target()).empty());
    CHECK(rig.session.history().undo_name() == "Add Follower");
    auto view = rig.modulation.view();
    CHECK(view.lfos.empty());
    CHECK(view.sequencers.empty());
    REQUIRE(view.followers.size() == 1);
    CHECK(view.followers[0].name == "FOL 1");
    CHECK(view.followers[0].source_name == "Own track");
    CHECK(view.followers[0].settings().tap == TapPoint::before_effects);
    REQUIRE(view.selected);
    CHECK(*view.selected == ModulationSource{view.followers[0].id});

    REQUIRE(rig.modulation.add_follower(rig.the_project()).empty());
    view = rig.modulation.view();
    REQUIRE(view.followers.size() == 2);
    CHECK(view.followers[0].name == "Project FOL 2");
    CHECK(view.followers[0].source_name == "Main");

    REQUIRE(rig.modulation.remove_modulator(rig.the_project(), view.followers[0].id).empty());
    CHECK(rig.session.history().undo_name() == "Remove Follower");
    CHECK(rig.modulation.view().followers.size() == 1);
}

TEST_CASE("A follower listens to any track, or Main, at any tap point", "[app][FOL-1]")
{
    Rig rig;
    const std::size_t kick = rig.session.grid().add_audio_track("Kick");
    rig.session.grid().select_track(rig.track);
    REQUIRE(rig.modulation.add_follower(rig.target()).empty());
    const auto id = rig.follower().id;

    const auto sources = rig.modulation.follower_sources();
    REQUIRE(sources.size() == rig.session.project().tracks().size() + 1);
    CHECK(sources[0].name == "Main");
    CHECK(sources[0].id == evenflow::engine::main_track);
    CHECK(sources[kick + 1].name == "Kick");

    const auto kick_id = rig.session.project().tracks().at(kick).id;
    REQUIRE(rig.modulation.set_follower_source(rig.target(), id, kick_id).empty());
    CHECK(rig.session.history().undo_name() == "Change What It Follows");
    CHECK(rig.follower().source_name == "Kick");
    REQUIRE(rig.modulation.set_follower_tap(rig.target(), id, TapPoint::after_strip).empty());
    CHECK(rig.session.history().undo_name() == "Change Follower Tap Point");
    CHECK(rig.follower().settings().tap == TapPoint::after_strip);

    REQUIRE(rig.modulation.set_follower_source(rig.target(), id, evenflow::engine::main_track)
                .empty());
    CHECK(rig.follower().source_name == "Main");
    REQUIRE(rig.modulation.set_follower_source(rig.target(), id, std::nullopt).empty());
    CHECK(rig.follower().source_name == "Own track");

    CHECK(rig.modulation.set_follower_source(rig.target(), id, evenflow::engine::TrackId{999999})
          == "That track is no longer in the Project.");
}

TEST_CASE("A follower's settings are set from their controls", "[app][FOL-2][FOL-3][FOL-4][FOL-5]"
                                                                "[FOL-6]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_follower(rig.target()).empty());
    const auto id = rig.follower().id;

    REQUIRE(rig.modulation.set_follower(rig.target(), id, FollowerSetting::gain, 12.0).empty());
    CHECK(rig.session.history().undo_name() == "Change Follower Gain");
    CHECK(rig.follower().settings().gain_db == 12.0);
    // Clamped to its control.
    REQUIRE(rig.modulation.set_follower(rig.target(), id, FollowerSetting::rise, 9.0).empty());
    CHECK(rig.follower().settings().rise_s == 5.0);
    CHECK(ModulationModel::follower_control(FollowerSetting::fall).max == 5.0);

    // A switch is 0 or 1, a list's item from 0.
    REQUIRE(rig.modulation.set_follower(rig.target(), id, FollowerSetting::low_cut, 1.0).empty());
    CHECK(rig.follower().settings().low_cut);
    REQUIRE(rig.modulation.set_follower(rig.target(), id, FollowerSetting::detect, 1.0).empty());
    CHECK(rig.follower().settings().detect == FollowerDetect::rms);
    CHECK(ModulationModel::follower_choices(FollowerSetting::detect)
          == std::vector<std::string>{"Peak", "RMS"});
    CHECK(ModulationModel::follower_choices(FollowerSetting::scale)
          == std::vector<std::string>{"Linear", "Decibels"});

    // Level and Bias in percent.
    CHECK(ModulationModel::follower_control(ModulatorSetting::bias).min == -100.0);
    REQUIRE(
        rig.modulation.set_follower(rig.target(), id, ModulatorSetting::level, 50.0).empty());
    CHECK(rig.follower().modulator.level == Approx(0.5));
    CHECK(ModulationModel::follower_control_value(rig.follower().modulator,
                                                  ModulatorSetting::level)
          == Approx(50.0));
    CHECK(ControlModel(ModulationModel::follower_control(ModulatorSetting::level)).display(50.0)
          == "50%");

    // A delay's note syncs it; a time in seconds unsyncs it (FOL-6).
    REQUIRE(
        rig.modulation.set_follower(rig.target(), id, FollowerSetting::delay_note, 3.0).empty());
    CHECK(rig.follower().settings().delay_synced);
    REQUIRE(rig.modulation.set_follower(rig.target(), id, FollowerSetting::delay, 0.25).empty());
    CHECK_FALSE(rig.follower().settings().delay_synced);
    CHECK(rig.follower().settings().delay_s == 0.25);

    rig.session.undo();
    CHECK(rig.follower().settings().delay_synced);
}

TEST_CASE("An Amount says how late it is", "[app][FOL-7][FOL-8][UI-37]")
{
    Rig rig;
    const std::size_t kick = rig.session.grid().add_audio_track("Kick");
    rig.session.grid().select_track(rig.track);
    REQUIRE(rig.modulation.add_follower(rig.target()).empty());
    const auto id = rig.follower().id;
    evenflow::engine::Project& project = rig.session.project();
    const auto kick_id = project.tracks().at(kick).id;
    // Bass follows Kick after its effects, which end with a compressor that looks
    // 10 ms ahead.
    const auto late = project.add_device(kick_id, EffectDevice::of(EffectKind::compressor));
    project.set_effect_setting(kick_id, late, CompressorSetting::ratio, 1.0);
    project.set_effect_setting(kick_id, late, CompressorSetting::look_ahead,
                               static_cast<double>(LookAheadChoice::count - 1));
    REQUIRE(rig.modulation.set_follower_source(rig.target(), id, kick_id).empty());
    REQUIRE(rig.modulation.set_follower_tap(rig.target(), id, TapPoint::after_effects).empty());
    // Bass's volume waits for it; a compressor on Bass, ahead of the delay that
    // lines Bass up with Kick, cannot.
    const auto volume = project.add_offset(id, TrackVolumeDestination{rig.track_id()}, 0.5);
    const auto moved =
        project.add_device(rig.track_id(), EffectDevice::of(EffectKind::compressor));
    const auto threshold = project.add_offset(
        id, EffectSettingDestination{moved, CompressorSetting::threshold}, 0.5);

    OfflineRenderer renderer(rig.engine, AudioFormat{.sample_rate = 48000.0,
                                                     .max_block_frames = 64,
                                                     .output_channels = 2});
    const auto lateness = [&](evenflow::engine::AmountId amount) {
        rig.engine.update(project);
        (void)renderer.render(64);
        for (const auto& shown : rig.modulation.view().amounts) {
            if (shown.id == amount) {
                return shown.lateness;
            }
        }
        return std::string{"no such Amount"};
    };
    CHECK(lateness(volume).empty());
    CHECK(lateness(threshold) == "10.0 ms late");

    // Listening to Bass's own sound after the strip, it drives the strip's volume
    // ahead of where it listens.
    REQUIRE(rig.modulation.set_follower_source(rig.target(), id, std::nullopt).empty());
    REQUIRE(rig.modulation.set_follower_tap(rig.target(), id, TapPoint::after_strip).empty());
    CHECK(lateness(volume) == "A block late");
}
