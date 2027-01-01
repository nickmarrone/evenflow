// SPDX-License-Identifier: AGPL-3.0-or-later

// The effects that come with Evenflow in the chains the engine plays (FX-1..6):
// wherever an audio effect goes, following their controls and modulation, switched
// and edited while they play. What each does to the sound is measured in a test of
// its own (utility_effect_test.cpp, eq_effect_test.cpp); chains that also hold
// plugins are in
// tests/plugins/effect_chain_test.cpp.

#include "../support/samples.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <complex>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <numbers>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using evenflow::test::TempFolder;
using evenflow::test::float_wav_file;
using evenflow::test::largest_step_of_any;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
// Long enough for any ramp or fade to have finished.
constexpr std::size_t settled_after = 2880; // 60 ms
const double centre = pan_gains(0.0).left;

using Channels = std::vector<std::vector<float>>;

Channels noise()
{
    std::mt19937 source(7);
    Channels sides(2, std::vector<float>(48000));
    for (std::vector<float>& side : sides) {
        for (float& sample : side) {
            sample = static_cast<float>(source()) / 8589934592.0f;
        }
    }
    return sides;
}
Channels steady(float left, float right)
{
    return {std::vector<float>(96000, left), std::vector<float>(96000, right)};
}
// Two impulses, one at the start and one after the delay is switched off.
Channels impulses()
{
    Channels sides(2, std::vector<float>(48000, 0.0f));
    for (std::vector<float>& side : sides) {
        side[0] = 1.0f;
        side[1200] = 1.0f;
    }
    return sides;
}

// A track with a clip, and an engine playing it at once.
struct Song {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    OfflineRenderer renderer{engine, stereo};
    TrackId track{};
    ClipId clip{};

    explicit Song(const Channels& sound)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        track = project.add_audio_track("Audio");
        const auto file = sources.write("sound.wav", float_wav_file(48000, sound));
        clip = project.import_audio_clip(track, 0, file).id;
    }
    DeviceId add_utility(TrackId to)
    {
        return project.add_device(to, EffectDevice::of(EffectKind::utility));
    }
    DeviceId add_effect(TrackId to, EffectKind kind)
    {
        return project.add_device(to, EffectDevice::of(kind));
    }
    void play()
    {
        engine.update(project);
        REQUIRE(engine.launch_clip(track, clip));
    }
    RenderedChannels render(std::size_t frames) { return renderer.render(frames); }
    // What each side settles at.
    std::pair<double, double> settled()
    {
        (void)render(settled_after);
        const RenderedChannels heard = render(64);
        return {static_cast<double>(heard[0].back()), static_cast<double>(heard[1].back())};
    }
};

// Where an effect can be, and how to make the place in a Song.
struct Spot {
    const char* name;
    std::function<TrackId(Song&)> make;
};
const std::vector<Spot> places{
    {"an Audio Track", [](Song& song) { return song.track; }},
    {"a Group", [](Song& song) { return song.project.group_tracks({song.track}, "Group"); }},
    {"a Return",
     [](Song& song) {
         const TrackId to = song.project.add_return("Return");
         song.project.set_send_level(song.track, to, -6.0);
         return to;
     }},
    {"Main", [](Song&) { return main_track; }},
};

} // namespace

TEST_CASE("An effect with neutral settings changes nothing, bit for bit, wherever it is",
          "[engine][FX-1][FX-3][EQ-1][TRK-1][MIX-7]")
{
    for (const EffectType& type : effect_types()) {
        INFO(type.name);
        if (type.instrument || type.notes) {
            continue;
        }
        for (const Spot& place : places) {
            INFO(place.name);
            RenderedChannels heard[2];
            std::size_t late = 0; // what looks ahead or runs at a higher rate (FX-7)
            for (const bool with : {false, true}) {
                Song song(noise());
                const TrackId at = place.make(song);
                if (with) {
                    for (int twice = 0; twice < 2; ++twice) {
                        const DeviceId effect = song.add_effect(at, type.kind);
                        // With Mix at 0 % an effect is neutral whatever else it
                        // is set to; one without a Mix starts neutral.
                        if (const auto mix = type.setting("mix")) {
                            song.project.set_effect_setting(at, effect, *mix, 0.0);
                        }
                        late += make_built_in_effect(type.kind, 48000.0, 1, type.initial())
                                    ->latency();
                    }
                }
                song.play();
                heard[with ? 1 : 0] = song.render(9600 + (with ? late : 0));
            }
            for (auto& channel : heard[1]) {
                channel.erase(channel.begin(), channel.begin() + static_cast<std::ptrdiff_t>(late));
            }
            CHECK((heard[0] == heard[1]));
            CHECK(largest_step_of_any(heard[0]) > 0.01f);
        }
    }
}

