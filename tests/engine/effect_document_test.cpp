// SPDX-License-Identifier: AGPL-3.0-or-later

// The effects that come with Evenflow as the Project holds them (FX-1, FX-2):
// their settings, as the document has them, and as Destinations. What they do to
// the sound is in utility_effect_test.cpp, eq_effect_test.cpp and
// effect_playback_test.cpp.

#include "reopened.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Approx;
using evenflow::test::reopened;
using evenflow::test::mappings_of;

namespace {

constexpr double silent = -std::numeric_limits<double>::infinity();

Project empty_project()
{
    return Project(std::filesystem::temp_directory_path(), 1);
}

// Whether two are the same, as far as a document tells.
bool same(const Project& one, const Project& other)
{
    return project_document(one) == project_document(other)
           && one.main().devices == other.main().devices && one.amounts() == other.amounts();
}

// The document with `from`, which it has once, as `to`.
std::string changed(std::string document, const std::string& from, const std::string& to)
{
    const std::size_t place = document.find(from);
    REQUIRE(place != std::string::npos);
    REQUIRE(document.find(from, place + 1) == std::string::npos);
    return document.replace(place, from.size(), to);
}

// A track with a utility on it, and an LFO.
struct Fixture {
    Project project = empty_project();
    TrackId track = project.add_audio_track("Drums");
    DeviceId effect = project.add_device(track, EffectDevice::of(EffectKind::utility));
    ModulatorId lfo = project.add_lfo(track);

    [[nodiscard]] double value(std::size_t setting) const
    {
        return project.track(track).device<EffectDevice>(effect)->values[setting];
    }
    [[nodiscard]] EffectSettingDestination to(std::size_t setting) const
    {
        return {.device = effect, .setting = setting};
    }
};

} // namespace

TEST_CASE("Every effect's table says what each setting can be", "[engine][FX-1][FX-2]")
{
    std::size_t place = 0;
    for (const EffectType& type : effect_types()) {
        INFO(type.name);
        CHECK(&effect_type(type.kind) == &type);
        CHECK(static_cast<std::size_t>(type.kind) == place++);
        CHECK(type.initial().size() == type.settings.size());
        for (std::size_t n = 0; n < type.settings.size(); ++n) {
            const EffectSetting& setting = type.settings[n];
            INFO(setting.key);
            CHECK(type.setting(setting.key) == n);
            CHECK_FALSE(setting.name.empty());
            CHECK_FALSE(setting.refusal(setting.initial));
            CHECK_FALSE(setting.refusal(setting.min));
            CHECK_FALSE(setting.refusal(setting.max));
            CHECK(setting.refusal(setting.max + 1.0));
            CHECK(setting.refusal(std::nan("")));
            CHECK((setting.type == EffectSetting::Type::list) == !setting.choices.empty());
            // Its whole range can be modulated.
            const DestinationRange range = setting.range();
            CHECK((range.curve == DestinationRange::Curve::logarithmic)
                  == (setting.curve == EffectSetting::Curve::logarithmic));
            CHECK_THAT(range.value_at(0.0), WithinAbs(setting.base_of(setting.min), 1e-12));
            CHECK_THAT(range.value_at(1.0), WithinAbs(setting.base_of(setting.max), 1e-9));
        }
        CHECK_FALSE(type.setting("no such setting"));
    }
}

TEST_CASE("A utility starts with settings that change nothing",
          "[engine][UTL-1][UTL-2][UTL-3][UTL-4]")
{
    const Fixture fixture;
    CHECK(fixture.value(UtilitySetting::sides) == static_cast<double>(UtilitySides::stereo));
    CHECK(fixture.value(UtilitySetting::phase_left) == 0.0);
    CHECK(fixture.value(UtilitySetting::phase_right) == 0.0);
    CHECK(fixture.value(UtilitySetting::width) == 100.0);
    CHECK(fixture.value(UtilitySetting::gain) == 0.0);
}

TEST_CASE("An EQ starts with settings that change nothing",
          "[engine][EQ-1][EQ-2][EQ-3]")
{
    Project project = empty_project();
    const TrackId track = project.add_audio_track("Drums");
    const DeviceId effect = project.add_device(track, EffectDevice::of(EffectKind::eq));
    const std::vector<double> values =
        project.track(track).device<EffectDevice>(effect)->values;
    REQUIRE(values.size() == EqSetting::count);
    CHECK(values[EqSetting::low] == 0.0);
    CHECK(values[EqSetting::mid] == 0.0);
    CHECK(values[EqSetting::high] == 0.0);
    CHECK(values[EqSetting::low_kill] == 0.0);
    CHECK(values[EqSetting::mid_kill] == 0.0);
    CHECK(values[EqSetting::high_kill] == 0.0);
    CHECK(values[EqSetting::low_split] == 250.0);
    CHECK(values[EqSetting::high_split] == 2500.0);
    CHECK(values[EqSetting::slope] == static_cast<double>(EqSlope::twenty_four));
}

