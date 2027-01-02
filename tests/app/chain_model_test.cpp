// SPDX-License-Identifier: AGPL-3.0-or-later

// The chain area's Instrument and the edits the picker makes (UI-4, TRK-1,
// PLG-4, PLG-50, UI-20).

#include "plugin_test_support.hpp"

#include <evenflow/app/find.hpp>
#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

using namespace evenflow::app;
using evenflow::engine::Engine;
using evenflow::engine::PluginFormat;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using evenflow::test_plugins::Kind;
namespace fs = std::filesystem;

namespace {

InstrumentChoice choice_of(Kind kind)
{
    const auto plugin = found_plugin(kind);
    return {plugin.format, plugin.id, plugin.name, plugin.vendor};
}

struct Rig {
    TempFolder scratch;
    TempFolder elsewhere;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};
    std::size_t midi = 0;

    Rig()
    {
        PluginScanResult result;
        result.report.plugins = {found_plugin(Kind::recorder_instrument), found_plugin(Kind::crash),
                                 found_plugin(Kind::recorder_effect)};
        catalog.scan_done(result);
        midi = session.grid().add_midi_track();
        session.grid().select_track(midi);
    }

    // Saves the Project as it is, so that what changes after is an unsaved change.
    void save_baseline()
    {
        session.save_as(elsewhere.path() / "Baseline");
        REQUIRE_FALSE(session.has_unsaved_changes());
    }

    const evenflow::engine::Track& track() { return session.project().tracks().at(midi); }
};

} // namespace

TEST_CASE("The chain area shows nothing until a track is selected", "[app][UI-4]")
{
    Rig rig;
    rig.session.grid().clear_selection();
    CHECK_FALSE(rig.chain.view().shown);
    rig.session.grid().select_scene(0);
    CHECK_FALSE(rig.chain.view().shown);
}

TEST_CASE("A MIDI Track has an Instrument position, an Audio Track has none", "[app][UI-4][TRK-1]")
{
    Rig rig;

    auto view = rig.chain.view();
    REQUIRE(view.shown);
    CHECK(view.takes_instrument);
    CHECK(view.track_name == rig.track().name);
    CHECK_FALSE(view.instrument);

    rig.session.grid().select_track(0); // the Audio Track
    view = rig.chain.view();
    REQUIRE(view.shown);
    CHECK_FALSE(view.takes_instrument);
    CHECK_FALSE(view.instrument);
}

TEST_CASE("The chain of a selected clip's track is shown too", "[app][UI-4]")
{
    Rig rig;
    rig.session.grid().select_slot(rig.midi, 0);
    const auto view = rig.chain.view();
    REQUIRE(view.shown);
    CHECK(view.target.track == rig.track().id);
}

TEST_CASE("Choosing an instrument puts it on the track, as an unsaved change", "[app][TRK-1][UI-20]")
{
    Rig rig;
    const auto target = rig.chain.view().target;
    rig.save_baseline();

    CHECK(rig.chain.choose_instrument(target, choice_of(Kind::recorder_instrument)).empty());

    REQUIRE(rig.track().instrument() != nullptr);
    CHECK(rig.track().instrument()->plugin_id == "org.evenflow.test.recorder-instrument");
    CHECK(rig.track().instrument()->name == "Evenflow Test Recorder Instrument");
    CHECK(rig.session.has_unsaved_changes());
    const auto view = rig.chain.view();
    REQUIRE(view.instrument);
    CHECK(view.instrument->state == InstrumentStatus::State::no_audio);
}

TEST_CASE("Choosing another instrument replaces the first", "[app][TRK-1]")
{
    Rig rig;
    const auto target = rig.chain.view().target;
    (void)rig.chain.choose_instrument(target, choice_of(Kind::recorder_instrument));

    CHECK(rig.chain.choose_instrument(target, choice_of(Kind::crash)).empty());

    REQUIRE(rig.track().instrument() != nullptr);
    CHECK(rig.track().instrument()->plugin_id == "org.evenflow.test.crash");
}

TEST_CASE("The instrument can be taken away", "[app][TRK-1]")
{
    Rig rig;
    const auto target = rig.chain.view().target;
    (void)rig.chain.choose_instrument(target, choice_of(Kind::recorder_instrument));

    CHECK(rig.chain.remove_instrument(target).empty());
    CHECK(rig.track().instrument() == nullptr);
    CHECK_FALSE(rig.chain.view().instrument);
    // Taking away what is not there is nothing.
    CHECK(rig.chain.remove_instrument(target).empty());
}

