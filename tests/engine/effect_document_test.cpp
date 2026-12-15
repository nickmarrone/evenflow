// SPDX-License-Identifier: AGPL-3.0-or-later

// The effects that come with Evenflow as the Project holds them (FX-1, FX-2):
// their settings, as the document has them, and as Destinations. What they do to
// the sound is in utility_effect_test.cpp and effect_playback_test.cpp.

#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace {

constexpr double silent = -std::numeric_limits<double>::infinity();

Project empty_project()
{
    return Project(std::filesystem::temp_directory_path(), 1);
}

Project reopened(const Project& project)
{
    return read_project_document(project_document(project), project.folder());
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
    const AmountId sides = project.amounts()[1].id;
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
        CHECK(project.amounts().size() == 4 * UtilitySetting::count);
        const DeviceId copied = id_of(project.track(copy).devices.front());
        CHECK(project.amounts_to(EffectSettingDestination{copied, UtilitySetting::width}).range);
    }
    SECTION("they go with the effect")
    {
        project.remove_device(fixture.track, fixture.effect);
        CHECK(project.amounts().empty());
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
          std::tuple{"\"maximum\": 20", "\"maximum\": 201", "within the setting's range"}}) {
        CHECK_THROWS_WITH(
            read_project_document(changed(document, from, to), fixture.project.folder()),
            ContainsSubstring(message));
    }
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