TEST_CASE("An EQ's settings are limited, saved by key and opened again",
          "[engine][PRJ-2][PRJ-3][EQ-1][EQ-2][EQ-3]")
{
    Project project = empty_project();
    const TrackId track = project.add_audio_track("Drums");
    const DeviceId effect = project.add_device(track, EffectDevice::of(EffectKind::eq));
    const auto set = [&](std::size_t setting, double value) {
        project.set_effect_setting(track, effect, setting, value);
    };
    set(EqSetting::low, silent);
    set(EqSetting::mid, 6.0);
    set(EqSetting::high, -12.0);
    set(EqSetting::low_kill, 1.0);
    set(EqSetting::low_split, 400.0);
    set(EqSetting::high_split, 5000.0);
    set(EqSetting::slope, static_cast<double>(EqSlope::forty_eight));
    const Project before = project;
    CHECK_THROWS_WITH(set(EqSetting::high, 6.5),
                      ContainsSubstring("\"high\" must be at most 6 dB"));
    CHECK_THROWS_WITH(set(EqSetting::low_split, 49.9),
                      ContainsSubstring("\"low_split\" must be from 50 to 1000"));
    CHECK_THROWS_WITH(set(EqSetting::high_split, 12001.0),
                      ContainsSubstring("\"high_split\" must be from 1000 to 12000"));
    CHECK_THROWS_WITH(set(EqSetting::mid_kill, 0.5),
                      ContainsSubstring("\"mid_kill\" must be a whole number"));
    CHECK_THROWS_WITH(set(EqSetting::slope, 2.0),
                      ContainsSubstring("\"slope\" must be from 0 to 1"));
    CHECK_THROWS_AS(set(EqSetting::count, 0.0), std::out_of_range);
    CHECK(same(project, before));

    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring("\"effect\": \"eq\""));
    CHECK_THAT(document, ContainsSubstring("\"low\": \"-inf\""));
    CHECK_THAT(document, ContainsSubstring("\"low_kill\": true"));
    CHECK_THAT(document, ContainsSubstring("\"low_split\": 400"));
    CHECK_THAT(document, ContainsSubstring("\"high_split\": 5000"));
    CHECK_THAT(document, ContainsSubstring("\"slope\": \"48\""));
    CHECK(same(reopened(project), project));

    const Project opened =
        read_project_document(changed(document, "\"low_split\": 400, ", ""), project.folder());
    CHECK(opened.track(track).device<EffectDevice>(effect)->values[EqSetting::low_split]
          == 250.0);
}

TEST_CASE("An effect goes wherever an audio effect does", "[engine][FX-1][PLG-4]")
{
    Project project = empty_project();
    const TrackId audio = project.add_audio_track("Audio");
    const TrackId midi = project.add_midi_track("Notes");
    const TrackId part = project.add_audio_track("Part");
    const TrackId group = project.group_tracks({part}, "Group");
    const TrackId sent = project.add_return("Echo");
    for (const TrackId track : {audio, midi, group, sent, main_track}) {
        CHECK_NOTHROW(project.add_device(track, EffectDevice{}));
    }
    CHECK(same(reopened(project), project));
}

TEST_CASE("An effect's settings are changed one at a time, within their limits",
          "[engine][UTL-1][UTL-2][UTL-4]")
{
    Fixture fixture;
    Project& project = fixture.project;
    const auto set = [&](std::size_t setting, double value) {
        project.set_effect_setting(fixture.track, fixture.effect, setting, value);
    };
    set(UtilitySetting::gain, silent);
    CHECK(fixture.value(UtilitySetting::gain) == silent);
    set(UtilitySetting::gain, 24.0);
    set(UtilitySetting::width, 0.0);
    set(UtilitySetting::phase_right, 1.0);
    set(UtilitySetting::sides, 4.0);
    const Project before = project;
    CHECK_THROWS_WITH(set(UtilitySetting::gain, 24.5),
                      ContainsSubstring("\"gain\" must be at most 24 dB"));
    CHECK_THROWS_WITH(set(UtilitySetting::width, 200.5),
                      ContainsSubstring("\"width\" must be from 0 to 200"));
    CHECK_THROWS_WITH(set(UtilitySetting::phase_left, 0.5),
                      ContainsSubstring("\"phase_left\" must be a whole number"));
    CHECK_THROWS_WITH(set(UtilitySetting::sides, 5.0),
                      ContainsSubstring("\"sides\" must be from 0 to 4"));
    CHECK_THROWS_AS(set(UtilitySetting::count, 0.0), std::out_of_range);
    CHECK(same(project, before));
}