TEST_CASE("An effect cannot be put in the Instrument position", "[app][PLG-4]")
{
    Rig rig;
    const auto target = rig.chain.view().target;
    rig.save_baseline();

    const std::string message =
        rig.chain.choose_instrument(target, choice_of(Kind::recorder_effect));

    CHECK_FALSE(message.empty());
    CHECK(rig.track().instrument() == nullptr);
    CHECK_FALSE(rig.session.has_unsaved_changes());
}

TEST_CASE("An Audio Track takes no Instrument", "[app][PLG-4]")
{
    Rig rig;
    rig.session.grid().select_track(0);
    const auto target = rig.chain.view().target;

    CHECK_FALSE(rig.chain.choose_instrument(target, choice_of(Kind::recorder_instrument)).empty());
    CHECK(rig.session.project().tracks()[0].instrument() == nullptr);
}

TEST_CASE("A plugin that is no longer found is not chosen", "[app][PLG-50]")
{
    Rig rig;
    const auto target = rig.chain.view().target;
    InstrumentChoice gone{PluginFormat::clap, "org.example.gone", "Gone", ""};

    CHECK_FALSE(rig.chain.choose_instrument(target, gone).empty());
    CHECK(rig.track().instrument() == nullptr);
}

TEST_CASE("A choice made after the selection moved goes to the track it was opened for",
          "[app][UI-4]")
{
    Rig rig;
    const auto opened_for = rig.chain.view().target;
    rig.session.grid().select_track(0); // the picker is still open

    CHECK(rig.chain.choose_instrument(opened_for, choice_of(Kind::recorder_instrument)).empty());

    CHECK(rig.track().instrument() != nullptr);
    CHECK(rig.session.project().tracks()[0].instrument() == nullptr);
}

TEST_CASE("A choice for a track that was deleted changes nothing", "[app][UI-4]")
{
    Rig rig;
    const auto opened_for = rig.chain.view().target;
    const std::size_t tracks = rig.session.project().tracks().size();
    rig.session.grid().remove_track(rig.midi);
    (void)rig.session.grid().add_midi_track(); // another track in its place
    REQUIRE(rig.session.project().tracks().size() == tracks);

    const std::string message =
        rig.chain.choose_instrument(opened_for, choice_of(Kind::recorder_instrument));

    CHECK_FALSE(message.empty());
    for (const auto& track : rig.session.project().tracks()) {
        CHECK(track.instrument() == nullptr);
    }
    CHECK_FALSE(rig.chain.remove_instrument(opened_for).empty());
}

TEST_CASE("A choice made after another Project was opened changes nothing", "[app][UI-4]")
{
    Rig rig;
    const auto opened_for = rig.chain.view().target;
    rig.save_baseline();
    // The same Project again: new in the session, with the same track ids.
    rig.session.open(rig.elsewhere.path() / "Baseline");
    REQUIRE(rig.session.project().tracks().size() > rig.midi);
    REQUIRE(rig.session.project().tracks()[rig.midi].id == opened_for.track);

    const std::string message =
        rig.chain.choose_instrument(opened_for, choice_of(Kind::recorder_instrument));

    CHECK_FALSE(message.empty());
    CHECK(rig.session.project().tracks()[rig.midi].instrument() == nullptr);
    CHECK_FALSE(rig.session.has_unsaved_changes());
}

TEST_CASE("An instrument that is not installed stays in the Project and is shown as not found",
          "[app][PLG-50]")
{
    Rig rig;
    // The Project came from a computer that has the plugin.
    (void)rig.session.project().set_instrument(rig.track().id, found_plugin(Kind::recorder_instrument));
    PluginCatalog without_it;
    PluginScanResult result;
    result.report.plugins = {found_plugin(Kind::crash)};
    without_it.scan_done(result);
    ChainModel chain(rig.session, rig.engine, without_it);

    const auto view = chain.view();

    REQUIRE(view.instrument);
    CHECK(view.instrument->state == InstrumentStatus::State::not_found);
    CHECK(view.instrument->text.find("Evenflow Test Recorder Instrument") != std::string::npos);
    REQUIRE(rig.track().instrument() != nullptr);
    // It can be replaced, or taken away, like any other.
    CHECK(chain.choose_instrument(view.target, choice_of(Kind::crash)).empty());
    CHECK(rig.track().instrument()->plugin_id == "org.evenflow.test.crash");
}