TEST_CASE("An effect works on the sound of where it is", "[engine][FX-1][TRK-1][MIX-7]")
{
    for (const Spot& place : places) {
        INFO(place.name);
        Song song(steady(0.4f, 0.1f));
        const TrackId at = place.make(song);
        song.play();
        const auto [left, right] = song.settled();

        const DeviceId utility = song.add_utility(at);
        song.project.set_effect_setting(at, utility, UtilitySetting::sides,
                                        static_cast<double>(UtilitySides::swapped));
        song.engine.update(song.project);
        const auto [left_then, right_then] = song.settled();
        if (at == main_track || song.project.track(at).kind != TrackKind::return_track) {
            CHECK(left_then == Approx(right));
            CHECK(right_then == Approx(left));
        } else {
            // The track itself goes on beside its Return.
            const double own = 0.3 * centre;
            CHECK(left_then - right_then == Approx(own - (left - right - own)));
        }
    }
}

TEST_CASE("A chain's effects work one after the other", "[engine][TRK-1][TRK-2]")
{
    Song song(steady(0.4f, 0.1f));
    const DeviceId first = song.add_utility(song.track);
    const DeviceId second = song.add_utility(song.track);
    song.project.set_effect_setting(song.track, first, UtilitySetting::sides,
                                    static_cast<double>(UtilitySides::left));
    song.project.set_effect_setting(song.track, second, UtilitySetting::sides,
                                    static_cast<double>(UtilitySides::swapped));
    song.play();
    CHECK(song.settled().first == Approx(0.4 * centre));
    song.project.move_device(song.track, second, 0);
    song.engine.update(song.project);
    CHECK(song.settled().first == Approx(0.1 * centre));
}

TEST_CASE("A control of an effect moves without a new graph and without clicks",
          "[engine][FX-2][RT-2]")
{
    const auto [setting, value] =
        GENERATE(std::pair{UtilitySetting::gain, -12.0}, std::pair{UtilitySetting::width, 0.0},
                 std::pair{UtilitySetting::phase_left, 1.0},
                 std::pair{UtilitySetting::sides, static_cast<double>(UtilitySides::mono)});
    const bool on_main = GENERATE(false, true);
    Song song(steady(0.5f, -0.5f));
    const TrackId at = on_main ? main_track : song.track;
    const DeviceId utility = song.add_utility(at);
    song.play();
    const double before = song.settled().first;

    song.project.set_effect_setting(at, utility, setting, value);
    song.engine.update_mixer(song.project);
    const RenderedChannels heard = song.render(settled_after);
    CHECK(std::abs(static_cast<double>(heard[0].back()) - before) > 0.1);
    CHECK(largest_step_of_any(heard) < 0.005f);
}

