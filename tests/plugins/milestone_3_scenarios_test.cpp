// SPDX-License-Identifier: AGPL-3.0-or-later

// Acceptance scenarios 35, 41 and 43 of milestone 3, which need plugins.

#include "../engine/unity_level.hpp"
#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"
#include "plugin_state_support.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/timeline_export.hpp>

#include "common/plugin_spec.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"
#include "../support/text_file.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numbers>
#include <string>
#include <thread>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using evenflow::test::read_text;
using namespace std::chrono_literals;

namespace {

constexpr std::uint32_t block = 512;
constexpr std::size_t latency = 512;
constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;
constexpr std::size_t bar_frames = 96'000; // at 120 BPM
constexpr AudioFormat stereo{
    .sample_rate = 48'000.0, .max_block_frames = block, .output_channels = 2};

// The jump of a parameter's Lane, half a bar in: from 0.75 to 0.125.
AutomationPoints jumping()
{
    return {{.tick = 0, .value = 0.25},
            {.tick = 2 * quarter, .value = 0.75},
            {.tick = 2 * quarter, .value = 0.125},
            {.tick = bar, .value = 0.5}};
}

// Two tracks of a steady signal. On the first a plugin of 512 samples of latency, then a CLAP
// and a VST3 with a Lane each; its volume has a Lane and an LFO. On the second a compressor
// whose threshold a Macro with a Lane drives.
struct Song {
    tp::ScopedLog log; // before the Sandboxes start
    TempFolder sources;
    TempFolder out;
    Project project{sources.path() / "Project", 1};
    TrackId voice = evenflow::test::add_unity_track(project, "Voice");
    TrackId bass = evenflow::test::add_unity_track(project, "Bass");
    PluginHosting hosting{.sandbox = EVENFLOW_SANDBOX,
                          .plugins = {found_plugin(tp::Kind::latent_effect),
                                      found_plugin(tp::Kind::recorder_effect),
                                      found_plugin(tp::Kind::recorder_effect, tp::Format::vst3)},
                          .wait = 10s,
                          .loading = PluginLoading::blocking};
    DeviceId late = project.add_plugin_effect(voice, hosting.plugins[0]);
    DeviceId clap = project.add_plugin_effect(voice, hosting.plugins[1]);
    DeviceId vst3 = project.add_plugin_effect(voice, hosting.plugins[2]);
    ModulationDestination volume = TrackVolumeDestination{voice};
    ModulationDestination threshold{};
    MacroId macro{};

    Song()
    {
        const auto file = sources.write(
            "steady.wav", evenflow::test::float_wav_file(48'000, {std::vector<float>(400'000, 0.5F)}));
        for (const TrackId track : {voice, bass}) {
            const ClipId clip = project.import_audio_clip(track, 0, file).id;
            project.set_clip_stretch(clip, false);
            project.set_clip_loop(clip, false);
            project.place_clip(track, project.as_on_timeline(clip), 0);
        }
        project.set_automation(volume, {{.tick = 0, .value = -6.0}, {.tick = 2 * bar, .value = -18.0}});
        const ModulatorId lfo = project.add_lfo(voice);
        project.set_lfo(lfo, {.waveform = LfoWaveform::square,
                              .synced = true,
                              .cycle = {.bars = 1}});
        (void)project.add_offset(lfo, volume, 0.05);
        project.set_automation(PluginParameterDestination{clap, tp::param_tone}, jumping());
        project.set_automation(PluginParameterDestination{vst3, tp::param_tone}, jumping());

        const DeviceId stack = project.add_device(bass, StackDevice::of(StackRole::effect));
        const LayerId layer = project.add_layer(bass, stack);
        const DeviceId squeeze =
            project.add_device_to_layer(layer, EffectDevice::of(EffectKind::compressor));
        macro = project.track(bass).device<StackDevice>(stack)->macros.front().id;
        threshold = EffectSettingDestination{squeeze, CompressorSetting::threshold};
        project.set_amount_range(project.add_offset(macro, threshold, 1.0), -40.0, -10.0);
        project.set_automation(MacroDestination{macro},
                               {{.tick = 0, .value = 0.0}, {.tick = 2 * bar, .value = 1.0}});
    }
    [[nodiscard]] ExportSettings settings(std::vector<ExportFile> files) const
    {
        ExportSettings all;
        all.files = std::move(files);
        all.to = 2 * bar;
        all.block_frames = block;
        all.hosting = hosting;
        all.plugin_states.emplace(late, states);
        return all;
    }
    // Gives the first plugin its latency, and keeps that for exports.
    void prepare(Engine& engine)
    {
        engine.plugins().set_hosting(hosting);
        engine.update(project);
        REQUIRE(engine.plugins().set_parameter(late, tp::param_latency,
                                               static_cast<double>(latency)));
    }
    PluginStates states;
};