TEST_CASE("The instrument is still there after saving and opening the Project", "[app][TRK-1][PRJ-2]")
{
    Rig rig;
    (void)rig.chain.choose_instrument(rig.chain.view().target, choice_of(Kind::recorder_instrument));
    rig.session.save_as(rig.elsewhere.path() / "Song");
    CHECK_FALSE(rig.session.has_unsaved_changes());

    rig.session.open(rig.elsewhere.path() / "Song");

    REQUIRE(rig.session.project().tracks().size() > rig.midi);
    const auto* const instrument = rig.session.project().tracks()[rig.midi].instrument();
    REQUIRE(instrument);
    CHECK(instrument->plugin_id == "org.evenflow.test.recorder-instrument");
    rig.session.grid().select_track(rig.midi);
    const auto view = rig.chain.view();
    REQUIRE(view.instrument);
    CHECK(view.instrument->state == InstrumentStatus::State::no_audio);
}

TEST_CASE("A device on the chain can be switched off and on, as an unsaved change and an undo step",
          "[app][TRK-3][UI-20]")
{
    Rig rig;
    const auto target = rig.chain.view().target;
    (void)rig.chain.choose_instrument(target, choice_of(Kind::recorder_instrument));
    (void)rig.chain.add_effect(target, choice_of(Kind::recorder_effect));
    const auto instrument = rig.chain.view().instrument_device;
    const auto effect = rig.chain.view().effects.at(0).id;
    // Everything starts on.
    CHECK(rig.chain.view().instrument_enabled);
    CHECK(rig.chain.view().effects.at(0).enabled);
    rig.save_baseline();

    CHECK(rig.chain.set_device_enabled(target, effect, false).empty());
    CHECK_FALSE(rig.track().effects().at(0)->enabled);
    CHECK_FALSE(rig.chain.view().effects.at(0).enabled);
    CHECK(rig.chain.view().instrument_enabled);
    CHECK(rig.session.has_unsaved_changes());

    CHECK(rig.chain.set_device_enabled(target, instrument, false).empty());
    CHECK_FALSE(rig.track().instrument()->enabled);
    CHECK_FALSE(rig.chain.view().instrument_enabled);

    // One undo step each.
    REQUIRE(rig.session.history().can_undo());
    rig.session.history().undo();
    CHECK(rig.track().instrument()->enabled);
    CHECK_FALSE(rig.track().effects().at(0)->enabled);
    rig.session.history().undo();
    CHECK(rig.track().effects().at(0)->enabled);

    // Switching it to the state it is in is nothing: no step, no change.
    rig.session.history().redo();
    rig.session.history().redo();
    CHECK(rig.chain.set_device_enabled(target, effect, false).empty());
    CHECK_FALSE(rig.session.history().can_redo());
    // So one undo still takes back the Instrument's switch, the last one made.
    rig.session.history().undo();
    CHECK(rig.track().instrument()->enabled);
    CHECK_FALSE(rig.track().effects().at(0)->enabled);
    CHECK(rig.chain.set_device_enabled(target, effect, true).empty());
    CHECK(rig.track().effects().at(0)->enabled);
}

TEST_CASE("Switching off a device that is not on the track, or on a track that is gone, does nothing",
          "[app][TRK-3]")
{
    Rig rig;
    const auto target = rig.chain.view().target;
    (void)rig.chain.choose_instrument(target, choice_of(Kind::recorder_instrument));
    (void)rig.chain.add_effect(target, choice_of(Kind::recorder_effect));
    CHECK_FALSE(rig.chain.set_device_enabled(target, evenflow::engine::DeviceId{999}, false).empty());
    auto gone = target;
    gone.track = evenflow::engine::TrackId{999};
    CHECK_FALSE(rig.chain.set_device_enabled(gone, rig.chain.view().effects.at(0).id, false).empty());
    CHECK(rig.track().effects().at(0)->enabled);
}

TEST_CASE("An effect can be moved earlier or later in the chain", "[app][TRK-2]")
{
    Rig rig;
    const auto target = rig.chain.view().target;
    (void)rig.chain.choose_instrument(target, choice_of(Kind::recorder_instrument));
    // Devices of another kind between them make no difference.
    for (int n = 0; n < 3; ++n) {
        (void)rig.session.project().add_device(target.track, evenflow::engine::CvLevelDevice{});
        (void)rig.chain.add_effect(target, choice_of(Kind::recorder_effect));
    }
    const auto ids = [&] {
        std::vector<evenflow::engine::DeviceId> result;
        for (const auto& effect : rig.chain.view().effects) {
            result.push_back(effect.id);
        }
        return result;
    };
    const auto original = ids();
    REQUIRE(original.size() == 3);
    rig.save_baseline();

    CHECK(rig.chain.move_effect(target, original[2], 0).empty());
    CHECK(ids() == std::vector{original[2], original[0], original[1]});
    CHECK(rig.session.has_unsaved_changes());
    rig.session.history().undo();
    CHECK(ids() == original);

    // Where it already is: nothing, not even a step to undo. Past the end: the end.
    CHECK(rig.chain.move_effect(target, original[1], 1).empty());
    CHECK(rig.session.history().undo_name() != "Move Effect");
    CHECK(rig.chain.move_effect(target, original[0], 99).empty());
    CHECK(ids() == std::vector{original[1], original[2], original[0]});
    CHECK(rig.session.history().undo_name() == "Move Effect");
    CHECK_FALSE(rig.chain.move_effect(target, evenflow::engine::DeviceId{999}, 0).empty());
}