TEST_CASE("A parametric EQ works in a chain and follows its controls",
          "[engine][FX-1][FX-2][PEQ-1][PEQ-5][MIX-7]")
{
    Channels tone(2, std::vector<float>(48000));
    for (std::size_t n = 0; n < tone[0].size(); ++n) {
        const float sample =
            0.4f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 500.0
                                               * static_cast<double>(n) / 48000.0));
        tone[0][n] = sample;
        tone[1][n] = sample;
    }
    Song song(tone);
    const DeviceId eq = song.add_effect(song.track, EffectKind::parametric_eq);
    const auto band = [&](std::size_t index, double value) {
        const auto field = static_cast<ParametricEqSetting::Field>(index);
        song.project.set_effect_setting(
            song.track, eq, ParametricEqSetting::band(2, field), value);
    };
    band(ParametricEqSetting::on, 1.0);
    band(ParametricEqSetting::type, double(ParametricEqTypes::bell));
    band(ParametricEqSetting::frequency, 500.0);
    band(ParametricEqSetting::gain, 12.0);
    band(ParametricEqSetting::q, 1.0);
    song.play();
    const RenderedChannels before = song.render(settled_after);
    const auto rms = [](const std::vector<float>& side) {
        double sum = 0.0;
        const std::size_t count = std::min<std::size_t>(side.size(), 2400);
        for (std::size_t n = side.size() - count; n < side.size(); ++n) {
            sum += static_cast<double>(side[n]) * static_cast<double>(side[n]);
        }
        return std::sqrt(sum / static_cast<double>(count));
    };
    const double boosted = rms(before[0]);
    band(ParametricEqSetting::gain, -12.0);
    song.engine.update_mixer(song.project);
    const RenderedChannels heard = song.render(settled_after);
    const double cut = rms(heard[0]);
    CHECK(boosted > 0.1);
    CHECK(cut < boosted * 0.5);
    // The sine's own largest step at 500 Hz, with the +12 dB boost, is about
    // 0.1; a click would be much larger.
    CHECK(largest_step_of_any(heard) < 0.2f);
}

TEST_CASE("A parametric EQ lets its panel read what goes in and comes out",
          "[engine][PEQ-7][RT-1]")
{
    Channels tone(2, std::vector<float>(48000));
    for (std::size_t n = 0; n < tone[0].size(); ++n) {
        const float sample =
            0.4f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1000.0
                                               * static_cast<double>(n) / 48000.0));
        tone[0][n] = sample;
        tone[1][n] = sample;
    }
    Song song(tone);
    const DeviceId eq = song.add_effect(song.track, EffectKind::parametric_eq);
    const DeviceId utility = song.add_utility(song.track);
    const auto band = [&](ParametricEqSetting::Field field, double value) {
        song.project.set_effect_setting(song.track, eq, ParametricEqSetting::band(4, field),
                                        value);
    };
    band(ParametricEqSetting::on, 1.0);
    band(ParametricEqSetting::frequency, 1000.0);
    band(ParametricEqSetting::gain, -12.0);
    std::vector<float> read(4096);
    // Nothing plays yet.
    CHECK_FALSE(song.engine.effect_sound(eq, EffectSignal::input, read));
    song.play();
    // More than is read, so that all of it is the tone.
    constexpr std::size_t played = 2 * settled_after;
    (void)song.render(played);
    const auto rms = [&] {
        double sum = 0.0;
        for (const float sample : read) {
            sum += static_cast<double>(sample) * static_cast<double>(sample);
        }
        return std::sqrt(sum / static_cast<double>(read.size()));
    };
    const std::optional<EffectSound> in = song.engine.effect_sound(eq, EffectSignal::input, read);
    REQUIRE(in);
    CHECK(in->written == played);
    CHECK(in->sample_rate == 48000.0);
    const double went_in = rms();
    REQUIRE(song.engine.effect_sound(eq, EffectSignal::output, read));
    const double came_out = rms();
    CHECK(went_in == Approx(0.4 / std::numbers::sqrt2).epsilon(0.02));
    CHECK(20.0 * std::log10(came_out / went_in) == Approx(-12.0).margin(0.5));
    // Only a parametric EQ keeps its sound.
    CHECK_FALSE(song.engine.effect_sound(utility, EffectSignal::input, read));

    // What it keeps goes on through an edit that makes a new graph.
    song.engine.update(song.project);
    (void)song.render(64);
    const std::optional<EffectSound> on = song.engine.effect_sound(eq, EffectSignal::input, read);
    REQUIRE(on);
    CHECK(on->written == played + 64);
    CHECK(rms() == Approx(went_in).epsilon(0.02));
}

