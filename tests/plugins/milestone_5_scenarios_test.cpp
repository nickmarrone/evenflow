// SPDX-License-Identifier: AGPL-3.0-or-later

// Acceptance scenarios 69, 70 and 73 of milestone 5, which need plugins.

#include "../app/recording_bench.hpp"
#include "../engine/output_tap.hpp"
#include "../engine/wav_writer.hpp"
#include "../support/arrange.hpp"
#include "../support/device.hpp"
#include "../engine/device_helpers.hpp"
#include "playback_support.hpp"

#include <evenflow/app/freezer.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/note_curves.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/tuning.hpp>

#include "common/plugin_spec.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace evenflow::test;
using namespace std::chrono_literals;
namespace tp = evenflow::test_plugins;

namespace {

constexpr std::uint32_t block = 128;
constexpr Tick bar = 4 * beat;
constexpr std::size_t beat_frames = 24'000; // at 120 BPM

PluginHosting hosting_of(const PluginInfo& plugin)
{
    return {.sandbox = EVENFLOW_SANDBOX,
            .plugins = {plugin},
            .wait = 10s,
            .loading = PluginLoading::blocking};
}

double cents(double a, double b)
{
    return std::abs(1200.0 * std::log2(a / b));
}

// How far the formats say that a note is from its key, in semitones.
double semitones(tp::Format format, double value)
{
    return format == tp::Format::clap ? value : (value - 0.5) * 240.0;
}
constexpr std::int64_t tuning_expression = 2; // in both

std::size_t frame_of(const tp::LoggedEvent& event)
{
    return static_cast<std::size_t>(event.integer("block") * block + event.integer("offset"));
}

} // namespace

