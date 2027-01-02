// SPDX-License-Identifier: AGPL-3.0-or-later

// What every control a mapping reaches is shown to do (MOD-5, MOD-6), for every
// kind of Destination (MOD-12): the same ControlModulation, from the Project and
// the engine, and the same refusal while a Range mapping sets it.

#include <evenflow/app/control_modulation.hpp>
#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <set>
#include <string>
#include <variant>
#include <vector>

using namespace evenflow::engine;
using evenflow::app::control_modulation;
using evenflow::app::ControlModulation;

namespace {

// A Project with one Destination of every kind, each moved by an Offset of an LFO.
struct EveryKind {
    Project project{std::filesystem::temp_directory_path(), 1};
    TrackId audio = project.add_audio_track("Audio");
    TrackId midi = project.add_midi_track("Notes");
    TrackId room = project.add_return("Room");
    DeviceId level = project.add_device(audio, CvLevelDevice{.output = "Mod"});
    DeviceId plugin = project.add_device(
        audio, PluginDevice{.plugin_id = "org.example.effect", .name = "Effect"});
    DeviceId effect = project.add_device(audio, EffectDevice{});
    DeviceId gate = project.add_device(midi, PitchGateDevice{});
    DeviceId stack = project.add_device(audio, StackDevice{});
    MacroId macro = project.add_macro(audio, stack);
    LayerId layer = project.add_layer(audio, stack);
    ModulatorId lfo = project.add_lfo(audio);
    ModulatorId other = project.add_lfo();
    AmountId first = project.add_offset(lfo, TrackPanDestination{midi}, 0.5);
    std::vector<ModulationDestination> destinations{
        TrackVolumeDestination{audio},
        CvLevelDestination{level},
        AmountDestination{first},
        PluginParameterDestination{.device = plugin, .parameter = 3},
        VoicePitchDestination{.device = gate, .voice = 0},
        TrackPanDestination{audio},
        TrackMuteDestination{audio},
        SendLevelDestination{.track = audio, .to = room},
        EffectSettingDestination{.device = effect, .setting = UtilitySetting::width},
        evenflow::engine::ModulatorSettingDestination{.modulator = other,
                                                      .setting = evenflow::engine::LfoSetting::shape},
        LayerSettingDestination{.layer = layer, .setting = LayerSetting::pan},
        LayerSelectorDestination{stack},
        MacroDestination{macro},
        evenflow::engine::MainVolumeDestination{},
        evenflow::engine::NotesJackDestination{.to = midi,
                                               .jack = evenflow::engine::NotesJack::velocity},
        evenflow::engine::CrossfaderDestination{},
        evenflow::engine::GrooveAmountDestination{},
    };
    std::vector<AmountId> amounts;

    EveryKind()
    {
        for (const ModulationDestination& destination : destinations) {
            amounts.push_back(project.add_offset(lfo, destination, 0.25));
        }
    }
};

} // namespace

