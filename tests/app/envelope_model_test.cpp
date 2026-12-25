// SPDX-License-Identifier: AGPL-3.0-or-later

// The envelopes of a track and of the Project in the modulation area, their
// settings, their triggers and the Retrigger control (ENV-1 to ENV-7, MOD-21),
// without widgets.

#include "../engine/wav_writer.hpp"
#include "../support/mappings.hpp"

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
using EnvelopeSetting = ModulationModel::EnvelopeSetting;
using evenflow::test::mappings_of;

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
    const ModulationModel::EnvelopeView& envelope(std::size_t n = 0)
    {
        view_ = modulation.view();
        return view_.envelopes.at(n);
    }

private:
    ModulationModel::View view_;
};

bool offers(const ModulationModel::EnvelopeView& envelope, const std::string& name,
            const std::optional<ModulationSource>& trigger)
{
    return std::ranges::any_of(envelope.triggers, [&](const ModulationModel::TriggerView& choice) {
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
    REQUIRE(rig.modulation.add_envelope(rig.target(rig.audio)).empty());
    CHECK(rig.session.history().undo_name() == "Add Envelope");
    auto view = rig.modulation.view();
    CHECK(view.lfos.empty());
    REQUIRE(view.envelopes.size() == 1);
    const auto& added = view.envelopes[0];
    CHECK(added.name == "ENV 1");
    CHECK(added.target == rig.target(rig.audio));
    CHECK(added.settings().attack_s == Approx(0.005));
    // MOD-21: an audio track's starts with its launches.
    CHECK(added.trigger == ModulationSource{LaunchSource{rig.id(rig.audio)}});
    REQUIRE(view.selected);
    CHECK(*view.selected == ModulationSource{added.id});
    CHECK(view.selected_name == "ENV 1");

    REQUIRE(rig.modulation.add_envelope(rig.the_project()).empty());
    view = rig.modulation.view();
    REQUIRE(view.envelopes.size() == 2);
    // The Project's first, as its LFOs are.
    CHECK(view.envelopes[0].name == "Project ENV 2");
    CHECK(view.envelopes[0].trigger == ModulationSource{TransportSource{}});

    rig.session.grid().select_track(rig.midi);
    REQUIRE(rig.modulation.add_envelope(rig.target(rig.midi)).empty());
    view = rig.modulation.view();
    REQUIRE(view.envelopes.size() == 2);
    CHECK(view.envelopes[1].trigger == notes_of(rig.id(rig.midi)));

    const auto id = view.envelopes[1].id;
    REQUIRE(rig.modulation.remove_modulator(rig.target(rig.midi), id).empty());
    CHECK(rig.session.history().undo_name() == "Remove Envelope");
    CHECK(rig.modulation.view().envelopes.size() == 1);
    REQUIRE(rig.session.undo());
    CHECK(rig.modulation.view().envelopes.size() == 2);
}

TEST_CASE("An envelope's settings are changed through their controls",
          "[app][ENV-2][ENV-3][ENV-4][ENV-5][ENV-6][ENV-7][UI-5][UI-21]")
{
    Rig rig;
    const auto target = rig.target(rig.audio);
    REQUIRE(rig.modulation.add_envelope(target).empty());
    const auto id = rig.envelope().id;

    // ENV-2: the times in seconds, the sustain level in percent.
    const ControlSpec attack = ModulationModel::setting_control(EnvelopeSetting::attack);
    CHECK(attack.min == 0.0);
    CHECK(attack.max == 60.0);
    CHECK(attack.unit == "s");
    CHECK(attack.default_value == Approx(0.005));
    CHECK(ModulationModel::setting_control(EnvelopeSetting::sustain).max == 100.0);
    CHECK(ModulationModel::setting_control(EnvelopeSetting::decay_curve).min == -100.0);

    REQUIRE(rig.modulation.change_setting(target, id, EnvelopeSetting::attack, 0.25).empty());
    CHECK(rig.envelope().settings().attack_s == 0.25);
    CHECK(rig.session.history().undo_name() == "Change Envelope Attack");
    REQUIRE(rig.modulation.change_setting(target, id, EnvelopeSetting::sustain, 50.0).empty());
    CHECK(rig.envelope().settings().sustain == 0.5);
    REQUIRE(rig.modulation.change_setting(target, id, EnvelopeSetting::release_curve, -40.0).empty());
    CHECK(rig.envelope().settings().release_curve == Approx(-0.4));
    REQUIRE(rig.modulation.change_setting(target, id, EnvelopeSetting::velocity, 100.0).empty());
    CHECK(rig.envelope().settings().velocity == 1.0);
    REQUIRE(rig.modulation.change_setting(target, id, EnvelopeSetting::level, 30.0).empty());
    CHECK(rig.envelope().modulator.level == Approx(0.3));
    for (const auto setting : ModulationModel::envelope_settings) {
        REQUIRE(rig.modulation.change_setting(target, id, setting, 0.0).empty());
        CHECK(ModulationModel::setting_value(rig.envelope().modulator, setting) == 0.0);
    }
    // Held to what there is.
    REQUIRE(rig.modulation.change_setting(target, id, EnvelopeSetting::delay, 500.0).empty());
    CHECK(rig.envelope().settings().delay_s == 60.0);
    CHECK_FALSE(
        rig.modulation.change_setting(target, id, EnvelopeSetting::delay, std::nan("")).empty());

    REQUIRE(rig.modulation.set_envelope_mode(target, id, EnvelopeMode::asr).empty());
    CHECK(rig.envelope().settings().mode == EnvelopeMode::asr);
    CHECK(rig.session.history().undo_name() == "Change Envelope Mode");
    CHECK(ModulationModel::mode_name(EnvelopeMode::dahdsr) == "DAHDSR");
    REQUIRE(rig.modulation.set_envelope_loop(target, id, true).empty());
    CHECK(rig.envelope().settings().loop);
    CHECK(rig.session.history().undo_name() == "Change Envelope Loop");
    REQUIRE(rig.modulation.set_envelope_from_zero(target, id, true).empty());
    CHECK(rig.envelope().settings().from_zero);
    REQUIRE(rig.modulation.set_envelope_legato(target, id, true).empty());
    CHECK(rig.envelope().settings().legato);
    CHECK(rig.session.history().undo_name() == "Change Envelope Legato");

    // What is only an LFO's is refused, and does not end the app.
    CHECK_FALSE(rig.modulation.change_setting(target, id, ModulationModel::LfoSetting::shape, 0.0).empty());
    CHECK_FALSE(rig.modulation.set_lfo_rate(target, id, 1.0).empty());
    CHECK_FALSE(rig.modulation.retrigger_lfo(target, id).empty());

    // Its other edits are named for what it is.
    REQUIRE(rig.modulation.rename_modulator(target, id, "Swell").empty());
    CHECK(rig.session.history().undo_name() == "Rename Envelope");

    REQUIRE(rig.modulation.remove_modulator(target, id).empty());
    CHECK_FALSE(rig.modulation.change_setting(target, id, EnvelopeSetting::attack, 1.0).empty());
}

TEST_CASE("An envelope's trigger is picked from what can start it", "[app][MOD-21][TOOL-47][UI-5]")
{
    Rig rig;
    REQUIRE(rig.modulation.add_envelope(rig.target(rig.audio)).empty());
    const auto target = rig.target(rig.audio);
    const auto id = rig.envelope().id;
    const auto& on_audio = rig.envelope();
    CHECK(on_audio.trigger_name == "Launches");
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
    CHECK(rig.envelope().trigger == notes_of(rig.id(rig.midi)));
    CHECK(rig.envelope().trigger_name == "Notes of Keys");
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
    REQUIRE(rig.modulation.add_envelope(rig.the_project()).empty());
    const auto& on_project = rig.envelope(0);
    CHECK(on_project.trigger_name == "Transport");
    CHECK_FALSE(offers(on_project, "Launches", LaunchSource{rig.id(rig.audio)}));
    CHECK(offers(on_project, "Launches on Drums",
                 LaunchSource{rig.id(rig.audio)}));
}

TEST_CASE("Another module is picked to start an envelope", "[app][TOOL-47]")
{
    Rig rig;
    const auto target = rig.target(rig.audio);
    REQUIRE(rig.modulation.add_envelope(target).empty());
    const auto id = rig.envelope().id;
    REQUIRE(rig.modulation.add_lfo(target).empty());
    const ModulationSource lfo = rig.modulation.view().lfos.front().id;
    const auto& envelope = rig.envelope();
    const auto shown =
        std::ranges::find(envelope.triggers, std::optional(lfo), &ModulationModel::TriggerView::trigger);
    REQUIRE(shown != envelope.triggers.end());
    CHECK(shown->name.find("LFO 1") != std::string::npos);
    // It is not offered itself.
    CHECK(std::ranges::find(envelope.triggers, std::optional<ModulationSource>(id),
                            &ModulationModel::TriggerView::trigger)
          == envelope.triggers.end());
    REQUIRE(rig.modulation.set_trigger(target, id, lfo).empty());
    CHECK(rig.envelope().trigger == lfo);
    CHECK(rig.envelope().trigger_name.find("LFO 1") != std::string::npos);
}

TEST_CASE("The Retrigger control holds an envelope while it is pressed",
          "[app][MOD-21][TOOL-47][ENV-1][UI-5]")
{
    Rig rig;
    const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
    MixerModel& mixer = rig.session.mixer();
    OfflineRenderer renderer(rig.engine, stereo);
    const auto target = rig.target(rig.audio);
    REQUIRE(rig.modulation.add_envelope(target).empty());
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
    REQUIRE(rig.modulation.add_envelope(target).empty());
    const auto envelope = rig.envelope().id;
    REQUIRE(rig.modulation.add_lfo(target).empty());
    const auto lfo = rig.modulation.view().lfos.at(0).id;

    rig.modulation.start_mapping(ModulationSource{envelope});
    // A module may feed itself (TOOL-5).
    CHECK(rig.modulation.click_setting(envelope, EnvelopeSetting::attack).empty());
    CHECK_FALSE(rig.modulation.mapping());

    rig.modulation.start_mapping(ModulationSource{lfo});
    REQUIRE(rig.modulation.click_setting(envelope, EnvelopeSetting::decay).empty());
    const auto amount = mappings_of(rig.session.project()).back();
    CHECK(amount.destination
          == evenflow::engine::ModulationDestination{evenflow::engine::ModulatorSettingDestination{
              envelope, evenflow::engine::EnvelopeSetting::decay}});
    const auto& shown = rig.envelope();
    const auto decay = static_cast<std::size_t>(
        std::ranges::find(ModulationModel::envelope_settings, EnvelopeSetting::decay)
        - ModulationModel::envelope_settings.begin());
    CHECK(shown.modulation.at(decay).modulated);
}