// ---- The effects that come with Evenflow (FX-1, FX-2) --------------------------

namespace {

constexpr std::size_t sides = evenflow::engine::UtilitySetting::sides;
constexpr std::size_t phase_left = evenflow::engine::UtilitySetting::phase_left;
constexpr std::size_t width = evenflow::engine::UtilitySetting::width;
constexpr std::size_t gain = evenflow::engine::UtilitySetting::gain;

// The chain of the Audio Track, with the utility on it.
struct UtilityRig : Rig {
    ChainModel::Target target;
    evenflow::engine::DeviceId utility{};

    UtilityRig()
    {
        session.grid().select_track(0);
        target = chain.view().target;
        REQUIRE(chain.add_effect(target, evenflow::engine::EffectKind::utility).empty());
        utility = chain.view().effects.at(0).id;
    }

    double stored(std::size_t setting)
    {
        return session.project()
            .tracks()
            .at(0)
            .device<evenflow::engine::EffectDevice>(utility)
            ->values.at(setting);
    }
    ChainModel::EffectSettingView shown(std::size_t setting)
    {
        return chain.view().effects.at(0).settings.at(setting);
    }
};

} // namespace

TEST_CASE("An effect that comes with Evenflow is added with its settings", "[app][FX-1][FX-8]")
{
    UtilityRig rig;
    CHECK(rig.session.history().undo_name() == "Add Effect");
    const auto effect = rig.chain.view().effects.at(0);
    CHECK(effect.built_in);
    CHECK(effect.enabled);
    CHECK(effect.status.text == "Utility");
    CHECK(effect.status.state == InstrumentStatus::State::ready);
    REQUIRE(effect.settings.size() == evenflow::engine::UtilitySetting::count);
    CHECK(effect.settings[sides].choices
          == std::vector<std::string>{"Stereo", "Left to both", "Right to both", "Swapped",
                                      "Mono"});
    CHECK(effect.settings[width].value == 100.0);
    CHECK(effect.settings[width].control.unit == "%");
    CHECK(effect.settings[gain].control.min_text == "-inf");
    CHECK_FALSE(effect.settings[gain].modulation.modulated);

    // A MIDI Track needs an Instrument first, as for a plugin.
    rig.session.grid().select_track(rig.midi);
    const auto midi = rig.chain.view().target;
    CHECK_FALSE(rig.chain.add_effect(midi, evenflow::engine::EffectKind::utility).empty());
    CHECK(rig.chain.choose_instrument(midi, choice_of(Kind::recorder_instrument)).empty());
    CHECK(rig.chain.add_effect(midi, evenflow::engine::EffectKind::utility).empty());
}

TEST_CASE("The settings of an effect that comes with Evenflow are set", "[app][FX-2][UI-21]")
{
    UtilityRig rig;
    const auto set = [&](std::size_t setting, double value, Gesture gesture = {}) {
        return rig.chain.set_effect_setting(rig.target, rig.utility, setting, value, gesture);
    };
    CHECK(set(width, 150.0).empty());
    CHECK(rig.stored(width) == 150.0);
    CHECK(rig.session.history().undo_name() == "Change Width");
    CHECK(set(width, 900.0).empty()); // held to what the control covers
    CHECK(rig.stored(width) == 200.0);
    CHECK(set(sides, 2.6).empty()); // the nearest choice
    CHECK(rig.stored(sides) == 3.0);
    CHECK(set(phase_left, 1.0).empty());
    CHECK(rig.shown(phase_left).value == 1.0);

    // The lowest of a level is silence.
    CHECK(set(gain, rig.shown(gain).control.min).empty());
    CHECK(rig.stored(gain) == -std::numeric_limits<double>::infinity());
    CHECK(rig.shown(gain).value == rig.shown(gain).control.min);

    // A drag is one step.
    const Gesture drag = Gesture::start();
    CHECK(set(gain, -6.0, drag).empty());
    CHECK(set(gain, -3.0, drag).empty());
    REQUIRE(rig.session.undo());
    CHECK(rig.stored(gain) == -std::numeric_limits<double>::infinity());

    CHECK_FALSE(set(gain, std::nan("")).empty());
    CHECK_FALSE(set(99, 0.0).empty());
    CHECK_FALSE(
        rig.chain.set_effect_setting(rig.target, evenflow::engine::DeviceId{999}, gain, 0.0)
            .empty());
}