TEST_CASE("Listen plays just what a parametric EQ band works on", "[engine][PEQ-8]")
{
    Channels tones(2, std::vector<float>(96000));
    for (std::size_t n = 0; n < tones[0].size(); ++n) {
        const double t = static_cast<double>(n) / 48000.0;
        const auto sample = static_cast<float>(0.2 * std::sin(2.0 * std::numbers::pi * 100.0 * t)
                                               + 0.2 * std::sin(2.0 * std::numbers::pi * 5000.0 * t));
        tones[0][n] = sample;
        tones[1][n] = sample;
    }
    Song song(tones);
    const DeviceId eq = song.add_effect(song.track, EffectKind::parametric_eq);
    song.project.set_effect_setting(song.track, eq,
                                    ParametricEqSetting::band(0, ParametricEqSetting::on), 1.0);
    song.project.set_effect_setting(
        song.track, eq, ParametricEqSetting::band(0, ParametricEqSetting::frequency), 1000.0);
    song.play();
    const auto level_at = [](const std::vector<float>& side, double hz) {
        std::complex<double> sum;
        const std::size_t count = 4800; // whole cycles of both
        for (std::size_t n = side.size() - count; n < side.size(); ++n) {
            sum += static_cast<double>(side[n])
                   * std::polar(1.0, -2.0 * std::numbers::pi * hz * static_cast<double>(n)
                                         / 48000.0);
        }
        return 2.0 * std::abs(sum) / static_cast<double>(count);
    };
    constexpr std::size_t heard_for = 4 * settled_after;
    const RenderedChannels all = song.render(heard_for);
    // Each tone is 0.2 * centre on a side, after the track's pan.
    CHECK(level_at(all[0], 5000.0) > 0.13);
    // Band 1 is a low cut, here at 1 kHz: what it works on is the lows.
    song.engine.listen_to_band(eq, 0);
    const RenderedChannels lows = song.render(heard_for);
    CHECK(level_at(lows[0], 100.0) > 0.13);
    CHECK(level_at(lows[0], 5000.0) < 0.01);
    song.engine.listen_to_band(eq, std::nullopt);
    const RenderedChannels again = song.render(heard_for);
    CHECK(level_at(again[0], 5000.0) == Approx(level_at(all[0], 5000.0)).epsilon(0.01));
}

TEST_CASE("An LFO moves an effect's setting sample by sample", "[engine][FX-2][MOD-13][MOD-2]")
{
    const bool on_main = GENERATE(false, true);
    Song song(steady(0.5f, 0.0f));
    const TrackId at = on_main ? main_track : song.track;
    const DeviceId utility = song.add_utility(at);
    const ModulatorId lfo = song.project.add_lfo();
    song.project.set_lfo_rate(lfo, 5.0);
    (void)song.project.add_offset(
        lfo, EffectSettingDestination{.device = utility, .setting = UtilitySetting::width}, 0.5);
    song.play();
    const RenderedChannels heard = song.render(9600);
    for (std::size_t n = settled_after; n < heard[0].size(); ++n) {
        // From 0 to 200 %: all of one side's sound, and what of it goes to the other.
        const double width =
            1.0 + std::sin(2.0 * std::numbers::pi * 5.0 * static_cast<double>(n) / 48000.0);
        INFO("frame " << n);
        REQUIRE(static_cast<double>(heard[0][n])
                == Approx(0.5 * centre * (1.0 + width) / 2.0).margin(1e-5));
        REQUIRE(static_cast<double>(heard[1][n])
                == Approx(0.5 * centre * (1.0 - width) / 2.0).margin(1e-5));
    }
    const std::optional<double> shown = song.engine.modulated(
        EffectSettingDestination{.device = utility, .setting = UtilitySetting::width});
    REQUIRE(shown);
    CHECK(*shown == Approx(100.0).margin(1.0));
    CHECK_FALSE(song.engine.modulated(
        EffectSettingDestination{.device = utility, .setting = UtilitySetting::gain}));
}