TEST_CASE("The document names an effect, its choices and its switches",
          "[engine][PRJ-2][PRJ-3][UTL-4]")
{
    Fixture fixture;
    fixture.project.set_effect_setting(fixture.track, fixture.effect, UtilitySetting::sides,
                                       static_cast<double>(UtilitySides::swapped));
    fixture.project.set_effect_setting(fixture.track, fixture.effect, UtilitySetting::gain, silent);
    const std::string document = project_document(fixture.project);
    CHECK_THAT(document, ContainsSubstring("\"effect\": \"utility\""));
    CHECK_THAT(document, ContainsSubstring("\"sides\": \"swapped\""));
    CHECK_THAT(document, ContainsSubstring("\"phase_left\": false"));
    CHECK_THAT(document, ContainsSubstring("\"width\": 100"));
    CHECK_THAT(document, ContainsSubstring("\"gain\": \"-inf\""));
    CHECK(same(reopened(fixture.project), fixture.project));

    const auto refused = [&](const std::string& from, const std::string& to,
                             const std::string& message) {
        INFO(to);
        CHECK_THROWS_WITH(
            read_project_document(changed(document, from, to), fixture.project.folder()),
            ContainsSubstring(message));
    };
    refused("\"utility\"", "\"gadget\"", "there is no effect \"gadget\"");
    refused("\"swapped\"", "\"sideways\"", "\"sides\" has no choice \"sideways\"");
    refused("\"width\": 100", "\"width\": 201", "\"width\" must be from 0 to 200");
    refused("\"gain\": \"-inf\"", "\"gain\": 25", "\"gain\" must be at most 24 dB");

    // A setting left out has its default.
    const Project opened = read_project_document(changed(document, "\"sides\": \"swapped\", ", ""),
                                                 fixture.project.folder());
    CHECK(opened.track(fixture.track).device<EffectDevice>(fixture.effect)->values
          == std::vector<double>{0.0, 0.0, 0.0, 100.0, silent});
}

TEST_CASE("Every setting of an effect is a Destination", "[engine][FX-2][MOD-3][MOD-12][PRJ-3]")
{
    Fixture fixture;
    Project& project = fixture.project;
    for (std::size_t n = 0; n < UtilitySetting::count; ++n) {
        (void)project.add_offset(fixture.lfo, fixture.to(n), 0.5);
        const AmountId range = project.add_offset(fixture.lfo, fixture.to(n), 0.5);
        const EffectSetting& setting = effect_type(EffectKind::utility).settings[n];
        CHECK(project.effect_setting(fixture.to(n)) == &setting);
        project.set_amount_range(range, setting.max, setting.min);
        CHECK_THROWS_AS(project.set_amount_range(range, setting.max + 1.0, setting.min),
                        std::invalid_argument);
    }
    // Between two values of a list is as good as any (MOD-8).
    const AmountId sides = mappings_of(project)[1].id;
    project.set_amount_range(sides, 0.5, 3.25);
    CHECK_THROWS_AS(project.add_offset(fixture.lfo, fixture.to(UtilitySetting::count), 0.5),
                    std::out_of_range);
    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring("\"kind\": \"effect_setting\""));
    CHECK_THAT(document, ContainsSubstring("\"setting\": \"phase_left\""));
    CHECK(same(reopened(project), project));

    SECTION("a copy of the track has its own")
    {
        const TrackId copy = project.duplicate_track(fixture.track);
        CHECK(mappings_of(project).size() == 4 * UtilitySetting::count);
        const DeviceId copied = id_of(project.track(copy).devices.front());
        CHECK(project.amounts_to(EffectSettingDestination{copied, UtilitySetting::width}).range);
    }
    SECTION("they go with the effect")
    {
        project.remove_device(fixture.track, fixture.effect);
        CHECK(mappings_of(project).empty());
    }
}

