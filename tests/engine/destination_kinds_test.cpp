// SPDX-License-Identifier: AGPL-3.0-or-later

// Every kind of Destination (MOD-12) through what each must do: be saved and read
// again, be copied with its track, say whether it is there, refuse a Range
// mapping's end that is not a number, say how far it reaches, and be read from
// the engine. A kind added to ModulationDestination fails the static_assert below
// until it has an example here.

#include "../support/mappings.hpp"

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/preset.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::mappings_of;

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
        MainVolumeDestination{},
        NotesJackDestination{.to = midi, .jack = NotesJack::gate},
        CrossfaderDestination{},
        GrooveAmountDestination{},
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
    static_assert(std::variant_size_v<ModulationDestination> == 17,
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
            // There is one Main, always.
            if (std::holds_alternative<MainVolumeDestination>(destination)
                || std::holds_alternative<CrossfaderDestination>(destination)
                || std::holds_alternative<GrooveAmountDestination>(destination)) {
                CHECK_FALSE(copied_destination(destination, {.tracks = tracks}));
                continue;
            }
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
        const std::size_t before = mappings_of(every.project).size();
        const TrackId copy = every.project.duplicate_track(every.audio);
        const std::vector<ModulationAmount> amounts = mappings_of(every.project);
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

TEST_CASE("A Lane of every kind of Destination is saved, opened, undone, copied and removed with "
          "what it belongs to",
          "[engine][AUT-1][AUT-2][AUT-20][MIX-14][PRJ-45][PRJ-47]")
{
    EveryKind every;
    Project& project = every.project;
    const DestinationSurroundings surroundings{.plugins = nullptr, .cv_span = {}};
    const ProjectSnapshot before = project.snapshot();
    std::size_t automated = 0;
    for (const ModulationDestination& destination : every.destinations) {
        INFO(destination_key(destination));
        const auto reach = destination_reach(project, surroundings, destination);
        const double value = reach ? reach->base_value : 0.25;
        const AutomationPoints points{
            {.tick = 0, .value = value, .curve = 0.5},
            {.tick = 480 + static_cast<Tick>(automated), .value = value, .hold = true},
            {.tick = 480 + static_cast<Tick>(automated), .value = value}};
        // All but the pitch of a voice and what makes notes of CV, which have no value of
        // their own.
        if (std::holds_alternative<VoicePitchDestination>(destination)
            || std::holds_alternative<NotesJackDestination>(destination)) {
            CHECK_FALSE(can_be_automated(destination));
            CHECK_THROWS_AS(project.set_automation(destination, points), std::invalid_argument);
            continue;
        }
        CHECK(can_be_automated(destination));
        project.set_automation(destination, points);
        REQUIRE(project.lane(destination) != nullptr);
        CHECK(project.lane(destination)->points() == points);
        ++automated;
    }
    REQUIRE(project.lanes().size() == every.destinations.size() - 2);
    CHECK(automated == project.lanes().size());

    SECTION("saved and opened")
    {
        const Project reopened =
            read_project_document(project_document(project), project.folder());
        CHECK(reopened.lanes() == project.lanes());
        CHECK(project_document(reopened) == project_document(project));
    }

    SECTION("undone and redone, sharing the points")
    {
        const ProjectSnapshot after = project.snapshot(&before);
        CHECK_FALSE(after == before);
        const auto lanes = project.lanes();
        project.restore(before);
        CHECK(project.lanes().empty());
        project.restore(after);
        CHECK(project.lanes() == lanes);
        CHECK(project.lanes().front().shared_points() == lanes.front().shared_points());
    }

    SECTION("copied with its track, the originals staying as they are")
    {
        const auto lanes = project.lanes();
        for (const TrackId track : {every.audio, every.midi}) {
            (void)project.duplicate_track(track);
        }
        // Main's, the crossfader's and that of the groove are not on a track.
        REQUIRE(project.lanes().size() == 2 * lanes.size() - 3);
        for (std::size_t n = 0; n < project.lanes().size(); ++n) {
            const AutomationLane& lane = project.lanes()[n];
            INFO(destination_key(lane.destination));
            CHECK(project.has(lane.destination));
            if (n < lanes.size()) {
                CHECK(lane == lanes[n]);
                continue;
            }
            CHECK(std::ranges::find(lanes, lane.destination, &AutomationLane::destination)
                  == lanes.end());
            const auto original = std::ranges::find_if(lanes, [&](const AutomationLane& one) {
                return one.destination.index() == lane.destination.index();
            });
            REQUIRE(original != lanes.end());
            CHECK(original->shared_points() == lane.shared_points());
        }
    }

    SECTION("removed with its track")
    {
        project.remove_track(every.audio);
        REQUIRE(project.lanes().size() == 3);
        for (const ModulationDestination& stays :
             {ModulationDestination{MainVolumeDestination{}},
              ModulationDestination{CrossfaderDestination{}},
              ModulationDestination{GrooveAmountDestination{}}}) {
            CHECK(std::ranges::find(project.lanes(), stays, &AutomationLane::destination)
                  != project.lanes().end());
        }
    }
}

TEST_CASE("A Lane goes with the one thing it is on", "[engine][AUT-20][AUT-1]")
{
    EveryKind every;
    Project& project = every.project;
    const ModulationDestination width =
        EffectSettingDestination{.device = every.effect, .setting = UtilitySetting::width};
    const ModulationDestination rate =
        ModulatorSettingDestination{.modulator = every.other, .setting = LfoSetting::rate};
    const ModulationDestination strength = AmountDestination{every.first};
    const ModulationDestination selector = LayerSelectorDestination{every.stack};
    const auto put = [&](const ModulationDestination& destination, double value) {
        project.set_automation(destination, {{.tick = 96, .value = value}});
    };
    put(width, 0.5);
    put(rate, 2.0);
    put(strength, 0.1);
    put(selector, 64.0);

    SECTION("a Modulator that is copied, its Amounts or not")
    {
        const bool with_amounts = GENERATE(false, true);
        const ModulatorId copy = project.duplicate_modulator(every.other, with_amounts);
        const AutomationLane* const lane = project.lane(
            ModulatorSettingDestination{.modulator = copy, .setting = LfoSetting::rate});
        REQUIRE(lane != nullptr);
        CHECK(lane->points() == project.lane(rate)->points());
        CHECK(project.lanes().size() == 5);
    }
    SECTION("a Device that is pasted")
    {
        const auto copies = project.paste_devices(project, {every.effect, every.stack},
                                                  every.audio, std::nullopt, std::nullopt);
        CHECK(project.lane(EffectSettingDestination{.device = copies[0],
                                                    .setting = UtilitySetting::width})
              != nullptr);
        CHECK(project.lane(LayerSelectorDestination{copies[1]}) != nullptr);
    }
    SECTION("an Amount, a Modulator and a Device that are removed")
    {
        project.remove_amount(every.first);
        CHECK(project.lane(strength) == nullptr);
        project.remove_modulator(every.other);
        CHECK(project.lane(rate) == nullptr);
        project.remove_device(every.audio, every.effect);
        CHECK(project.lane(width) == nullptr);
        CHECK(project.lanes().size() == 1);
    }
    SECTION("not into a preset")
    {
        const Preset preset = make_preset(project, every.stack, {});
        CHECK(preset.content.lanes().empty());
        CHECK(make_preset(project, every.other).content.lanes().empty());
        // The Lane of the one that gets its settings stays.
        project.replace_settings(every.stack, preset.content, std::get<DeviceId>(preset.what));
        CHECK(project.lane(selector) != nullptr);
    }
}

TEST_CASE("The points of a Lane are in order, two at a tick at most, and values it can have",
          "[engine][AUT-1][AUT-4]")
{
    Project project{std::filesystem::temp_directory_path(), 1};
    const TrackId track = project.add_audio_track("Audio");
    const ModulationDestination volume = TrackVolumeDestination{track};
    const auto refused = [&](const AutomationPoints& points) {
        CHECK_THROWS_AS(project.set_automation(volume, points), std::invalid_argument);
        CHECK(project.lanes().empty());
    };
    refused({{.tick = -1}});
    refused({{.tick = 10}, {.tick = 9}});
    refused({{.tick = 10}, {.tick = 10}, {.tick = 10}});
    refused({{.tick = 0, .value = std::numeric_limits<double>::quiet_NaN()}});
    refused({{.tick = 0, .curve = 1.5}});
    refused({{.tick = 0, .curve = std::numeric_limits<double>::quiet_NaN()}});
    CHECK_THROWS_AS(project.set_automation(TrackPanDestination{TrackId{99}}, {{.tick = 0}}),
                    std::out_of_range);

    // Silence, and louder than it can be.
    constexpr double silence = -std::numeric_limits<double>::infinity();
    project.set_automation(volume, {{.tick = 5, .value = silence}, {.tick = 9, .value = 20.0}});
    CHECK(project.lane(volume)->points()[1].value == MixerStrip::max_volume_db);
    const Project opened = read_project_document(project_document(project), project.folder());
    CHECK(opened.lanes() == project.lanes());

    // Each point on a line of its own (PRJ-45).
    const std::string document = project_document(project);
    const std::size_t first = document.find("\"tick\": 5");
    const std::size_t second = document.find("\"tick\": 9");
    REQUIRE(first != std::string::npos);
    REQUIRE(second != std::string::npos);
    CHECK(std::count(document.begin() + static_cast<std::ptrdiff_t>(first),
                     document.begin() + static_cast<std::ptrdiff_t>(second), '\n')
          == 1);

    project.set_automation(volume, {});
    CHECK(project.lanes().empty());
    CHECK(project_document(project).find("automation") == std::string::npos);

    // A document that is wrong is refused.
    std::string wrong = document;
    wrong.replace(first, 9, "\"tick\": 12");
    CHECK_THROWS_AS(read_project_document(wrong, project.folder()), ProjectFileError);
}