TEST_CASE("An LFO moves an EQ's split evenly in octaves",
          "[engine][EQ-1][FX-2][MOD-13][MOD-2]")
{
    Song song(steady(0.5f, 0.0f));
    const DeviceId eq = song.add_effect(song.track, EffectKind::eq);
    song.project.set_effect_setting(song.track, eq, EqSetting::low_split, 250.0);
    const ModulatorId lfo = song.project.add_lfo();
    song.project.set_lfo_rate(lfo, 5.0);
    (void)song.project.add_offset(
        lfo, EffectSettingDestination{.device = eq, .setting = EqSetting::low_split}, 0.25);
    song.play();
    const std::size_t frames = 2400;
    (void)song.render(frames);
    const std::optional<double> shown = song.engine.modulated(
        EffectSettingDestination{.device = eq, .setting = EqSetting::low_split});
    REQUIRE(shown);
    const DestinationRange range = effect_type(EffectKind::eq).settings[EqSetting::low_split].range();
    const double base = range.travel_of_setting(250.0);
    const double lfo_at_last =
        std::sin(2.0 * std::numbers::pi * 5.0 * static_cast<double>(frames - 1) / 48000.0);
    const double wanted =
        50.0 * std::pow(1000.0 / 50.0, base + 0.25 * lfo_at_last);
    CHECK(*shown == Approx(wanted).margin(0.5));
}

TEST_CASE("Switching an effect off lets its input through, and fades", "[engine][FX-6][TRK-3]")
{
    const bool on_main = GENERATE(false, true);
    Song song(steady(0.5f, -0.5f));
    const TrackId at = on_main ? main_track : song.track;
    const DeviceId utility = song.add_utility(at);
    song.project.set_effect_setting(at, utility, UtilitySetting::gain, -12.0);
    song.play();
    const double turned_down = song.settled().first;
    CHECK(turned_down == Approx(0.5 * centre * db_to_gain(-12.0)));

    for (const bool enabled : {false, true}) {
        song.project.set_device(at, utility, &EffectDevice::enabled, enabled);
        song.engine.update(song.project);
        const RenderedChannels heard = song.render(settled_after);
        CHECK(static_cast<double>(heard[0].back())
              == Approx(enabled ? turned_down : 0.5 * centre));
        CHECK(largest_step_of_any(heard) < 0.005f);
    }
}

TEST_CASE("An effect plays on through an edit elsewhere, and a new one fades in",
          "[engine][RT-2][FX-2]")
{
    Song song(steady(0.5f, -0.5f));
    const DeviceId utility = song.add_utility(song.track);
    song.project.set_effect_setting(song.track, utility, UtilitySetting::phase_left, 1.0);
    song.play();
    const double before = song.settled().first;

    SECTION("an edit elsewhere")
    {
        (void)song.project.add_audio_track("Another");
        song.engine.update(song.project);
        CHECK(largest_step_of_any(song.render(settled_after)) == 0.0f);
        CHECK(song.settled().first == before);
    }
    SECTION("an edit in the middle of a change")
    {
        song.project.set_effect_setting(song.track, utility, UtilitySetting::phase_left, 0.0);
        song.engine.update_mixer(song.project);
        (void)song.render(192);
        (void)song.project.add_audio_track("Another");
        song.engine.update(song.project);
        CHECK(largest_step_of_any(song.render(settled_after)) < 0.005f);
        CHECK(song.settled().first == Approx(-before));
    }
    SECTION("a new effect")
    {
        EffectDevice quiet = EffectDevice::of(EffectKind::utility);
        quiet.values[UtilitySetting::gain] = -20.0;
        (void)song.project.add_device(song.track, quiet);
        song.engine.update(song.project);
        CHECK(largest_step_of_any(song.render(settled_after)) < 0.005f);
        CHECK(song.settled().first == Approx(before * db_to_gain(-20.0)));
    }
}

TEST_CASE("An effect is made anew for another device rate", "[engine][FX-1][IO-3]")
{
    Song song(steady(0.5f, -0.5f));
    const DeviceId utility = song.add_utility(song.track);
    song.project.set_effect_setting(song.track, utility, UtilitySetting::gain, -12.0);
    song.play();
    (void)song.settled();
    OfflineRenderer other(song.engine, AudioFormat{.sample_rate = 96000.0,
                                                   .max_block_frames = 128,
                                                   .output_channels = 2});
    REQUIRE(song.engine.launch_clip(song.track, song.clip));
    (void)other.render(2 * settled_after);
    CHECK(static_cast<double>(other.render(64)[0].back())
          == Approx(0.5 * centre * db_to_gain(-12.0)).epsilon(1e-4));
}