TEST_CASE("A device is renamed, and called that wherever its name stands", "[app][DEV-9]")
{
    UtilityRig rig;
    CHECK(rig.chain.own_name(rig.utility).empty());
    REQUIRE(rig.chain.rename_device(rig.target, rig.utility, "  Warmth ").empty());
    CHECK(rig.chain.own_name(rig.utility) == "Warmth");
    const evenflow::engine::Project& project = rig.session.project();
    CHECK(device_name(*project.track_with(rig.utility)->device(rig.utility)) == "Warmth");
    // It is found by what it is as well.
    for (const char* const text : {"warm", "utility"}) {
        CAPTURE(text);
        const auto found = find_in(project, text);
        REQUIRE(found.size() == 1);
        CHECK(found[0].name == "Warmth");
        CHECK(found[0].what == "Utility");
    }
    REQUIRE(rig.session.undo());
    CHECK(rig.chain.own_name(rig.utility).empty());
}

TEST_CASE("A device goes to the chain of another track, or says why not", "[app][TRK-40]")
{
    UtilityRig rig;
    evenflow::engine::Project& project = rig.session.project();
    const auto audio = project.add_audio_track("Strings");
    const auto at = [&](evenflow::engine::TrackId track) {
        return ChainModel::Target{.project = rig.target.project, .track = track};
    };
    std::vector<std::string> names;
    for (const ChainModel::Elsewhere& each : rig.chain.elsewhere_for(rig.utility)) {
        names.push_back(each.name);
    }
    // Not the MIDI Track, which makes no sound yet, nor where it is.
    CHECK(std::ranges::count(names, "Strings") == 1);
    CHECK(std::ranges::count(names, "Main") == 1);
    CHECK(std::ranges::count(names, rig.track().name) == 0);
    CHECK_FALSE(rig.chain.move_device(rig.utility, at(rig.track().id)).empty());
    CHECK_FALSE(rig.chain.move_device(rig.utility, rig.target).empty()); // where it is

    REQUIRE(rig.chain.move_device(rig.utility, at(audio)).empty());
    CHECK(project.track_with(rig.utility)->id == audio);
    CHECK(rig.chain.view().effects.empty());
    REQUIRE(rig.session.undo());
    CHECK(project.track_with(rig.utility)->id == rig.target.track);
}

TEST_CASE("The EQ is added with its settings and logarithmic split controls",
          "[app][EQ-1][EQ-2][EQ-3][FX-8][UI-21]")
{
    Rig rig;
    rig.session.grid().select_track(0);
    const auto target = rig.chain.view().target;
    REQUIRE(rig.chain.add_effect(target, evenflow::engine::EffectKind::eq).empty());
    const auto effect = rig.chain.view().effects.at(0);
    CHECK(effect.built_in);
    CHECK(effect.status.text == "EQ");
    REQUIRE(effect.settings.size() == evenflow::engine::EqSetting::count);
    const auto& low_split = effect.settings[evenflow::engine::EqSetting::low_split];
    const auto& high_split = effect.settings[evenflow::engine::EqSetting::high_split];
    CHECK(low_split.control.curve
          == ControlSpec::Curve::logarithmic);
    CHECK(high_split.control.curve
          == ControlSpec::Curve::logarithmic);
    CHECK(effect.settings[evenflow::engine::EqSetting::mid].control.curve
          == ControlSpec::Curve::linear);
    CHECK(low_split.control.unit == "Hz");
    CHECK(low_split.value == 250.0);
    CHECK(high_split.value == 2500.0);
    const ControlModel low_control(low_split.control);
    const ControlModel high_control(high_split.control);
    CHECK(low_control.display(low_split.value) == "250 Hz");
    CHECK(high_control.display(high_split.value) == "2.50 kHz");
    CHECK(effect.settings[evenflow::engine::EqSetting::low].control.min_text == "-inf");
    CHECK(effect.settings[evenflow::engine::EqSetting::slope].choices
          == std::vector<std::string>{"24 dB/oct", "48 dB/oct"});
}