TEST_CASE("Acceptance scenario 69: a scale of 19 steps sounds the same from two plugins, by pitch "
          "bend and from an oscillator",
          "[plugins][SCL-1][SCL-2][SCL-4][SCL-5][SCL-6][test_plugins][acceptance][scenario-69]")
{
    // Each of the 12 keys of an octave has a step of the 19, and A is the reference.
    std::string scale = "Nineteen equal steps\n19\n";
    for (int n = 1; n < 19; ++n) {
        scale += std::to_string(1200.0 * n / 19.0) + "\n";
    }
    scale += "2/1\n";
    const std::string mapping =
        "12\n0\n127\n60\n69\n432.0\n19\n0\n1\n3\n5\n6\n8\n9\n11\n12\n14\n15\n17\n";
    const ChosenTuning tuning{TuningSettings{.scale = TuningSettings::File{"Nineteen", scale},
                                             .mapping = TuningSettings::File{"Keys", mapping}}};
    const std::vector<int> steps{0, 1, 3, 5, 6, 8, 9, 11, 12, 14, 15, 17};
    std::vector<std::uint8_t> keys;
    for (int n = 0; n < 25; ++n) {
        keys.push_back(static_cast<std::uint8_t>(48 + n));
    }
    const auto right = [&](std::uint8_t key) {
        const int from_middle = key - 60;
        const int octave = from_middle < 0 ? -((11 - from_middle) / 12) : from_middle / 12;
        const int step = steps[static_cast<std::size_t>(from_middle - 12 * octave)] + 19 * octave;
        return 432.0 * std::exp2((step - 14) / 19.0);
    };

    TempFolder folder;
    Project project(folder.path(), 1);
    project.set_launch_quantization(LaunchQuantization::none());
    project.set_tuning(tuning);
    const TrackId track = project.add_midi_track("Keys");
    const ClipId clip = project.create_midi_clip(track, 0).id;
    project.set_midi_clip_length(clip, static_cast<Tick>(keys.size()) * beat);
    for (std::size_t n = 0; n < keys.size(); ++n) {
        project.add_midi_note(clip, {.pitch = keys[n],
                                     .start = static_cast<Tick>(n) * beat,
                                     .length = beat / 2});
    }
    const std::size_t frames = keys.size() * beat_frames;
    std::vector<double> played; // in Hz, one of each note

    const auto from_plugin = [&](tp::Format format) {
        const tp::ScopedLog log;
        const PluginInfo plugin = found_plugin(tp::Kind::recorder_instrument, format);
        (void)project.set_instrument(track, plugin);
        Engine engine;
        engine.plugins().set_hosting(hosting_of(plugin));
        OfflineRenderer renderer(engine, {.sample_rate = 48'000.0, .max_block_frames = block,
                                          .output_channels = 2});
        engine.update(project);
        REQUIRE(engine.launch_clip(track, clip));
        (void)renderer.render(frames);
        return tp::read_recorder_log(log.path());
    };
    const auto from_key = [](double key) { return 440.0 * std::exp2((key - 69.0) / 12.0); };

    SECTION("a plugin of each format")
    {
        const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
        CAPTURE(format == tp::Format::vst3);
        std::map<std::int64_t, double> by_note;
        std::vector<std::int64_t> order;
        for (const tp::LoggedEvent& event : from_plugin(format)) {
            if (event.kind == "note_on") {
                order.push_back(event.integer("note_id"));
                by_note[order.back()] = static_cast<double>(event.integer("key"));
            } else if (event.kind == "note_expr" && event.integer("expr") == tuning_expression) {
                by_note[event.integer("note_id")] += semitones(format, event.real("value"));
            }
        }
        for (const std::int64_t note : order) {
            played.push_back(from_key(by_note[note]));
        }
    }
    SECTION("one that knows only keys, by pitch bend")
    {
        const tp::ScopedEnvironment midi("EVENFLOW_TEST_PLUGIN_NOTES", "midi");
        constexpr double range = 2.0;
        project.set_track_bend_range(track, range);
        std::map<std::int64_t, double> bends; // by channel
        for (const tp::LoggedEvent& event :
             tp::events_of_kind(from_plugin(tp::Format::clap), "midi")) {
            const std::int64_t kind = event.integer("status") & 0xF0;
            const std::int64_t channel = event.integer("status") & 0x0F;
            if (kind == 0xE0) {
                bends[channel] = static_cast<double>(event.integer("data1")
                                                     + 128 * event.integer("data2") - 8192)
                                 / 8192.0 * range;
            } else if (kind == 0x90 && event.integer("data2") > 0) {
                played.push_back(
                    from_key(static_cast<double>(event.integer("data1")) + bends[channel]));
            }
        }
    }
    SECTION("an oscillator of a volt an octave")
    {
        (void)project.add_device(track, PitchGateDevice{});
        set_pitch_gate_output(project, track, &PitchGateVoiceOutputs::pitch, "Pitch");
        Engine engine;
        set_cv_outputs(engine, {{"Pitch", 2, 10.0}});
        Tap tap(engine);
        LoopbackDevice device(tap, {.sample_rate = 48'000.0,
                                    .max_block_frames = block,
                                    .input_channels = 4,
                                    .output_channels = 4});
        engine.update(project);
        REQUIRE(engine.launch_clip(track, clip));
        device.step(frames + 2 * std::size_t{block});
        // It is at C4 at 0 V; how far its phase gets in a fifth of a second is what it plays.
        for (std::size_t n = 0; n < keys.size(); ++n) {
            constexpr std::size_t lasts = 9'600;
            double turns = 0.0;
            for (std::size_t frame = 0; frame < lasts; ++frame) {
                const double volts =
                    10.0
                    * static_cast<double>(tap.output(2, n * beat_frames + 1'000 + frame));
                turns += from_key(60.0) * std::exp2(volts) / 48'000.0;
            }
            played.push_back(turns / (static_cast<double>(lasts) / 48'000.0));
        }
        device.stop();
    }

    REQUIRE(played.size() >= keys.size());
    for (std::size_t n = 0; n < keys.size(); ++n) {
        CAPTURE(n, keys[n], played[n], right(keys[n]));
        CHECK(cents(tuning.tuning()->frequency(keys[n]), right(keys[n])) < 0.01);
        CHECK(cents(played[n], right(keys[n])) < 1.0);
    }
}

TEST_CASE("Acceptance scenario 70: a chord of MPE is recorded, one note of it bent afterwards, and "
          "each has its own curve in plugins and in the modular",
          "[plugins][MPE-1][MPE-3][MPE-4][MPE-5][MPE-7][test_plugins][acceptance][scenario-70]")
{
    using Kind = NoteExpressionKind;
    Bench bench;
    set_midi_inputs(bench.engine, {{.name = "Keyboard", .mpe = true}});
    TrackId keys{};
    (void)bench.session->editor().edit("Keys", [&] {
        keys = bench.project().add_midi_track("Keys");
        bench.project().set_track_midi_input(keys, MidiInputSource{.port = "Keyboard"});
    });
    bench.run(256);
    bench.engine.recorder().arm(keys, true);
    bench.start();
    const auto at = [&](double beats, const MidiMessage& message) {
        bench.device->send_midi(0,
                                bench.started
                                    + static_cast<std::uint64_t>(beats
                                                                 * static_cast<double>(beat_frames))
                                    + bench.device->output_latency_frames(),
                                message);
    };
    // Four notes, three of which go their own way in a beat: up 2, down 1 and up 7 semitones.
    const std::vector<int> pitches{60, 64, 67, 71};
    const std::vector<double> bent{2.0, -1.0, 7.0, 0.0};
    for (std::uint8_t n = 0; n < 4; ++n) {
        const auto channel = static_cast<std::uint8_t>(n + 1);
        at(1.0, MidiMessage::note_on(channel, static_cast<std::uint8_t>(pitches[n]), 100));
        for (int step = 1; step <= 100 && bent[n] != 0.0; ++step) {
            at(1.0 + step / 100.0,
               MidiMessage::pitch_bend(channel, MidiMessage::no_bend
                                                    + static_cast<int>(std::lround(
                                                        bent[n] / 48.0 * 8192.0 * step / 100.0))));
        }
        at(3.0, MidiMessage::note_off(channel, static_cast<std::uint8_t>(pitches[n]), 64));
    }
    bench.run(4 * beat_frames);
    CHECK(bench.stop().written);
    REQUIRE(bench.clips(keys).size() == 1);
    const ClipId clip = bench.clips(keys).front().id();

    // The last one is bent by hand: an octave down over the whole note.
    std::vector<MidiNote> notes = bench.clips(keys).front().clip.midi()->notes;
    REQUIRE(notes.size() == 4);
    std::ranges::sort(notes, {}, &MidiNote::pitch);
    notes[3].curves = notes[3].curves.with(
        Kind::bend, {{.tick = 0, .value = 0.0}, {.tick = notes[3].length, .value = -12.0}});
    (void)bench.session->editor().edit("Bend", [&] {
        std::vector<MidiNote> sorted = notes;
        std::ranges::sort(sorted, [](const MidiNote& a, const MidiNote& b) {
            return std::pair(a.start, a.pitch) < std::pair(b.start, b.pitch);
        });
        bench.project().set_midi_notes(clip, sorted);
    });
    Project project = bench.project();
    const TimelineClip& placed = project.track(keys).timeline.front();
    const Tick clip_starts = placed.position - placed.clip.midi()->start;
    // How far a note is bent on a frame of the song, by its curve.
    const auto due = [&](std::size_t note, std::size_t frame) {
        const Tick tick = static_cast<Tick>(static_cast<double>(frame) * static_cast<double>(beat)
                                            / static_cast<double>(beat_frames))
                          - clip_starts - notes[note].start;
        return notes[note].curves.value_at(Kind::bend, tick);
    };
    constexpr std::size_t from = beat_frames + 1'000;
    constexpr std::size_t to = 3 * beat_frames - 1'000;

    SECTION("by a plugin of each format")
    {
        const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
        CAPTURE(format == tp::Format::vst3);
        const tp::ScopedLog log;
        const PluginInfo plugin = found_plugin(tp::Kind::recorder_instrument, format);
        (void)project.set_instrument(keys, plugin);
        Engine engine;
        engine.plugins().set_hosting(hosting_of(plugin));
        OfflineRenderer renderer(engine, {.sample_rate = 48'000.0, .max_block_frames = block,
                                          .output_channels = 2});
        engine.update(project);
        // Blocks count from where the log begins, and the song with the first that is rendered.
        REQUIRE(engine.transport().play());
        (void)renderer.render(4 * beat_frames);
        const auto events = tp::read_recorder_log(log.path());
        std::map<std::int64_t, std::size_t> notes_by_id;
        std::vector<std::size_t> starts(4, 0);
        for (const tp::LoggedEvent& event : events) {
            if (event.kind == "note_on") {
                const auto found = std::ranges::find(pitches, static_cast<int>(event.integer("key")));
                REQUIRE(found != pitches.end());
                const auto n = static_cast<std::size_t>(found - pitches.begin());
                notes_by_id[event.integer("note_id")] = n;
                starts[n] = frame_of(event);
            }
        }
        REQUIRE(notes_by_id.size() == 4);
        std::vector<std::size_t> told(4, 0);
        double most = 0.0;
        for (const tp::LoggedEvent& event : events) {
            if (event.kind != "note_expr" || event.integer("expr") != tuning_expression) {
                continue;
            }
            const std::size_t n = notes_by_id.at(event.integer("note_id"));
            const std::size_t since = frame_of(event) - starts[n];
            const auto began = static_cast<std::size_t>(
                std::ceil(static_cast<double>(clip_starts + notes[n].start)
                          * static_cast<double>(beat_frames) / static_cast<double>(beat)));
            most = std::max(most, std::abs(semitones(format, event.real("value"))
                                           - due(n, began + since)));
            ++told[n];
        }
        for (const std::size_t each : told) {
            CHECK(each > 50);
        }
        CHECK(most < 0.1);
    }
    SECTION("by four voices of the modular")
    {
        (void)project.add_device(
            keys, PitchGateDevice{
                      .voices = {{.pitch = "P1"}, {.pitch = "P2"}, {.pitch = "P3"}, {.pitch = "P4"}}});
        Engine engine;
        std::vector<CvOutput> outputs;
        for (const char* name : {"P1", "P2", "P3", "P4"}) {
            outputs.push_back({name, static_cast<std::uint32_t>(2 + outputs.size()), 10.0});
        }
        set_cv_outputs(engine, std::move(outputs));
        Tap tap(engine);
        LoopbackDevice device(tap, {.sample_rate = 48'000.0,
                                    .max_block_frames = block,
                                    .input_channels = 6,
                                    .output_channels = 6});
        engine.update(project);
        device.start();
        REQUIRE(engine.transport().play());
        device.step(4 * beat_frames);
        // Which voice has which note is the allocation's business.
        std::vector<std::size_t> has;
        for (std::size_t voice = 0; voice < 4; ++voice) {
            const double volts = 10.0 * static_cast<double>(tap.output(2 + voice, from));
            std::size_t nearest = 0;
            double apart = 99.0;
            for (std::size_t n = 0; n < 4; ++n) {
                const double of = (pitches[n] - 60.0 + due(n, from)) / 12.0;
                if (std::abs(of - volts) < apart) {
                    apart = std::abs(of - volts);
                    nearest = n;
                }
            }
            has.push_back(nearest);
        }
        std::vector<std::size_t> all = has;
        std::ranges::sort(all);
        CHECK(all == std::vector<std::size_t>{0, 1, 2, 3});
        double most = 0.0; // in semitones
        for (std::size_t frame = from; frame < to; frame += 97) {
            for (std::size_t voice = 0; voice < 4; ++voice) {
                const double volts = 10.0 * static_cast<double>(tap.output(2 + voice, frame));
                const double of = pitches[has[voice]] - 60.0 + due(has[voice], frame);
                most = std::max(most, std::abs(12.0 * volts - of));
            }
        }
        CHECK(most < 0.02);
        device.stop();
    }
}

TEST_CASE("Acceptance scenario 73: twenty tracks of plugins are frozen, and sound the same without "
          "a plugin running",
          "[plugins][FRZ-1][FRZ-2][FRZ-3][FRZ-9][test_plugins][acceptance][scenario-73]")
{
    constexpr std::size_t count = 20;
    TempFolder folder;
    const auto files = folder.path() / "song";
    Project project(files, 1);
    project.set_launch_quantization(LaunchQuantization::none());
    const PluginInfo plugin = found_plugin(tp::Kind::recorder_instrument);
    Engine engine;
    engine.plugins().set_hosting(hosting_of(plugin));
    ProjectEditor editor(project, engine);
    std::vector<TrackId> tracks;
    REQUIRE(editor.edit("Set up", [&] {
        for (std::size_t n = 0; n < count; ++n) {
            const TrackId track = project.add_midi_track("Keys " + std::to_string(n + 1));
            project.set_track_volume(track, -26.0);
            (void)project.set_instrument(track, plugin);
            (void)project.add_device(track, EffectDevice::of(EffectKind::filter));
            const ClipId clip = project.create_midi_clip(track, 0).id;
            project.set_midi_clip_length(clip, bar);
            for (int note = 0; note < 4; ++note) {
                project.add_midi_note(
                    clip, {.pitch = static_cast<std::uint8_t>(40 + 2 * n + static_cast<std::size_t>(note)),
                           .start = note * beat,
                           .length = beat / 2});
            }
            (void)project.place_clip(track, project.as_on_timeline(clip), 0);
            tracks.push_back(track);
        }
    }).empty());

    const auto played = [&](const Project& song, bool with_plugins, bool launched) {
        Engine player;
        if (with_plugins) {
            player.plugins().set_hosting(hosting_of(plugin));
        }
        OfflineRenderer renderer(player, {.sample_rate = 48'000.0, .max_block_frames = block,
                                          .output_channels = 2});
        player.update(song);
        if (launched) {
            REQUIRE(player.launch_scene(song.scenes().front().id));
        } else {
            REQUIRE(player.transport().play());
        }
        return renderer.render(5 * beat_frames);
    };
    const auto apart = [](const RenderedChannels& a, const RenderedChannels& b) {
        float most = 0.0F;
        for (std::size_t side = 0; side < 2; ++side) {
            for (std::size_t n = 0; n < a[side].size(); ++n) {
                most = std::max(most, std::abs(a[side][n] - b[side][n]));
            }
        }
        return most;
    };
    const RenderedChannels timeline = played(project, true, false);
    const RenderedChannels grid = played(project, true, true);
    const float loudest = *std::ranges::max_element(timeline[0]);
    REQUIRE(loudest > 0.01F);
    REQUIRE(*std::ranges::max_element(grid[0]) > 0.01F);
    const ProjectSnapshot before = project.snapshot();

    Freezer freezer(editor, engine);
    OfflineRenderer meanwhile(engine, {.sample_rate = 48'000.0, .max_block_frames = block,
                                       .output_channels = 2});
    REQUIRE(freezer.begin(tracks).empty());
    const auto end = std::chrono::steady_clock::now() + 600s; // the sanitizers take long
    while (freezer.running()) {
        REQUIRE(std::chrono::steady_clock::now() < end);
        editor.poll();
        (void)meanwhile.render(block);
        CHECK(freezer.poll().empty());
        std::this_thread::sleep_for(1ms);
    }
    CHECK(std::ranges::all_of(tracks, [&](TrackId track) { return project.track(track).frozen; }));

    // 90 dB below, in the Grid and on the Timeline; and this engine has no plugins at all.
    constexpr float below_90_db = 3.1622776e-5F;
    CHECK(apart(timeline, played(project, false, false)) < below_90_db);
    CHECK(apart(grid, played(project, false, true)) < below_90_db);

    save_project(project);
    Project again = open_project(files);
    CHECK(again.tracks_to_freeze_again().empty());
    CHECK(apart(timeline, played(again, false, false)) < below_90_db);
    for (const TrackId track : tracks) {
        again.unfreeze(track);
        project.unfreeze(track);
    }
    CHECK(project.snapshot() == before);
    CHECK(project_document(again) == project_document(project));
    CHECK(apart(timeline, played(again, true, false)) < below_90_db);
}