TEST_CASE("A document with an Amount on a setting that is not there is refused",
          "[engine][FX-2][PRJ-2]")
{
    Fixture fixture;
    const AmountId amount =
        fixture.project.add_offset(fixture.lfo, fixture.to(UtilitySetting::width), 0.5);
    fixture.project.set_amount_range(amount, 10.0, 20.0);
    const std::string document = project_document(fixture.project);
    for (const auto& [from, to, message] :
         {std::tuple{"\"setting\": \"width\"", "\"setting\": \"depth\"",
                     "has no setting \"depth\""},
          std::tuple{"\"maximum\": 20", "\"maximum\": 201", "must be from 0 to 200"}}) {
        CHECK_THROWS_WITH(
            read_project_document(changed(document, from, to), fixture.project.folder()),
            ContainsSubstring(message));
    }
}

TEST_CASE("The parametric EQ's table has its bands and choices",
          "[engine][PEQ-1][PEQ-2][PEQ-4][PEQ-5]")
{
    const EffectType& type = effect_type(EffectKind::parametric_eq);
    CHECK(type.key == "parametric_eq");
    CHECK(type.name == "Parametric EQ");
    REQUIRE(type.settings.size() == ParametricEqSetting::count);
    CHECK(type.settings.size() == 49);
    CHECK(type.setting("band1_on") == ParametricEqSetting::band(0, ParametricEqSetting::on));
    CHECK(type.setting("band8_sides") == ParametricEqSetting::band(7, ParametricEqSetting::sides));
    CHECK(type.setting("output") == ParametricEqSetting::output);
    const EffectSetting& frequency =
        type.settings[ParametricEqSetting::band(0, ParametricEqSetting::frequency)];
    CHECK(frequency.unit == "Hz");
    CHECK(frequency.curve == EffectSetting::Curve::logarithmic);
    CHECK(frequency.min == 20.0);
    CHECK(frequency.max == 20000.0);
    CHECK(frequency.range().curve == DestinationRange::Curve::logarithmic);
    const EffectSetting& q = type.settings[ParametricEqSetting::band(0, ParametricEqSetting::q)];
    CHECK(q.curve == EffectSetting::Curve::logarithmic);
    CHECK(q.range().curve == DestinationRange::Curve::logarithmic);
    CHECK(q.min == 0.1);
    CHECK(q.max == 18.0);
    CHECK(q.initial == Catch::Approx(0.71));
    const EffectSetting& type_setting =
        type.settings[ParametricEqSetting::band(0, ParametricEqSetting::type)];
    REQUIRE(type_setting.choices.size() == ParametricEqTypes::count);
    CHECK(type_setting.choices[0].word == "bell");
    CHECK(type_setting.choices[1].word == "low_shelf");
    CHECK(type_setting.choices[4].word == "low_cut_24");
    CHECK(type_setting.choices[7].word == "high_cut_24");
    CHECK(type_setting.choices[9].name == "Notch");
    const EffectSetting& sides =
        type.settings[ParametricEqSetting::band(0, ParametricEqSetting::sides)];
    REQUIRE(sides.choices.size() == ParametricEqSides::count);
    CHECK(sides.choices[0].word == "both");
    CHECK(sides.choices[3].word == "mid");
    CHECK(type.settings[ParametricEqSetting::output].unit == "dB");
    CHECK(type.settings[ParametricEqSetting::output].min == -18.0);
    CHECK(type.settings[ParametricEqSetting::output].max == 18.0);
}