TEST_CASE("A parametric EQ is added with its 49 settings from the table",
          "[app][FX-1][FX-8][PEQ-1][PEQ-5]")
{
    UtilityRig rig;
    REQUIRE(rig.chain.add_effect(rig.target, evenflow::engine::EffectKind::parametric_eq).empty());
    const auto effects = rig.chain.view().effects;
    REQUIRE(effects.size() == 2);
    const auto& effect = effects.back();
    CHECK(effect.status.text == "Parametric EQ");
    REQUIRE(effect.settings.size() == evenflow::engine::ParametricEqSetting::count);
    const auto& freq =
        effect.settings.at(evenflow::engine::ParametricEqSetting::band(
            2, evenflow::engine::ParametricEqSetting::frequency));
    CHECK(freq.name == "3 Freq");
    CHECK(freq.control.unit == "Hz");
    CHECK(freq.control.curve
          == ControlSpec::Curve::logarithmic);
    CHECK(freq.choices.empty());
    const auto& type = effect.settings.at(
        evenflow::engine::ParametricEqSetting::band(2, evenflow::engine::ParametricEqSetting::type));
    CHECK(type.choices.size() == evenflow::engine::ParametricEqTypes::count);
    CHECK(type.choices.at(1) == "Low Shelf");
    CHECK(effect.settings.at(evenflow::engine::ParametricEqSetting::output).name == "Output");
}

TEST_CASE("Evenflow's own effects and plugins are moved, switched and removed alike",
          "[app][FX-1][TRK-2][TRK-3]")
{
    UtilityRig rig;
    REQUIRE(rig.chain.add_effect(rig.target, choice_of(Kind::recorder_effect)).empty());
    const auto plugin = rig.chain.view().effects.at(1);
    CHECK_FALSE(plugin.built_in);
    CHECK(plugin.settings.empty());

    CHECK(rig.chain.move_effect(rig.target, rig.utility, 1).empty());
    CHECK(rig.chain.view().effects.at(1).id == rig.utility);
    CHECK(rig.chain.move_effect(rig.target, rig.utility, 0).empty());
    CHECK(rig.chain.view().effects.at(0).id == rig.utility);

    CHECK(rig.chain.set_device_enabled(rig.target, rig.utility, false).empty());
    CHECK_FALSE(rig.chain.view().effects.at(0).enabled);
    CHECK(rig.session.history().undo_name() == "Switch Device Off");

    CHECK(rig.chain.remove_effect(rig.target, rig.utility).empty());
    CHECK(rig.session.history().undo_name() == "Remove Effect");
    REQUIRE(rig.chain.view().effects.size() == 1);
    CHECK(rig.chain.view().effects.at(0).id == plugin.id);
    CHECK_FALSE(rig.chain.remove_effect(rig.target, rig.utility).empty());
}

TEST_CASE("A delay starts at Mix 30 % off a Return, and 100 % on one",
          "[app][FX-4][DLY-1]")
{
    Rig rig;
    rig.session.grid().select_track(0); // the Audio Track
    const auto audio = rig.chain.view().target;
    CHECK(rig.chain.add_effect(audio, evenflow::engine::EffectKind::delay).empty());
    const auto on_audio = rig.chain.view().effects.at(0);
    CHECK(on_audio.built_in);
    CHECK(on_audio.status.text == "Delay");
    REQUIRE(on_audio.settings.size() == evenflow::engine::DelaySetting::count);
    CHECK(on_audio.settings[evenflow::engine::DelaySetting::mix].value == 30.0);
    CHECK(on_audio.settings[evenflow::engine::DelaySetting::mix].control.unit == "%");
    CHECK(on_audio.settings[evenflow::engine::DelaySetting::synced].value == 1.0);
    CHECK(on_audio.settings[evenflow::engine::DelaySetting::linked].value == 1.0);
    CHECK(on_audio.settings[evenflow::engine::DelaySetting::left_time].value == 250.0);
    CHECK(on_audio.settings[evenflow::engine::DelaySetting::feedback].value == 40.0);
    CHECK(on_audio.settings[evenflow::engine::DelaySetting::freeze].value == 0.0);
    CHECK(on_audio.settings[evenflow::engine::DelaySetting::left_time].control.curve
          == ControlSpec::Curve::logarithmic);
    CHECK(on_audio.settings[evenflow::engine::DelaySetting::high_cut_frequency]
              .control.curve
          == ControlSpec::Curve::logarithmic);
    CHECK(on_audio.settings[evenflow::engine::DelaySetting::feedback].control.curve
          == ControlSpec::Curve::linear);

    const std::size_t sent = rig.session.grid().add_return("Echo");
    rig.session.grid().select_track(sent);
    const auto echo = rig.chain.view().target;
    CHECK(rig.chain.add_effect(echo, evenflow::engine::EffectKind::delay).empty());
    const auto on_return = rig.chain.view().effects.at(0);
    REQUIRE(on_return.settings.size() == evenflow::engine::DelaySetting::count);
    CHECK(on_return.settings[evenflow::engine::DelaySetting::mix].value == 100.0);

    // A setting of the delay is moved like any other effect's.
    rig.session.grid().select_track(0);
    CHECK(rig.chain
              .set_effect_setting(audio, on_audio.id,
                                  evenflow::engine::DelaySetting::left_note,
                                  static_cast<double>(evenflow::engine::DelayNote::quarter))
              .empty());
    CHECK(rig.session.project()
              .tracks()
              .at(0)
              .device<evenflow::engine::EffectDevice>(on_audio.id)
              ->values[evenflow::engine::DelaySetting::left_note]
          == static_cast<double>(evenflow::engine::DelayNote::quarter));
}