TEST_CASE("A synced filter LFO follows the transport's tempo",
          "[engine][FLT-5][LFO-3][TEST-6]")
{
    constexpr double tone_hz = 4000.0;
    Channels tone(2, std::vector<float>(48000));
    for (std::size_t n = 0; n < tone[0].size(); ++n) {
        const float sample =
            0.5f * static_cast<float>(std::sin(2.0 * std::numbers::pi * tone_hz
                                              * static_cast<double>(n) / 48000.0));
        tone[0][n] = sample;
        tone[1][n] = sample;
    }
    double quarter_note = -1.0;
    for (std::size_t n = 0; n < lfo_cycle_words.size(); ++n) {
        if (lfo_cycle_words[n].word == "1/4") {
            quarter_note = static_cast<double>(n);
        }
    }
    REQUIRE(quarter_note >= 0.0);

    const auto rms = [](const RenderedChannels& heard, std::size_t from, std::size_t to) {
        double sum = 0.0;
        for (std::size_t n = from; n < to; ++n) {
            sum += static_cast<double>(heard[0][n]) * static_cast<double>(heard[0][n]);
        }
        return std::sqrt(sum / static_cast<double>(to - from));
    };
    // A square LFO of 4 octaves around 1 kHz: high in the first half of a
    // 1/4-note cycle (up to 16 kHz, passing 4 kHz) and low in the second (down
    // to 62.5 Hz, cutting 4 kHz away). At 120 BPM the half cycle is 0.25 s.
    const auto sound_at = [&](double bpm) {
        Song song(tone);
        song.engine.transport().set_tempo(Tempo::from_bpm(bpm));
        const DeviceId filter =
            song.project.add_device(song.track, EffectDevice::of(EffectKind::filter));
        song.project.set_effect_setting(song.track, filter, FilterSetting::slope,
                                        static_cast<double>(FilterSlope::twelve));
        song.project.set_effect_setting(song.track, filter, FilterSetting::frequency, 1000.0);
        song.project.set_effect_setting(song.track, filter, FilterSetting::lfo, 4.0);
        song.project.set_effect_setting(song.track, filter, FilterSetting::lfo_waveform, 4.0);
        song.project.set_effect_setting(song.track, filter, FilterSetting::lfo_synced, 1.0);
        song.project.set_effect_setting(song.track, filter, FilterSetting::lfo_cycle,
                                        quarter_note);
        song.play();
        return song.render(16000);
    };
    // At 240 BPM a 1/4 note is 0.125 s, so after 6000 frames the low half has come.
    const RenderedChannels fast = sound_at(240.0);
    const double fast_early = rms(fast, 1000, 5000);
    const double fast_late = rms(fast, 9000, 11000);
    INFO("fast early " << fast_early << " late " << fast_late);
    CHECK(fast_early > 0.2);
    CHECK(fast_late < 0.01);

    // At 120 BPM those same frames are still in the high half.
    const RenderedChannels slow = sound_at(120.0);
    const double slow_late = rms(slow, 9000, 11000);
    INFO("slow late " << slow_late);
    CHECK(slow_late > 0.2);
    CHECK(slow_late > fast_late * 20.0);
}

TEST_CASE("An effect before a plugin that is missing plays on, though nothing is heard",
          "[engine][FX-2][PLG-50][MIX-7]")
{
    const bool on_main = GENERATE(false, true);
    Song song(steady(0.5f, -0.5f));
    const TrackId at = on_main ? main_track : song.track;
    const DeviceId utility = song.add_utility(at);
    song.play();
    const double before = song.settled().first;

    const DeviceId missing = song.project.add_device(
        at, PluginDevice{.plugin_id = "org.example.delay", .name = "Delay"});
    song.project.set_effect_setting(at, utility, UtilitySetting::phase_left, 1.0);
    song.engine.update(song.project);
    CHECK(song.settled().first == 0.0);

    // Its change is long done when the chain is heard again.
    song.project.remove_device(at, missing);
    song.engine.update(song.project);
    const RenderedChannels heard = song.render(64);
    CHECK(static_cast<double>(heard[0].front()) == Approx(-before));
    CHECK(static_cast<double>(heard[0].back()) == Approx(-before));
}