TEST_CASE("A parametric EQ is saved with its settings and its defaults",
          "[engine][PRJ-2][PRJ-3][PEQ-1][PEQ-2][PEQ-4][PEQ-5]")
{
    Project project = empty_project();
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId effect = project.add_device(track, EffectDevice::of(EffectKind::parametric_eq));
    const auto set = [&](std::size_t setting, double value) {
        project.set_effect_setting(track, effect, setting, value);
    };
    set(ParametricEqSetting::band(2, ParametricEqSetting::on), 1.0);
    set(ParametricEqSetting::band(2, ParametricEqSetting::type),
        double(ParametricEqTypes::low_shelf));
    set(ParametricEqSetting::band(2, ParametricEqSetting::frequency), 1200.0);
    set(ParametricEqSetting::band(2, ParametricEqSetting::gain), -4.5);
    set(ParametricEqSetting::band(2, ParametricEqSetting::q), 2.0);
    set(ParametricEqSetting::band(2, ParametricEqSetting::sides),
        double(ParametricEqSides::mid));
    set(ParametricEqSetting::output, 3.0);
    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring("\"effect\": \"parametric_eq\""));
    CHECK_THAT(document, ContainsSubstring("\"band1_type\": \"low_cut_24\""));
    CHECK_THAT(document, ContainsSubstring("\"band3_frequency\": 1200"));
    CHECK_THAT(document, ContainsSubstring("\"band3_gain\": -4.5"));
    CHECK_THAT(document, ContainsSubstring("\"band3_sides\": \"mid\""));
    CHECK_THAT(document, ContainsSubstring("\"output\": 3"));
    CHECK(same(reopened(project), project));

    const auto refused = [&](const std::string& from, const std::string& to,
                             const std::string& message) {
        INFO(to);
        CHECK_THROWS_WITH(
            read_project_document(changed(document, from, to), project.folder()),
            ContainsSubstring(message));
    };
    refused("\"band3_sides\": \"mid\"", "\"band3_sides\": \"outside\"",
            "\"band3_sides\" has no choice \"outside\"");
    refused("\"band3_frequency\": 1200", "\"band3_frequency\": 21000",
            "\"band3_frequency\" must be from 20 to 20000");
    refused("\"output\": 3", "\"output\": 19", "\"output\" must be from -18 to 18");

    // Settings left out take their defaults (PEQ-3).
    std::string minimal = changed(document, "\"band3_type\": \"low_shelf\", ", "");
    minimal = changed(minimal, "\"band3_frequency\": 1200, ", "");
    const Project opened = read_project_document(minimal, project.folder());
    const EffectDevice& device = *opened.track(track).device<EffectDevice>(effect);
    CHECK(device.values[ParametricEqSetting::band(2, ParametricEqSetting::type)]
          == double(ParametricEqTypes::bell));
    CHECK(device.values[ParametricEqSetting::band(2, ParametricEqSetting::frequency)]
          == 250.0);
}

TEST_CASE("The engine's copy of a Project takes the settings of effects with the mixer's",
          "[engine][FX-2][RT-2]")
{
    Fixture fixture;
    fixture.project.add_device(main_track, EffectDevice{});
    Project copy = fixture.project;
    const DeviceId main_effect = id_of(fixture.project.main().devices.front());
    fixture.project.set_effect_setting(fixture.track, fixture.effect, UtilitySetting::gain, -6.0);
    fixture.project.set_effect_setting(main_track, main_effect, UtilitySetting::width, 50.0);
    CHECK_FALSE(same(copy, fixture.project));
    copy.take_mixer_from(fixture.project);
    CHECK(same(copy, fixture.project));
}

TEST_CASE("A delay starts with the settings in its table, with Mix 30 % off a Return",
          "[engine][FX-1][FX-4][DLY-1][DLY-2][DLY-3][DLY-4][DLY-5][DLY-6]")
{
    Project project = empty_project();
    const TrackId audio = project.add_audio_track("Audio");
    const TrackId group_track = project.add_group("Group");
    const TrackId sent = project.add_return("Echo");
    const auto values_of = [&](TrackId on, EffectDevice device) {
        const DeviceId id = project.add_device(on, std::move(device));
        return project.track(on).device<EffectDevice>(id)->values;
    };
    const std::vector<double> off_return{
        1.0, 1.0, 6.0, 6.0, 250.0, 250.0, 0.0, 0.0,
        0.0, 40.0, 0.0, 100.0, 0.0, 8000.0, 0.0, 30.0};
    std::vector<double> on_return = off_return;
    on_return[DelaySetting::mix] = 100.0;
    CHECK(values_of(audio, EffectDevice::of(EffectKind::delay)) == off_return);
    CHECK(values_of(group_track, EffectDevice::of(EffectKind::delay)) == off_return);
    CHECK(values_of(sent, EffectDevice::of(EffectKind::delay)) == on_return);
    const DeviceId main_delay =
        project.add_device(main_track, EffectDevice::of(EffectKind::delay));
    CHECK(project.main().device<EffectDevice>(main_delay)->values == off_return);
    CHECK(effect_type(EffectKind::delay).rings_out);
    CHECK(EffectDevice::of(EffectKind::delay).values[DelaySetting::mix] == 100.0);
    CHECK(EffectDevice::of(EffectKind::delay, false).values[DelaySetting::mix] == 30.0);
}