void wait_for(const TimelineExport& made)
{
    while (made.running()) {
        std::this_thread::sleep_for(1ms);
    }
    INFO(made.failure());
    REQUIRE(made.state() == TimelineExport::State::done);
}

// The engine with the plugins as they are to be, resting at the start.
struct Playing {
    Engine engine;
    OfflineRenderer renderer{engine, stereo};

    explicit Playing(Song& song)
    {
        song.prepare(engine);
        // The Sandbox takes it once its main thread comes round, late on a busy machine.
        const auto until = std::chrono::steady_clock::now() + 20s;
        while (engine.compensated_latency() != latency
               && std::chrono::steady_clock::now() < until) {
            (void)renderer.render(block);
            (void)engine.poll_plugins();
            std::this_thread::sleep_for(1ms);
        }
        REQUIRE(engine.compensated_latency() == latency);
        song.states = engine.plugins().states_to_copy(song.late);
    }
};

} // namespace

TEST_CASE("Automation goes under modulation, through a Macro and into plugins, on its samples",
          "[engine][AUT-5][AUT-6][AUT-7][MIX-9][test_plugins][acceptance][scenario-35]")
{
    Song song;
    Playing playing(song);
    const auto logged = [&](const char* kind) {
        return tp::events_of_kind(tp::read_recorder_log(song.log.path()), kind);
    };
    const std::size_t values_before = logged("param_value").size();
    const std::size_t mods_before = logged("param_mod").size();
    REQUIRE(playing.engine.transport().play());
    const DestinationRange range = DestinationRange::volume();
    std::vector<float> heard;
    for (std::size_t done = 0; done < 2 * bar_frames; done += block) {
        const auto part = playing.renderer.render(block)[0];
        heard.insert(heard.end(), part.begin(), part.end());
        // The Macro's Lane, through its Range mapping.
        if (done > 4 * block) {
            const auto now = playing.engine.modulated(song.threshold);
            REQUIRE(now);
            const double at = static_cast<double>(done) / (2.0 * bar_frames);
            CHECK(*now == Approx(-40.0 + 30.0 * at).margin(0.5));
        }
    }

    // What the first track puts out: its Lane, with the LFO's Offset on top, late by the
    // plugin's latency.
    Engine alone;
    Song quiet;
    quiet.project.set_track_mute(quiet.bass, true);
    Playing voice(quiet);
    REQUIRE(voice.engine.transport().play());
    const std::vector<float> track = voice.renderer.render(2 * bar_frames)[0];
    const auto expected = [&](std::size_t frame) {
        const double part = static_cast<double>(frame) / (2.0 * bar_frames);
        // Evenly along the travel (AUT-3).
        const double lane = std::lerp(range.travel_of(std::pow(10.0, -6.0 / 20.0)),
                                      range.travel_of(std::pow(10.0, -18.0 / 20.0)), part);
        const double up = frame / (bar_frames / 2) % 2 == 0 ? 1.0 : -1.0;
        const double travel =
            std::clamp(lane + 0.05 * up, 0.0, 1.0);
        return 0.5 * range.value_at(travel) / std::numbers::sqrt2; // in the centre (MIX-2)
    };
    // Away from the clip's fade and the LFO's steps, which are gone over in a few milliseconds.
    for (std::size_t frame = 2'000; frame + latency < track.size(); frame += 97) {
        if (frame % (bar_frames / 2) < 1'000) {
            continue;
        }
        CAPTURE(frame);
        REQUIRE(static_cast<double>(track[frame + latency])
                == Approx(expected(frame)).epsilon(2.0e-3));
    }

    // The jump reaches each plugin on its sample, as late as the sound it goes with.
    const std::size_t jump = bar_frames / 2 + latency;
    for (const bool as_values : {false, true}) {
        CAPTURE(as_values);
        const auto sent = logged(as_values ? "param_value" : "param_mod");
        std::vector<std::pair<std::size_t, double>> after;
        for (std::size_t n = as_values ? values_before : mods_before; n < sent.size(); ++n) {
            after.emplace_back(sent[n].integer("offset"),
                               as_values ? sent[n].real("value") : 0.5 + sent[n].real("amount"));
        }
        const auto down = std::ranges::find_if(after, [](const auto& event) {
            return std::abs(event.second - 0.125) < 1.0e-6;
        });
        REQUIRE(down != after.end());
        CHECK(down->first == jump % block);
        REQUIRE(down != after.begin());
        CHECK(std::prev(down)->second == Approx(0.75).margin(1.0e-3));
    }
}