TEST_CASE("Every control a mapping reaches shows its modulation, and is taken over while driven",
          "[app][MOD-5][MOD-6][MOD-12][MOD-24][MOD-25][UI-92][TOOL-51]")
{
    static_assert(std::variant_size_v<ModulationDestination> == 17,
                  "a new kind of Destination needs an example in EveryKind");
    EveryKind every;
    std::set<std::size_t> kinds;
    for (const ModulationDestination& destination : every.destinations) {
        kinds.insert(destination.index());
    }
    REQUIRE(kinds.size() == std::variant_size_v<ModulationDestination>);
    Engine engine;
    engine.update(every.project);

    SECTION("an Offset moves each, which can still be changed")
    {
        for (const ModulationDestination& destination : every.destinations) {
            INFO(destination_key(destination));
            const ControlModulation shown = control_modulation(every.project, engine, destination);
            CHECK(shown.modulated);
            CHECK_FALSE(shown.driven);
            CHECK_FALSE(shown.now); // the engine has not played
            CHECK_FALSE(evenflow::app::take_over(every.project, engine, destination, 0.0));
        }
    }

    SECTION("a mapped one names its Sources by their tags, a Range first (UI-92)")
    {
        const ModulationDestination volume = TrackVolumeDestination{every.audio};
        const NoteValueSource velocity{.track = every.midi, .value = NoteValue::velocity};
        const AmountId second = every.project.add_offset(every.other, volume, 0.1);
        every.project.add_offset(velocity, volume, 0.1);
        every.project.set_amount_range(second, -6.0, 0.0);
        const ControlModulation shown = control_modulation(every.project, engine, volume);
        std::string tags;
        for (const ControlModulation::From& from : shown.sources) {
            tags += from.tag + " ";
        }
        CHECK(tags == "L2 L1 N1 ");
        CHECK(shown.sources.front().range);
        CHECK(shown.sources.front().source == ModulationSource{every.other});
        CHECK(shown.sources.front().kind == evenflow::app::look::Source::lfo);
        CHECK(shown.sources.back().kind == evenflow::app::look::Source::note);
    }

    SECTION("with nothing mapped, there is nothing to show")
    {
        const ModulationDestination other = TrackVolumeDestination{every.midi};
        CHECK(control_modulation(every.project, engine, other)
              == ControlModulation{.destination = other});
        CHECK_FALSE(control_modulation(every.project, engine, other).any());
        CHECK_FALSE(evenflow::app::take_over(every.project, engine, other, 0.0));
        CHECK(engine.controllers().all_held().empty());
    }

    SECTION("a Range mapping sets each, and each says so alike")
    {
        const DestinationSurroundings surroundings{.plugins = nullptr, .cv_span = {}};
        for (std::size_t n = 0; n < every.destinations.size(); ++n) {
            const ModulationDestination& destination = every.destinations[n];
            INFO(destination_key(destination));
            const auto reach = destination_reach(every.project, surroundings, destination);
            const double end = reach ? reach->base_value : 0.5;
            every.project.set_amount_range(every.amounts[n], end, end);
            const ControlModulation shown = control_modulation(every.project, engine, destination);
            CHECK(shown.driven);
            CHECK_FALSE(shown.modulated);
            CHECK(shown.low == end);
            CHECK(shown.high == end);
            CHECK_FALSE(shown.held);

            // Its control takes it over, and shows what the hand has set.
            CHECK(evenflow::app::take_over(every.project, engine, destination, 0.25));
            const ControlModulation held = control_modulation(every.project, engine, destination);
            CHECK(held.held);
            CHECK(held.shown(7.0) == 0.25);
            REQUIRE(held.destination);
            engine.controllers().release(*held.destination);
            CHECK_FALSE(control_modulation(every.project, engine, destination).held);
        }
    }

    SECTION("once the engine has played, each is where the engine has it")
    {
        engine.update(every.project);
        const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64,
                                 .output_channels = 2};
        OfflineRenderer renderer(engine, stereo);
        (void)renderer.render(4800);
        for (const ModulationDestination& destination : every.destinations) {
            INFO(destination_key(destination));
            CHECK(control_modulation(every.project, engine, destination).now
                  == engine.modulated(destination));
        }
        CHECK(control_modulation(every.project, engine, TrackVolumeDestination{every.audio}).now);
    }
}

TEST_CASE("A control follows its Lane while that counts, and else is its own",
          "[app][AUT-10][AUT-7]")
{
    EveryKind every;
    const ModulationDestination volume = TrackVolumeDestination{every.midi};
    every.project.set_track_volume(every.midi, -3.0);
    every.project.set_automation(volume, {{.tick = 0, .value = -12.0}});
    Engine engine;
    engine.update(every.project);
    evenflow::engine::OfflineRenderer renderer(
        engine, {.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2});
    (void)renderer.render(6400);
    const ControlModulation shown = control_modulation(every.project, engine, volume);
    CHECK(shown.automated);
    CHECK_FALSE(shown.any());
    CHECK(shown.shown(-3.0) == Catch::Approx(-12.0));

    // A Range mapping goes before it.
    const AmountId amount = every.project.add_offset(every.other, volume, 0.1);
    engine.update(every.project);
    (void)renderer.render(6400);
    CHECK(control_modulation(every.project, engine, volume).automated);
    every.project.set_amount_range(amount, -6.0, 0.0);
    engine.update(every.project);
    (void)renderer.render(6400);
    CHECK_FALSE(control_modulation(every.project, engine, volume).automated);

    every.project.remove_amount(amount);
    every.project.set_automation(volume, {});
    engine.update(every.project);
    (void)renderer.render(6400);
    CHECK(control_modulation(every.project, engine, volume).shown(-3.0) == -3.0);
}

TEST_CASE("A control follows the clip that plays, and is taken over only then",
          "[app][CLA-1][AUT-10][MOD-26]")
{
    EveryKind every;
    const ModulationDestination volume = TrackVolumeDestination{every.midi};
    const ClipId clip = every.project.create_midi_clip(every.midi, 0).id;
    every.project.set_clip_automation(clip, volume, {{.tick = 0, .value = -12.0}});
    every.project.set_launch_quantization(LaunchQuantization::none());
    Engine engine;
    engine.update(every.project);
    evenflow::engine::OfflineRenderer renderer(
        engine, {.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2});
    (void)renderer.render(6400);
    CHECK(control_modulation(every.project, engine, volume).shown(-3.0) == -3.0);
    CHECK_FALSE(evenflow::app::take_over(every.project, engine, volume, -6.0));

    REQUIRE(engine.launch_clip(every.midi, clip));
    (void)renderer.render(6400);
    const ControlModulation shown = control_modulation(every.project, engine, volume);
    CHECK(shown.automated);
    CHECK_FALSE(shown.lane);
    CHECK(shown.shown(-3.0) == Catch::Approx(-12.0));
    CHECK(evenflow::app::take_over(every.project, engine, volume, -6.0));
    (void)renderer.render(6400);
    CHECK(control_modulation(every.project, engine, volume).held);
    CHECK(control_modulation(every.project, engine, volume).shown(-3.0) == Catch::Approx(-6.0));
}