TEST_CASE("A delay switched off dies away within a few seconds, whatever its feedback",
          "[engine][FX-6][DLY-4]")
{
    struct Case {
        double feedback;
        double time; // ms
        bool ping_pong;
    };
    const Case set = GENERATE(Case{110.0, 250.0, false}, Case{100.0, 100.0, false},
                              Case{99.0, 400.0, false}, Case{110.0, 900.0, true});
    CAPTURE(set.feedback, set.time, set.ping_pong);
    // Half a second of a low tone, then nothing.
    Channels tone(2, std::vector<float>(48000, 0.0f));
    for (std::vector<float>& side : tone) {
        for (std::size_t n = 0; n < 24000; ++n) {
            side[n] = 0.5f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 200.0
                                                         * static_cast<double>(n) / 48000.0));
        }
    }
    Song song(tone);
    const DeviceId delay = song.add_effect(song.track, EffectKind::delay);
    const auto setting = [&](std::size_t which, double value) {
        song.project.set_effect_setting(song.track, delay, which, value);
    };
    setting(DelaySetting::synced, 0.0);
    setting(DelaySetting::left_time, set.time);
    setting(DelaySetting::right_time, set.time);
    setting(DelaySetting::feedback, set.feedback);
    setting(DelaySetting::ping_pong, set.ping_pong ? 1.0 : 0.0);
    setting(DelaySetting::mix, 100.0);
    song.play();
    const auto level = [](const RenderedChannels& heard) {
        double energy = 0.0;
        for (const std::vector<float>& side : heard) {
            for (const float sample : side) {
                energy += static_cast<double>(sample) * static_cast<double>(sample);
            }
        }
        return 10.0 * std::log10(energy / static_cast<double>(2 * heard[0].size()) + 1e-30);
    };
    (void)song.render(48000 * 4);
    const RenderedChannels before = song.render(48000 * 2);
    const double running = level(before);
    REQUIRE(running > -40.0);

    song.project.set_device(song.track, delay, &EffectDevice::enabled, false);
    song.engine.update(song.project);
    const RenderedChannels after = song.render(48000);
    CHECK(largest_step_of_any(after) < 1.5f * largest_step_of_any(before)); // no click
    (void)song.render(48000 * 6);
    CHECK(level(song.render(48000 * 2)) < running - 60.0);

    // Its feedback is still what the user set.
    const auto devices = song.project.tracks().front().devices_of<EffectDevice>();
    CHECK(devices.front()->values[DelaySetting::feedback] == set.feedback);
}

TEST_CASE("A delay with an ordinary feedback rings out as though it were still on",
          "[engine][FX-6][DLY-4]")
{
    const auto tail = [](bool switched_off) {
        Song song(impulses());
        const DeviceId delay = song.add_effect(song.track, EffectKind::delay);
        const auto setting = [&](std::size_t which, double value) {
            song.project.set_effect_setting(song.track, delay, which, value);
        };
        setting(DelaySetting::synced, 0.0);
        setting(DelaySetting::left_time, 250.0);
        setting(DelaySetting::right_time, 250.0);
        setting(DelaySetting::feedback, 60.0);
        setting(DelaySetting::mix, 100.0);
        song.play();
        (void)song.render(6000); // both impulses are in, and none has come out
        if (switched_off) {
            song.project.set_device(song.track, delay, &EffectDevice::enabled, false);
            song.engine.update(song.project);
        }
        return song.render(48000 * 3);
    };
    CHECK(tail(true) == tail(false));
}

