// SPDX-License-Identifier: AGPL-3.0-or-later

// The envelopes of a track and of the Project in the modulation area, their
// settings, their triggers and the Retrigger control (ENV-1 to ENV-7, MOD-21),
// without widgets.

#include "../engine/wav_writer.hpp"
#include "../support/mappings.hpp"

#include "module_views.hpp"

#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <string>

using namespace evenflow::app;
using Catch::Approx;
using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;
using evenflow::engine::EnvelopeMode;
using evenflow::engine::LaunchSource;
using evenflow::engine::ModulationSource;
using evenflow::engine::NoteValueSource;
using evenflow::engine::TransportSource;
using evenflow::engine::OfflineRenderer;
using evenflow::test::TempFolder;
using EnvelopeSetting = evenflow::engine::EnvelopeSetting;
using evenflow::test::mappings_of;
namespace engine = evenflow::engine;
using evenflow::test::of_kind;
using evenflow::test::started_by;

namespace {

struct Rig {
    TempFolder scratch;
    Engine engine;
    std::chrono::steady_clock::time_point now{};
    ProjectSession session{engine, scratch.path() / "Untitled", {}, [this] { return now; }};
    ModulationModel modulation{session, engine};
    std::size_t audio = 0;
    std::size_t midi = 0;

    Rig()
    {
        audio = session.grid().add_audio_track("Drums");
        midi = session.grid().add_midi_track("Keys");
        session.grid().select_track(audio);
    }

    evenflow::engine::TrackId id(std::size_t track)
    {
        return session.project().tracks().at(track).id;
    }
    ModulationModel::Target target(std::size_t track) { return {session.generation(), id(track)}; }
    ModulationModel::Target the_project() { return {session.generation(), std::nullopt}; }
    evenflow::test::ShownModule<engine::Envelope> envelope(std::size_t n = 0)
    {
        return of_kind<engine::Envelope>(modulation.view()).at(n);
    }
};

bool offers(const std::vector<ModulationModel::TriggerView>& triggers, const std::string& name,
            const std::optional<ModulationSource>& trigger)
{
    return std::ranges::any_of(triggers, [&](const ModulationModel::TriggerView& choice) {
        return choice.name == name && choice.trigger == trigger;
    });
}

ModulationSource notes_of(evenflow::engine::TrackId track)
{
    return NoteValueSource{.track = track, .value = evenflow::engine::NoteValue::gate};
}

} // namespace

TEST_CASE("Envelopes are added to a track and to the Project, and removed",
          "[app][ENV-1][MOD-21][TOOL-47][UI-5]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.audio), engine::Envelope{}).empty());
    CHECK(rig.session.history().undo_name() == "Add Envelope");
    auto view = rig.modulation.view();
    CHECK(of_kind<engine::Lfo>(view).empty());
    REQUIRE(of_kind<engine::Envelope>(view).size() == 1);
    const auto added = of_kind<engine::Envelope>(view)[0];
    CHECK(added.name == "ENV 1");
    CHECK(added.target == rig.target(rig.audio));
    CHECK(added.settings().attack_s == Approx(0.005));
    // MOD-21: an audio track's starts with its launches.
    CHECK(started_by(rig.modulation, added.id).trigger
          == ModulationSource{LaunchSource{rig.id(rig.audio)}});
    REQUIRE(view.selected);
    CHECK(*view.selected == ModulationSource{added.id});
    CHECK(view.selected_name == "ENV 1");

    REQUIRE(rig.modulation.add_module(rig.the_project(), engine::Envelope{}).empty());
    view = rig.modulation.view();
    REQUIRE(of_kind<engine::Envelope>(view).size() == 2);
    // The Project's first, as its LFOs are.
    CHECK(of_kind<engine::Envelope>(view)[0].name == "Project ENV 2");
    CHECK(started_by(rig.modulation, of_kind<engine::Envelope>(view)[0].id).trigger
          == ModulationSource{TransportSource{}});

    rig.session.grid().select_track(rig.midi);
    REQUIRE(rig.modulation.add_module(rig.target(rig.midi), engine::Envelope{}).empty());
    view = rig.modulation.view();
    REQUIRE(of_kind<engine::Envelope>(view).size() == 2);
    CHECK(started_by(rig.modulation, of_kind<engine::Envelope>(view)[1].id).trigger
          == notes_of(rig.id(rig.midi)));

    const auto id = of_kind<engine::Envelope>(view)[1].id;
    REQUIRE(rig.modulation.remove_modulator(rig.target(rig.midi), id).empty());
    CHECK(rig.session.history().undo_name() == "Remove Envelope");
    CHECK(of_kind<engine::Envelope>(rig.modulation.view()).size() == 1);
    REQUIRE(rig.session.undo());
    CHECK(of_kind<engine::Envelope>(rig.modulation.view()).size() == 2);
}