TEST_CASE("A song is exported as Main and as tracks, as it plays, and as a loop",
          "[engine][EXP-3][EXP-4][EXP-7][EXP-10][EXP-13][test_plugins][acceptance][scenario-41]")
{
    Song song;
    Playing playing(song);
    const auto file = [&](const std::string& name) { return song.out.path() / name; };
    const auto make = [&](ExportSettings settings) {
        const TimelineExport made(song.project, std::move(settings));
        wait_for(made);
    };
    const std::vector<ExportFile> all{{.path = file("Main.wav")},
                                      {.path = file("Voice.wav"), .track = song.voice},
                                      {.path = file("Bass.wav"), .track = song.bass}};
    ExportSettings as_float = song.settings(all);
    make(as_float);

    // The same as playing it.
    REQUIRE(playing.engine.transport().play());
    const AudioData main = read_audio_file(file("Main.wav"));
    REQUIRE(main.frames() == 2 * bar_frames);
    const RenderedChannels heard = playing.renderer.render(main.frames() + latency);
    for (std::size_t side = 0; side < 2; ++side) {
        CHECK(std::equal(main.channel(side).begin(), main.channel(side).end(),
                         heard[side].begin() + latency));
    }
    // The tracks add up to it.
    const AudioData voice = read_audio_file(file("Voice.wav"));
    const AudioData bass = read_audio_file(file("Bass.wav"));
    float apart = 0.0F;
    for (std::size_t n = 0; n < main.frames(); ++n) {
        apart = std::max(apart, std::abs(voice.channel(0)[n] + bass.channel(0)[n]
                                         - main.channel(0)[n]));
    }
    CHECK(apart < 1.0e-6F);

    // Again, it is the same file; so it is in 24 bits, as WAV and as FLAC.
    const std::string first = read_text(file("Main.wav"));
    make(as_float);
    CHECK(read_text(file("Main.wav")) == first);
    for (const bool flac : {false, true}) {
        CAPTURE(flac);
        const auto name = file(flac ? "Main.flac" : "Main 24.wav");
        ExportSettings settings = song.settings({{.path = name}});
        settings.format = {.kind = flac ? AudioFileKind::flac : AudioFileKind::wav, .bits = 24};
        make(settings);
        const std::string once = read_text(name);
        make(settings);
        CHECK(read_text(name) == once);
        const AudioData read = read_audio_file(name);
        REQUIRE(read.frames() == main.frames());
        float most = 0.0F;
        for (std::size_t n = 0; n < main.frames(); ++n) {
            most = std::max(most, std::abs(read.channel(0)[n] - main.channel(0)[n]));
        }
        CHECK(most < 1.0e-6F);
    }

    // As a loop its end goes on into its start.
    ExportSettings loop = song.settings({{.path = file("Loop.wav")}});
    loop.as_loop = true;
    // From inside their files, whose own first samples are never faded (AUD-44).
    for (const TrackId track : {song.voice, song.bass}) {
        TimelineClip inside = song.project.track(track).timeline.front();
        inside.clip.audio()->start = 1'000;
        song.project.clear_timeline(track, 0, 100 * bar);
        song.project.place_clip(track, std::move(inside), 0);
    }
    // The same level at both ends.
    song.project.set_automation(song.volume, {{.tick = 0, .value = -6.0}});
    song.project.set_automation(MacroDestination{song.macro}, {{.tick = 0, .value = 0.5}});
    make(loop);
    const AudioData round = read_audio_file(file("Loop.wav"));
    float step = 0.0F; // within it
    for (std::size_t n = 1; n < round.frames(); ++n) {
        step = std::max(step, std::abs(round.channel(0)[n] - round.channel(0)[n - 1]));
    }
    CAPTURE(round.channel(0)[0], round.channel(0)[round.frames() - 1]);
    CHECK(std::abs(round.channel(0)[0] - round.channel(0)[round.frames() - 1]) <= step * 1.01F);
}