TEST_CASE("A delay switched off rings out, its input closes, and the dry signal goes on",
          "[engine][FX-6][FX-5][DLY-4]")
{
    Song song(impulses());
    const DeviceId delay =
        song.project.add_device(song.track, EffectDevice::of(EffectKind::delay));
    song.project.set_effect_setting(song.track, delay, DelaySetting::synced, 0.0);
    song.project.set_effect_setting(song.track, delay, DelaySetting::left_time, 50.0);
    song.project.set_effect_setting(song.track, delay, DelaySetting::right_time, 50.0);
    song.project.set_effect_setting(song.track, delay, DelaySetting::feedback, 0.0);
    song.project.set_effect_setting(song.track, delay, DelaySetting::mix, 100.0);
    song.play();
    // The impulse reaches the delay, whose dry part is off (Mix 100 %).
    const RenderedChannels direct = song.render(256);
    for (const std::vector<float>& side : direct) {
        for (const float sample : side) {
            CHECK(sample == 0.0f);
        }
    }
    // Switch it off before its echo is due.
    song.project.set_device(song.track, delay, &EffectDevice::enabled, false);
    song.engine.update(song.project);
    const RenderedChannels later = song.render(4000);
    const auto peak_near = [&](std::size_t frame, std::size_t radius) {
        float most = 0.0f;
        const std::size_t from = frame < 256 ? 0 : frame - 256;
        const std::size_t at = from < later[0].size() ? from : later[0].size() - 1;
        const std::size_t first = at > radius ? at - radius : 0;
        const std::size_t last = std::min(at + radius + 1, later[0].size());
        for (std::size_t n = first; n < last; ++n) {
            most = std::max({most, std::abs(later[0][n]), std::abs(later[1][n])});
        }
        return most;
    };
    // The dry second impulse goes on, at its frame.
    CHECK(peak_near(1200, 4) > 0.2f);
    // The first impulse's echo still arrives, on its sample, after the switch.
    CHECK(peak_near(2400, 4) > 0.2f);
    // Input after the switch makes no echo.
    CHECK(peak_near(3600, 8) < 1e-4f);
    // Once the tail is gone the effect rests and puts out exact silence.
    const RenderedChannels rest = song.render(12000);
    for (const std::vector<float>& side : rest) {
        for (const float sample : side) {
            CHECK(sample == 0.0f);
        }
    }
}

TEST_CASE("Switching a delay off and on makes no click", "[engine][FX-6][FX-2]")
{
    Song song(steady(0.5f, -0.5f));
    const DeviceId delay =
        song.project.add_device(song.track, EffectDevice::of(EffectKind::delay));
    song.project.set_effect_setting(song.track, delay, DelaySetting::synced, 0.0);
    song.project.set_effect_setting(song.track, delay, DelaySetting::left_time, 20.0);
    song.project.set_effect_setting(song.track, delay, DelaySetting::right_time, 20.0);
    song.project.set_effect_setting(song.track, delay, DelaySetting::feedback, 30.0);
    song.project.set_effect_setting(song.track, delay, DelaySetting::mix, 100.0);
    song.play();
    (void)song.render(settled_after * 2);
    for (const bool enabled : {false, true}) {
        song.project.set_device(song.track, delay, &EffectDevice::enabled, enabled);
        song.engine.update(song.project);
        const RenderedChannels heard = song.render(settled_after);
        CHECK(largest_step_of_any(heard) < 0.005f);
    }
}

TEST_CASE("An effect goes from state A to B and back without a click", "[engine][DEV-1][FX-2]")
{
    Song song(steady(0.5f, -0.5f));
    const DeviceId utility = song.add_utility(song.track);
    const auto switch_state = [&] {
        song.project.change_device<EffectDevice>(song.track, utility,
                                                 [](EffectDevice& it) { it.switch_state(); });
        song.engine.update_mixer(song.project);
    };
    song.play();
    const double in_a = song.settled().first;

    // B is the same as A until something is set in it.
    switch_state();
    CHECK(song.settled().first == Approx(in_a));
    song.project.set_effect_setting(song.track, utility, UtilitySetting::gain, -12.0);
    song.engine.update_mixer(song.project);
    const double in_b = song.settled().first;
    CHECK(in_b < in_a * 0.3);

    for (const double expected : {in_a, in_b}) {
        switch_state();
        const RenderedChannels heard = song.render(settled_after);
        CHECK(static_cast<double>(heard[0].back()) == Approx(expected));
        CHECK(largest_step_of_any(heard) < 0.005f);
    }
}