TEST_CASE("An envelope's settings are changed through their controls",
          "[app][ENV-2][ENV-3][ENV-4][ENV-5][ENV-6][ENV-7][UI-5][UI-21]")
{
    Rig rig;
    const auto target = rig.target(rig.audio);
    REQUIRE(rig.modulation.add_module(target, engine::Envelope{}).empty());
    const auto id = rig.envelope().id;

    // ENV-2: the times in seconds, the sustain level in percent.
    const ControlSpec attack =
        rig.modulation.setting(rig.envelope().modulator, EnvelopeSetting::attack).shown.control;
    CHECK(attack.min == 0.0);
    CHECK(attack.max == 60.0);
    CHECK(attack.unit == "s");
    CHECK(attack.default_value == Approx(0.005));
    const auto shown = [&](std::size_t setting, double value) {
        return evenflow::app::ControlModel(
                   rig.modulation.setting(rig.envelope().modulator, setting).shown.control)
            .display(value);
    };
    CHECK(shown(EnvelopeSetting::sustain, 1.0) == "100%");
    CHECK(shown(EnvelopeSetting::decay_curve, -1.0) == "-1.00");

    REQUIRE(rig.modulation.set_setting(id, EnvelopeSetting::attack, 0.25).empty());
    CHECK(rig.envelope().settings().attack_s == 0.25);
    CHECK(rig.session.history().undo_name() == "Change Envelope Attack");
    REQUIRE(rig.modulation.set_setting(id, EnvelopeSetting::sustain, 0.5).empty());
    CHECK(rig.envelope().settings().sustain == 0.5);
    REQUIRE(rig.modulation.set_setting(id, EnvelopeSetting::release_curve, -0.4).empty());
    CHECK(rig.envelope().settings().release_curve == Approx(-0.4));
    REQUIRE(rig.modulation.set_setting(id, EnvelopeSetting::velocity, 1.0).empty());
    CHECK(rig.envelope().settings().velocity == 1.0);
    REQUIRE(rig.modulation.set_setting(id, engine::ModulatorSetting::level, 0.3).empty());
    CHECK(rig.envelope().modulator.level == Approx(0.3));
    for (std::size_t setting = 0; setting < EnvelopeSetting::mode; ++setting) {
        REQUIRE(rig.modulation.set_setting(id, setting, 0.0).empty());
        CHECK(rig.modulation.setting(rig.envelope().modulator, setting).shown.value == 0.0);
    }
    // Held to what there is.
    REQUIRE(rig.modulation.set_setting(id, EnvelopeSetting::delay, 500.0).empty());
    CHECK(rig.envelope().settings().delay_s == 60.0);
    CHECK_FALSE(
        rig.modulation.set_setting(id, EnvelopeSetting::delay, std::nan("")).empty());

    REQUIRE(rig.modulation
                .set_setting(id, engine::EnvelopeSetting::mode, static_cast<double>(EnvelopeMode::asr))
                .empty());
    CHECK(rig.envelope().settings().mode == EnvelopeMode::asr);
    CHECK(rig.session.history().undo_name() == "Change Envelope Mode");
    CHECK(rig.modulation.setting(rig.envelope().modulator, EnvelopeSetting::mode)
              .shown.choices.back()
          == "DAHDSR");
    REQUIRE(rig.modulation.set_setting(id, engine::EnvelopeSetting::loop, 1.0).empty());
    CHECK(rig.envelope().settings().loop);
    CHECK(rig.session.history().undo_name() == "Change Envelope Loop");
    REQUIRE(rig.modulation.set_setting(id, engine::EnvelopeSetting::from_zero, 1.0).empty());
    CHECK(rig.envelope().settings().from_zero);
    REQUIRE(rig.modulation.set_setting(id, engine::EnvelopeSetting::legato, 1.0).empty());
    CHECK(rig.envelope().settings().legato);
    CHECK(rig.session.history().undo_name() == "Change Envelope Legato");

    // What is only an LFO's is refused, and does not end the app.
    CHECK_FALSE(rig.modulation.set_lfo_times_ten(target, id, true).empty());
    CHECK_FALSE(rig.modulation.retrigger_lfo(target, id).empty());

    // Its other edits are named for what it is.
    REQUIRE(rig.modulation.rename_modulator(target, id, "Swell").empty());
    CHECK(rig.session.history().undo_name() == "Rename Envelope");

    REQUIRE(rig.modulation.remove_modulator(target, id).empty());
    CHECK_FALSE(rig.modulation.set_setting(id, EnvelopeSetting::attack, 1.0).empty());
}