TEST_CASE("A plugin with a Lane crashes in the song: the others play on, and reloaded it is where "
          "the Lane is",
          "[engine][PLG-12][AUT-6][PRJ-13][test_plugins][acceptance][scenario-43]")
{
    const auto build = [](Project& project, const TempFolder& sources, bool with_crash) {
        const auto file = sources.write(
            "tone.wav", evenflow::test::float_wav_file(48'000, {std::vector<float>(400'000, 0.25F)}));
        const TrackId other = evenflow::test::add_unity_track(project, "Other");
        const ClipId clip = project.import_audio_clip(other, 0, file).id;
        project.set_clip_stretch(clip, false);
        project.set_clip_loop(clip, false);
        project.place_clip(other, project.as_on_timeline(clip), 0);
        const TrackId doomed = project.add_midi_track("Doomed"); // without a note
        if (!with_crash) {
            return DeviceId{};
        }
        const DeviceId crash = project.set_instrument(doomed, found_plugin(tp::Kind::crash));
        // Up to a quarter of the way it goes, and then it does not.
        project.set_automation(PluginParameterDestination{crash, tp::param_crash},
                               {{.tick = 0, .value = 0.0},
                                {.tick = 2 * quarter, .value = 1.0, .hold = true},
                                {.tick = 3 * quarter, .value = 0.0, .hold = true}});
        project.set_automation(PluginParameterDestination{crash, tp::param_gain},
                               {{.tick = 0, .value = -48.0}, {.tick = 4 * bar, .value = 0.0}});
        return crash;
    };
    const tp::ScopedLog log;
    TempFolder sources;
    const auto session = [&](Project& project, Engine& engine) {
        engine.plugins().set_hosting({.sandbox = EVENFLOW_SANDBOX,
                                      .plugins = {found_plugin(tp::Kind::crash)},
                                      .wait = 250ms,
                                      .loading = PluginLoading::blocking});
        engine.transport().set_tempo(project.tempo());
        engine.update(project);
    };
    std::vector<float> expected;
    {
        Project project{sources.path() / "Without", 1};
        (void)build(project, sources, false);
        Engine engine;
        session(project, engine);
        OfflineRenderer renderer(engine, stereo);
        REQUIRE(engine.transport().play());
        expected = renderer.render(3 * bar_frames)[0];
    }
    Project project{sources.path() / "With", 1};
    const DeviceId crash = build(project, sources, true);
    Engine engine;
    session(project, engine);
    OfflineRenderer renderer(engine, stereo);
    REQUIRE(engine.transport().play());
    std::vector<float> heard = renderer.render(bar_frames)[0];
    REQUIRE(tp::events_of_kind(tp::read_recorder_log(log.path()), "crash").size() == 1);
    const auto give_up = std::chrono::steady_clock::now() + 10s;
    while (engine.plugins().crashed().empty() && std::chrono::steady_clock::now() < give_up) {
        (void)engine.poll_plugins();
        std::this_thread::sleep_for(1ms);
    }
    REQUIRE(engine.plugins().crashed() == std::vector{crash});

    REQUIRE(engine.plugins().reload({{.device = crash}}));
    (void)engine.poll_plugins();
    CHECK(engine.plugins().crashed().empty());
    const auto rest = renderer.render(2 * bar_frames)[0];
    heard.insert(heard.end(), rest.begin(), rest.end());
    CHECK(heard == expected); // the other track, all the time
    CHECK(engine.plugins().crashed().empty());
    const auto now = engine.modulated(PluginParameterDestination{crash, tp::param_gain});
    REQUIRE(now);
    // Three of four bars, less the plugin's block.
    CHECK(*now == Approx(-48.0 + 48.0 * 3.0 / 4.0).margin(0.2));
}
