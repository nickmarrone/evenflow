// SPDX-License-Identifier: AGPL-3.0-or-later

// Every kind of Destination (MOD-12) through what each must do: be saved and read
// again, be copied with its track, say whether it is there, refuse a Range
// mapping's end that is not a number, say how far it reaches, and be read from
// the engine. A kind added to ModulationDestination fails the static_assert below
// until it has an example here.

#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <limits>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace evenflow::engine;

namespace {

// A Project with one Destination of every kind, each moved by an LFO.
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
    LayerId layer = project.add_layer(audio, stack);
    MacroId macro = project.add_macro(audio, stack);
    ModulatorId lfo = project.add_lfo(audio);
    ModulatorId other = project.add_lfo(audio);
    AmountId first = project.add_offset(lfo, TrackPanDestination{audio}, 0.5);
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
        ModulatorSettingDestination{.modulator = other, .setting = LfoSetting::rate},
        LayerSettingDestination{.layer = layer, .setting = LayerSetting::volume},
        LayerSelectorDestination{stack},
        MacroDestination{macro},
    };

    EveryKind()
    {
        for (const ModulationDestination& destination : destinations) {
            if (!std::holds_alternative<TrackPanDestination>(destination)) { // mapped already
                (void)project.add_offset(lfo, destination, 0.25);
            }
        }
    }
};

} // namespace

TEST_CASE("Every kind of Destination does what each must",
          "[engine][MOD-12][MOD-3][PRJ-2]")
{
    static_assert(std::variant_size_v<ModulationDestination> == 13,
                  "a new kind of Destination needs an example in EveryKind");
    EveryKind every;
    REQUIRE(every.destinations.size() == std::variant_size_v<ModulationDestination>);
    std::set<std::size_t> kinds;
    for (const ModulationDestination& destination : every.destinations) {
        kinds.insert(destination.index());
    }
    CHECK(kinds.size() == every.destinations.size());

    SECTION("each kind has its own key")
    {
        std::set<std::string_view> keys;
        for (const ModulationDestination& destination : every.destinations) {
            const std::string_view key = destination_key(destination);
            CHECK(destination_keys()[destination.index()] == key);
            keys.insert(key);
        }
        CHECK(keys.size() == every.destinations.size());
    }

    SECTION("a document keeps each")
    {
        const Project reopened =
            read_project_document(project_document(every.project), every.project.folder());
        CHECK(reopened.amounts() == every.project.amounts());
    }

    SECTION("each is there, and one of ids nothing has is not")
    {
        const std::vector<std::pair<TrackId, TrackId>> tracks{{every.audio, TrackId{900}},
                                                              {every.midi, TrackId{901}},
                                                              {every.room, TrackId{902}}};
        const std::vector<std::pair<DeviceId, DeviceId>> devices{{every.level, DeviceId{910}},
                                                                 {every.plugin, DeviceId{911}},
                                                                 {every.effect, DeviceId{912}},
                                                                 {every.gate, DeviceId{913}},
                                                                 {every.stack, DeviceId{914}}};
        const std::vector<std::pair<AmountId, AmountId>> amounts{{every.first, AmountId{920}}};
        const std::vector<std::pair<ModulatorId, ModulatorId>> modulators{
            {every.other, ModulatorId{930}}};
        const std::vector<std::pair<LayerId, LayerId>> layers{{every.layer, LayerId{940}}};
        const std::vector<std::pair<MacroId, MacroId>> macros{{every.macro, MacroId{950}}};
        for (const ModulationDestination& destination : every.destinations) {
            INFO(destination_key(destination));
            CHECK(every.project.has(destination));
            const auto copy = copied_destination(
                destination, {.tracks = tracks,
                              .devices = devices,
                              .layers = layers,
                              .macros = macros,
                              .amounts = amounts,
                              .modulators = modulators});
            REQUIRE(copy);
            CHECK(copy->index() == destination.index());
            CHECK(*copy != destination);
            CHECK_FALSE(every.project.has(*copy));
        }
    }

    SECTION("a copied track's Destinations are the copy's")
    {
        const std::size_t before = every.project.amounts().size();
        const TrackId copy = every.project.duplicate_track(every.audio);
        const auto& amounts = every.project.amounts();
        REQUIRE(amounts.size() > before);
        for (std::size_t n = before; n < amounts.size(); ++n) {
            INFO(destination_key(amounts[n].destination));
            CHECK(every.project.has(amounts[n].destination));
            CHECK_FALSE(std::find(every.destinations.begin(), every.destinations.end(),
                                  amounts[n].destination)
                        != every.destinations.end());
        }
        CHECK(every.project.track(copy).devices.size()
              == every.project.track(every.audio).devices.size());
    }

    SECTION("no end of a Range mapping is NaN, and each reaches as far as it is known")
    {
        const DestinationSurroundings surroundings{.plugins = nullptr, .cv_span = {}};
        for (const ModulationDestination& destination : every.destinations) {
            INFO(destination_key(destination));
            CHECK(range_end_refusal(every.project, destination,
                                    std::numeric_limits<double>::quiet_NaN()));
            const auto reach = destination_reach(every.project, surroundings, destination);
            // Of a plugin that is not loaded nothing is known.
            CHECK(reach.has_value()
                  != std::holds_alternative<PluginParameterDestination>(destination));
            if (reach) {
                CHECK_FALSE(range_end_refusal(every.project, destination, reach->base_value));
            }
        }
    }

    SECTION("the engine has no value of any before it plays")
    {
        Engine engine;
        engine.update(every.project);
        for (const ModulationDestination& destination : every.destinations) {
            INFO(destination_key(destination));
            CHECK_FALSE(engine.modulated(destination));
        }
    }
}