TEST_CASE("An envelope's trigger is picked from what can start it", "[app][MOD-21][TOOL-47][UI-5]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.audio), engine::Envelope{}).empty());
    const auto target = rig.target(rig.audio);
    const auto id = rig.envelope().id;
    const std::vector<ModulationModel::TriggerView> on_audio = rig.modulation.triggers(id).all;
    CHECK(started_by(rig.modulation, id).name == "Launches");
    // Its own track's launches; another's notes or launches, the notes of a MIDI
    // Track only; the transport; or the hand.
    CHECK(offers(on_audio, "Launches", LaunchSource{rig.id(rig.audio)}));
    CHECK(offers(on_audio, "Notes of Keys",
                 notes_of(rig.id(rig.midi))));
    CHECK(offers(on_audio, "Launches on Keys",
                 LaunchSource{rig.id(rig.midi)}));
    CHECK(offers(on_audio, "Transport", TransportSource{}));
    CHECK(offers(on_audio, "By hand", std::nullopt));
    CHECK_FALSE(offers(on_audio, "Notes", notes_of(rig.id(rig.audio))));
    CHECK_FALSE(offers(on_audio, "Notes of Drums",
                       notes_of(rig.id(rig.audio))));

    REQUIRE(rig.modulation
                .set_trigger(target, id, notes_of(rig.id(rig.midi)))
                .empty());
    CHECK(rig.session.history().undo_name() == "Change Envelope Trigger");
    CHECK(started_by(rig.modulation, rig.envelope().id).trigger == notes_of(rig.id(rig.midi)));
    CHECK(started_by(rig.modulation, rig.envelope().id).name == "Notes of Keys");
    // Not the notes of a track that has none.
    CHECK_FALSE(rig.modulation
                    .set_trigger(target, id,
                                 notes_of(rig.id(rig.audio)))
                    .empty());
    // Nor of a track that is gone.
    CHECK_FALSE(
        rig.modulation
            .set_trigger(target, id,
                         LaunchSource{evenflow::engine::TrackId{999}})
            .empty());

    // The Project's has no track of its own.
    REQUIRE(rig.modulation.add_module(rig.the_project(), engine::Envelope{}).empty());
    const auto projects = rig.envelope(0).id;
    const std::vector<ModulationModel::TriggerView> on_project =
        rig.modulation.triggers(projects).all;
    CHECK(started_by(rig.modulation, projects).name == "Transport");
    CHECK_FALSE(offers(on_project, "Launches", LaunchSource{rig.id(rig.audio)}));
    CHECK(offers(on_project, "Launches on Drums",
                 LaunchSource{rig.id(rig.audio)}));
}

TEST_CASE("An effect that is a gate can start an envelope", "[app][GAT-3][TOOL-47]")
{
    using evenflow::engine::EffectDevice;
    using evenflow::engine::EffectKind;
    using evenflow::engine::OpenGateSource;
    Rig rig;
    REQUIRE(rig.modulation.add_module(rig.target(rig.audio), engine::Envelope{}).empty());
    const auto first = rig.session.project().add_device(rig.id(rig.midi),
                                                        EffectDevice::of(EffectKind::gate));
    const auto second = rig.session.project().add_device(rig.id(rig.midi),
                                                         EffectDevice::of(EffectKind::gate));
    const auto id = rig.envelope().id;
    const std::vector<ModulationModel::TriggerView> choices = rig.modulation.triggers(id).all;
    CHECK(offers(choices, "Keys: Gate opens", OpenGateSource{first}));
    CHECK(offers(choices, "Keys: Gate 2 opens", OpenGateSource{second}));
    REQUIRE(rig.modulation.set_trigger(rig.target(rig.audio), id, OpenGateSource{second}).empty());
    CHECK(started_by(rig.modulation, rig.envelope().id).name == "Keys: Gate 2 opens");
    CHECK(rig.modulation.track_owning(OpenGateSource{second}) == rig.id(rig.midi));
}