TEST_CASE("The filter's settings are shown with their choices and curves",
          "[app][FX-1][FX-8][FLT-1][FLT-2][FLT-4][FLT-5][FX-4][UI-21]")
{
    Rig rig;
    rig.session.grid().select_track(0);
    const auto target = rig.chain.view().target;
    REQUIRE(rig.chain.add_effect(target, evenflow::engine::EffectKind::filter).empty());
    const auto effect = rig.chain.view().effects.at(0);
    CHECK(effect.built_in);
    CHECK(effect.status.text == "Filter");
    REQUIRE(effect.settings.size() == evenflow::engine::FilterSetting::count);
    using Setting = evenflow::engine::FilterSetting;
    CHECK(effect.settings[Setting::type].choices
          == std::vector<std::string>{"Low Pass", "High Pass", "Band Pass", "Notch"});
    CHECK(effect.settings[Setting::slope].choices
          == std::vector<std::string>{"12 dB/oct", "24 dB/oct"});
    CHECK(effect.settings[Setting::slope].value == 1.0);
    CHECK(effect.settings[Setting::frequency].control.unit == "Hz");
    CHECK(effect.settings[Setting::frequency].control.curve
          == ControlSpec::Curve::logarithmic);
    CHECK(effect.settings[Setting::attack].control.curve == ControlSpec::Curve::cubic);
    CHECK(effect.settings[Setting::lfo].control.curve == ControlSpec::Curve::cubic);
    CHECK(effect.settings[Setting::envelope].control.curve == ControlSpec::Curve::centred_cubic);
    CHECK(effect.settings[Setting::lfo_rate].control.curve
          == ControlSpec::Curve::logarithmic);
    CHECK(effect.settings[Setting::lfo_waveform].choices.size() == 6);
    CHECK(effect.settings[Setting::lfo_cycle].choices.size() == 22);
    CHECK(effect.settings[Setting::lfo_synced].value == 1.0);
    CHECK(effect.settings[Setting::mix].value == 100.0);
    CHECK(effect.settings[Setting::mix].control.unit == "%");
}

TEST_CASE("MIDI effects are added before the Instrument, with one or without", "[app][MFX-1][MFX-6]")
{
    using evenflow::engine::EffectKind;
    UtilityRig rig;
    CHECK_FALSE(rig.chain.add_effect(rig.chain.view().target, EffectKind::note_length).empty());
    CHECK(rig.chain.view().midi_effects == 0);

    rig.session.grid().select_track(rig.midi);
    const auto midi = rig.chain.view().target;
    CHECK(rig.chain.add_effect(midi, EffectKind::note_length).empty());
    CHECK(rig.chain.choose_instrument(midi, choice_of(Kind::recorder_instrument)).empty());
    CHECK(rig.chain.add_effect(midi, EffectKind::utility).empty());
    CHECK(rig.chain.add_effect(midi, EffectKind::note_length).empty());
    auto view = rig.chain.view();
    REQUIRE(view.effects.size() == 3);
    CHECK(view.midi_effects == 2);
    CHECK(view.effects[0].status.text == "Note length");
    CHECK(view.effects[2].status.text == "Utility");
    CHECK(view.instrument);

    const auto first = view.effects[0].id;
    CHECK(rig.chain.move_effect(midi, first, 1).empty());
    CHECK(rig.chain.view().effects[1].id == first);
    CHECK(rig.chain.remove_effect(midi, first).empty());
    CHECK(rig.chain.view().midi_effects == 1);

    // Another track's notes, before or after them.
    CHECK_FALSE(rig.chain.set_midi_input_before_effects(midi, true).empty());
    const auto other = rig.session.project().add_midi_track("Other");
    CHECK(rig.chain.set_midi_input_track(midi, other).empty());
    CHECK(rig.chain.set_midi_input_before_effects(midi, true).empty());
    CHECK(rig.chain.view().midi_input.source.before_effects);
}