TEST_CASE("The delay's note list is ordered, in whole ticks, with the words the document uses",
          "[engine][DLY-1]")
{
    const std::vector<std::int64_t> ticks{
        13440,  20160,  26880,  30240,  40320,  53760,  60480,
        80640,  100800, 107520, 120960, 141120, 161280, 181440,
        201600, 221760, 241920, 262080, 282240, 302400, 322560};
    CHECK(std::vector<std::int64_t>(DelayNote::ticks.begin(), DelayNote::ticks.end()) == ticks);
    for (std::size_t n = 1; n < ticks.size(); ++n) {
        CHECK(ticks[n] > ticks[n - 1]);
    }
    CHECK(DelayNote::ticks[DelayNote::sixteenth] == ticks_per_quarter_note / 4);
    const std::vector<std::string> words{
        "1/16t", "1/16", "1/8t", "1/16d", "1/8", "1/4t", "1/8d",
        "1/4",   "5/16", "1/2t", "1/4d", "7/16", "1/2",  "9/16",
        "5/8",   "11/16", "1/2d", "13/16", "7/8", "15/16", "1/1"};
    const EffectSetting& note = effect_type(EffectKind::delay).settings[DelaySetting::left_note];
    REQUIRE(note.choices.size() == words.size());
    for (std::size_t n = 0; n < words.size(); ++n) {
        INFO(n);
        CHECK(note.choices[n].word == words[n]);
        CHECK_FALSE(note.choices[n].name.empty());
    }
    CHECK(note.choices[DelayNote::eighth_dotted].name == "1/8 dotted");
}

TEST_CASE("The delay's settings are saved and read with the document",
          "[engine][PRJ-2][PRJ-3][DLY-1][DLY-2][DLY-4][DLY-5][DLY-6]")
{
    Project project = empty_project();
    const TrackId track = project.add_audio_track("Echo");
    const DeviceId delay = project.add_device(track, EffectDevice::of(EffectKind::delay));
    const auto set = [&](std::size_t setting, double value) {
        project.set_effect_setting(track, delay, setting, value);
    };
    set(DelaySetting::left_note, static_cast<double>(DelayNote::quarter));
    set(DelaySetting::right_note, static_cast<double>(DelayNote::eighth_triplet));
    set(DelaySetting::left_time, 350.0);
    set(DelaySetting::offset, 10.0);
    set(DelaySetting::change, static_cast<double>(DelayChange::fade));
    set(DelaySetting::ping_pong, 1.0);
    set(DelaySetting::feedback, 105.0);
    set(DelaySetting::low_cut, 1.0);
    set(DelaySetting::low_cut_frequency, 200.0);
    set(DelaySetting::high_cut, 1.0);
    set(DelaySetting::high_cut_frequency, 5000.0);
    set(DelaySetting::freeze, 1.0);

    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring("\"effect\": \"delay\""));
    CHECK_THAT(document, ContainsSubstring("\"left_note\": \"1/4\""));
    CHECK_THAT(document, ContainsSubstring("\"right_note\": \"1/8t\""));
    CHECK_THAT(document, ContainsSubstring("\"left_time\": 350"));
    CHECK_THAT(document, ContainsSubstring("\"offset\": 10"));
    CHECK_THAT(document, ContainsSubstring("\"change\": \"fade\""));
    CHECK_THAT(document, ContainsSubstring("\"feedback\": 105"));
    CHECK_THAT(document, ContainsSubstring("\"low_cut_frequency\": 200"));
    CHECK_THAT(document, ContainsSubstring("\"high_cut_frequency\": 5000"));
    CHECK_THAT(document, ContainsSubstring("\"mix\": 30"));
    CHECK(same(reopened(project), project));

    const auto refused = [&](const std::string& from, const std::string& to,
                             const std::string& message) {
        INFO(to);
        CHECK_THROWS_WITH(
            read_project_document(changed(document, from, to), project.folder()),
            ContainsSubstring(message));
    };
    refused("\"delay\"", "\"echo\"", "there is no effect \"echo\"");
    refused("\"left_note\": \"1/4\"", "\"left_note\": \"1/3\"",
            "\"left_note\" has no choice \"1/3\"");
    refused("\"offset\": 10", "\"offset\": 40", "\"offset\" must be from -33 to 33");
    refused("\"feedback\": 105", "\"feedback\": 111",
            "\"feedback\" must be from 0 to 110");
    refused("\"left_time\": 350", "\"left_time\": 6000",
            "\"left_time\" must be from 1 to 5000");

    const Project opened = read_project_document(
        changed(document, "\"left_note\": \"1/4\", ", ""), project.folder());
    CHECK(opened.track(track).device<EffectDevice>(delay)->values[DelaySetting::left_note]
          == static_cast<double>(DelayNote::eighth_dotted));
}