TEST_CASE("Another module is picked to start an envelope", "[app][TOOL-47]")
{
    Rig rig;
    const auto target = rig.target(rig.audio);
    REQUIRE(rig.modulation.add_module(target, engine::Envelope{}).empty());
    const auto id = rig.envelope().id;
    REQUIRE(rig.modulation.add_module(target, engine::Lfo{}).empty());
    const ModulationSource lfo = of_kind<engine::Lfo>(rig.modulation.view()).front().id;
    const std::vector<ModulationModel::TriggerView> triggers = rig.modulation.triggers(id).all;
    const auto shown =
        std::ranges::find(triggers, std::optional(lfo), &ModulationModel::TriggerView::trigger);
    REQUIRE(shown != triggers.end());
    CHECK(shown->name.find("LFO 1") != std::string::npos);
    // It is not offered itself.
    CHECK(std::ranges::find(triggers, std::optional<ModulationSource>(id),
                            &ModulationModel::TriggerView::trigger)
          == triggers.end());
    REQUIRE(rig.modulation.set_trigger(target, id, lfo).empty());
    CHECK(started_by(rig.modulation, rig.envelope().id).trigger == lfo);
    CHECK(started_by(rig.modulation, rig.envelope().id).name.find("LFO 1") != std::string::npos);
}

TEST_CASE("The Retrigger control holds an envelope while it is pressed",
          "[app][MOD-21][TOOL-47][ENV-1][UI-5]")
{
    Rig rig;
    const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
    MixerModel& mixer = rig.session.mixer();
    OfflineRenderer renderer(rig.engine, stereo);
    const auto target = rig.target(rig.audio);
    REQUIRE(rig.modulation.add_module(target, engine::Envelope{}).empty());
    const auto id = rig.envelope().id;
    rig.modulation.start_mapping(ModulationSource{id});
    REQUIRE(rig.modulation.click_track_volume(rig.id(rig.audio)).empty());
    REQUIRE(rig.modulation.set_trigger(target, id, std::nullopt).empty());

    (void)renderer.render(4800);
    const double resting = mixer.strip(rig.audio).volume_modulation.now.value();
    const std::string last_edit = rig.session.history().undo_name();
    REQUIRE(rig.modulation.press(target, id, true).empty());
    (void)renderer.render(48000); // past its attack and decay
    const double held = mixer.strip(rig.audio).volume_modulation.now.value();
    CHECK(held > resting + 1.0);
    // Not an edit.
    CHECK(rig.session.history().undo_name() == last_edit);
    REQUIRE(rig.modulation.press(target, id, false).empty());
    (void)renderer.render(48000); // past its release
    CHECK(mixer.strip(rig.audio).volume_modulation.now.value() == Approx(resting).margin(1e-3));

    REQUIRE(rig.modulation.remove_modulator(target, id).empty());
    CHECK_FALSE(rig.modulation.press(target, id, true).empty());
}

TEST_CASE("An envelope's settings are Destinations of other Sources", "[app][MOD-19][UI-5]")
{
    Rig rig;
    const auto target = rig.target(rig.audio);
    REQUIRE(rig.modulation.add_module(target, engine::Envelope{}).empty());
    const auto envelope = rig.envelope().id;
    REQUIRE(rig.modulation.add_module(target, engine::Lfo{}).empty());
    const auto lfo = of_kind<engine::Lfo>(rig.modulation.view()).at(0).id;

    rig.modulation.start_mapping(ModulationSource{envelope});
    // A module may feed itself (TOOL-5).
    CHECK(rig.modulation.click_setting(envelope, EnvelopeSetting::attack).empty());
    CHECK_FALSE(rig.modulation.mapping());

    rig.modulation.start_mapping(ModulationSource{lfo});
    REQUIRE(rig.modulation.click_setting(envelope, EnvelopeSetting::decay).empty());
    const auto amount = mappings_of(rig.session.project()).back();
    CHECK(amount.destination
          == evenflow::engine::ModulationDestination{engine::ModulatorSettingDestination{
              envelope, engine::EnvelopeSetting::decay}});
    CHECK(rig.modulation.setting(rig.envelope().modulator, EnvelopeSetting::decay)
              .shown.modulation.modulated);
}