TEST_CASE("The card of the Classic Filter shows the settings of its character", "[app][CLF-1][CLF-2]")
{
    using namespace evenflow::engine;
    using S = ClassicFilterSetting;
    UtilityRig rig;
    const auto track = rig.target;
    REQUIRE(rig.chain.add_effect(track, EffectKind::classic_filter).empty());
    const auto effect = [&] {
        const auto effects = rig.chain.view().effects;
        return *std::ranges::find(effects, EffectKind::classic_filter, &ChainModel::EffectView::kind);
    };
    const auto shown = [&] {
        std::vector<std::string> names;
        const auto view = effect();
        for (const std::size_t n : ChainModel::settings_shown(EffectKind::classic_filter, view.settings)) {
            names.push_back(view.settings[n].name);
        }
        return names;
    };
    const auto set = [&](std::size_t setting, double value) {
        CHECK(rig.chain.set_effect_setting(track, effect().id, setting, value).empty());
    };
    using Names = std::vector<std::string>;
    CHECK(shown()
          == Names{"Character", "Frequency", "Resonance", "Drive", "Bass Compensation", "Quality",
                   "Mix"});
    set(S::bass_compensation, 40.0);
    set(S::resonance, 60.0);
    set(S::character, static_cast<double>(ClassicFilterCharacter::low_pass_gate));
    CHECK(shown() == Names{"Character", "Open", "Decay", "Mode", "Drive", "Quality", "Mix"});
    // What this one does not have keeps its value.
    set(S::character, static_cast<double>(ClassicFilterCharacter::ladder));
    CHECK(effect().settings[S::bass_compensation].value == 40.0);
    CHECK(effect().settings[S::resonance].value == 60.0);
}

TEST_CASE("The card of a MIDI effect shows the settings that do something", "[app][UI-162]")
{
    using namespace evenflow::engine;
    UtilityRig rig;
    rig.session.grid().select_track(rig.midi);
    const auto midi = rig.chain.view().target;
    const auto shown = [&](EffectKind kind) {
        std::vector<std::string> names;
        for (const auto& effect : rig.chain.view().effects) {
            if (effect.kind == kind) {
                for (const std::size_t n : ChainModel::settings_shown(kind, effect.settings)) {
                    names.push_back(effect.settings[n].name);
                }
            }
        }
        return names;
    };
    const auto set = [&](EffectKind kind, std::size_t setting, double value) {
        for (const auto& effect : rig.chain.view().effects) {
            if (effect.kind == kind) {
                CHECK(rig.chain.set_effect_setting(midi, effect.id, setting, value).empty());
            }
        }
    };
    using Names = std::vector<std::string>;
    for (const EffectKind kind : {EffectKind::note_length, EffectKind::velocity, EffectKind::random,
                                  EffectKind::arpeggiator, EffectKind::chord}) {
        REQUIRE(rig.chain.add_effect(midi, kind).empty());
    }
    CHECK(shown(EffectKind::note_length) == Names{"Length", "Note", "At Release"});
    set(EffectKind::note_length, NoteLengthSetting::unit, NoteLengthSetting::by_share);
    CHECK(shown(EffectKind::note_length) == Names{"Length", "Share", "At Release"});
    CHECK(shown(EffectKind::velocity) == Names{"Mode", "Low", "High", "Curve"});
    set(EffectKind::velocity, VelocitySetting::mode, 1.0);
    CHECK(shown(EffectKind::velocity) == Names{"Mode", "Value"});
    CHECK(shown(EffectKind::random).size() == NoteRandomSetting::scale);
    set(EffectKind::random, NoteRandomSetting::in_scale, 1.0);
    CHECK(shown(EffectKind::random).size() == NoteRandomSetting::scale + 2);
    set(EffectKind::random, NoteRandomSetting::scale + EffectScaleSetting::name,
        static_cast<double>(named_scales().size()));
    CHECK(shown(EffectKind::random).size() == NoteRandomSetting::count);
    // The pattern is in the picture.
    CHECK(shown(EffectKind::arpeggiator)
          == Names{"Order", "Octaves", "Rate In", "Rate", "Gate", "Swing", "Repeats", "Hold",
                   "Start Again", "Pattern"});
    set(EffectKind::arpeggiator, ArpeggiatorSetting::pattern, 1.0);
    CHECK(shown(EffectKind::arpeggiator).back() == "Steps");
    CHECK(shown(EffectKind::chord)
          == Names{"In Scale", "Strum", "Strum Direction", "Note 1", "Note 1 Interval",
                   "Note 1 Velocity", "Note 2", "Note 2 Interval", "Note 2 Velocity", "Note 3"});
}