TEST_CASE("Every setting of the delay is a Destination", "[engine][FX-2][DLY-1][DLY-5]")
{
    Project project = empty_project();
    const TrackId track = project.add_audio_track("Echo");
    const DeviceId delay = project.add_device(track, EffectDevice::of(EffectKind::delay));
    const ModulatorId lfo = project.add_lfo(track);
    for (std::size_t n = 0; n < DelaySetting::count; ++n) {
        const EffectSettingDestination to{.device = delay, .setting = n};
        const AmountId range = project.add_offset(lfo, to, 0.5);
        const AmountId offset = project.add_offset(lfo, to, 0.25);
        CHECK(project.effect_setting(to) == &effect_type(EffectKind::delay).settings[n]);
        const EffectSetting& setting = *project.effect_setting(to);
        project.set_amount_range(range, setting.max, setting.min);
        CHECK_THROWS_AS(project.set_amount_range(range, setting.max + 1.0, setting.min),
                        std::invalid_argument);
        (void)offset;
    }
    CHECK(mappings_of(project).size() == 2 * DelaySetting::count);
    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring("\"setting\": \"left_time\""));
    CHECK_THAT(document, ContainsSubstring("\"setting\": \"mix\""));
    CHECK(same(reopened(project), project));
}

TEST_CASE("A filter starts open, at 24 dB per octave, with its LFO synced",
          "[engine][FLT-1][FLT-2][FLT-3][FLT-4][FLT-5][FX-4]")
{
    Project project = empty_project();
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId effect = project.add_device(track, EffectDevice::of(EffectKind::filter));
    const std::vector<double> values =
        project.track(track).device<EffectDevice>(effect)->values;
    CHECK(values.size() == FilterSetting::count);
    CHECK(values[FilterSetting::type] == static_cast<double>(FilterType::low_pass));
    CHECK(values[FilterSetting::slope] == static_cast<double>(FilterSlope::twenty_four));
    CHECK(values[FilterSetting::frequency] == 20000.0);
    CHECK(values[FilterSetting::resonance] == 0.0);
    CHECK(values[FilterSetting::drive] == 0.0);
    CHECK(values[FilterSetting::envelope] == 0.0);
    CHECK(values[FilterSetting::attack] == 5.0);
    CHECK(values[FilterSetting::release] == 150.0);
    CHECK(values[FilterSetting::lfo] == 0.0);
    CHECK(values[FilterSetting::lfo_waveform] == 0.0);
    CHECK(values[FilterSetting::lfo_synced] == 1.0);
    CHECK(values[FilterSetting::lfo_cycle] == 18.0);
    CHECK(values[FilterSetting::lfo_rate] == 1.0);
    CHECK(values[FilterSetting::lfo_phase] == 0.0);
    CHECK(values[FilterSetting::mix] == 100.0);
    CHECK(values[FilterSetting::sidechain_mix] == 100.0);
    const EffectType& type = effect_type(EffectKind::filter);
    CHECK(type.key == "filter");
    CHECK(type.name == "Filter");
    CHECK(type.settings.size() == FilterSetting::count);
}

TEST_CASE("The filter's settings are named and checked in the document",
          "[engine][PRJ-2][PRJ-3][FLT-1][FLT-2][FLT-3][FLT-4][FLT-5][FX-4]")
{
    Project project = empty_project();
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId effect = project.add_device(track, EffectDevice::of(EffectKind::filter));
    const auto set = [&](std::size_t setting, double value) {
        project.set_effect_setting(track, effect, setting, value);
    };
    set(FilterSetting::type, static_cast<double>(FilterType::band_pass));
    set(FilterSetting::slope, static_cast<double>(FilterSlope::twelve));
    set(FilterSetting::frequency, 800.0);
    set(FilterSetting::resonance, 60.0);
    set(FilterSetting::drive, 6.0);
    set(FilterSetting::envelope, -2.0);
    set(FilterSetting::attack, 20.0);
    set(FilterSetting::release, 200.0);
    set(FilterSetting::lfo, 1.5);
    set(FilterSetting::lfo_waveform, 5.0);
    set(FilterSetting::lfo_synced, 0.0);
    set(FilterSetting::lfo_cycle, 13.0);
    set(FilterSetting::lfo_rate, 3.0);
    set(FilterSetting::lfo_phase, 90.0);
    set(FilterSetting::mix, 50.0);
    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring("\"effect\": \"filter\""));
    CHECK_THAT(document, ContainsSubstring("\"type\": \"band_pass\""));
    CHECK_THAT(document, ContainsSubstring("\"slope\": \"12\""));
    CHECK_THAT(document, ContainsSubstring("\"frequency\": 800"));
    CHECK_THAT(document, ContainsSubstring("\"lfo_waveform\": \"random\""));
    CHECK_THAT(document, ContainsSubstring("\"lfo_synced\": false"));
    CHECK_THAT(document, ContainsSubstring("\"lfo_cycle\": \"1/4\""));
    CHECK_THAT(document, ContainsSubstring("\"mix\": 50"));
    CHECK(same(reopened(project), project));

    const Project before = project;
    CHECK_THROWS_AS(set(FilterSetting::frequency, 19.0), std::invalid_argument);
    CHECK_THROWS_AS(set(FilterSetting::frequency, 20001.0), std::invalid_argument);
    CHECK_THROWS_AS(set(FilterSetting::type, 4.0), std::invalid_argument);
    CHECK_THROWS_AS(set(FilterSetting::lfo_waveform, 0.5), std::invalid_argument);
    CHECK_THROWS_AS(set(FilterSetting::mix, 101.0), std::invalid_argument);
    CHECK(same(project, before));

    const auto refused = [&](const std::string& from, const std::string& to,
                             const std::string& message) {
        INFO(to);
        CHECK_THROWS_WITH(
            read_project_document(changed(document, from, to), project.folder()),
            ContainsSubstring(message));
    };
    refused("\"filter\"", "\"gadget\"", "there is no effect \"gadget\"");
    refused("\"band_pass\"", "\"sideways\"", "\"type\" has no choice \"sideways\"");
    refused("\"12\"", "\"18\"", "\"slope\" has no choice \"18\"");
}

TEST_CASE("Every setting of the filter is a Destination", "[engine][FX-2][FLT-1][FLT-5]")
{
    Project project = empty_project();
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId effect = project.add_device(track, EffectDevice::of(EffectKind::filter));
    const ModulatorId lfo = project.add_lfo(track);
    for (std::size_t n = 0; n < FilterSetting::count; ++n) {
        const EffectSettingDestination destination{.device = effect, .setting = n};
        const EffectSetting& setting = effect_type(EffectKind::filter).settings[n];
        const AmountId amount = project.add_offset(lfo, destination, 0.5);
        CHECK(project.effect_setting(destination) == &setting);
        if (setting.type == EffectSetting::Type::number) {
            project.set_amount_range(amount, setting.min, setting.max);
        }
    }
    CHECK(same(reopened(project), project));
    // The frequency is logarithmic and the envelope's times are cubic.
    CHECK(effect_type(EffectKind::filter).settings[FilterSetting::frequency].range().curve
          == DestinationRange::Curve::logarithmic);
    CHECK(effect_type(EffectKind::filter).settings[FilterSetting::attack].range().curve
          == DestinationRange::Curve::cubic);
    CHECK(effect_type(EffectKind::filter).settings[FilterSetting::lfo_rate].range().curve
          == DestinationRange::Curve::logarithmic);
}

TEST_CASE("The document holds both states of an effect, once it has been in both",
          "[engine][DEV-1][DEV-2][PRJ-2]")
{
    Project project = empty_project();
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId utility = project.add_device(track, EffectDevice::of(EffectKind::utility));
    CHECK_THAT(project_document(project), !ContainsSubstring("\"in_b\""));
    CHECK_THAT(project_document(project), !ContainsSubstring("\"other\""));
    const auto change = [&](auto&& how) {
        project.change_device<EffectDevice>(track, utility, how);
    };
    const auto device = [&](const Project& of) {
        return *of.track(track).device<EffectDevice>(utility);
    };

    project.set_effect_setting(track, utility, UtilitySetting::gain, -6.0);
    change([](EffectDevice& it) { it.switch_state(); });
    project.set_effect_setting(track, utility, UtilitySetting::gain, 3.0);
    CHECK(device(project).in_b);
    const Project read = reopened(project);
    CHECK(device(read) == device(project));
    CHECK(device(read).values[UtilitySetting::gain] == 3.0);
    CHECK(device(read).other[UtilitySetting::gain] == -6.0);

    // Not one of another effect, nor a value that there is not.
    const std::string document = project_document(project);
    const std::size_t other = document.find("\"other\"");
    REQUIRE(other != std::string::npos);
    std::string wrong = document;
    wrong.replace(wrong.find("\"utility\"", other), 9, "\"filter\"");
    CHECK_THROWS(read_project_document(wrong, project.folder()));
    CHECK_THROWS(change([](EffectDevice& it) { it.other[UtilitySetting::gain] = 1000.0; }));

    change([](EffectDevice& it) { it.copy_to_other(); });
    CHECK(device(project).other == device(project).values);
}
