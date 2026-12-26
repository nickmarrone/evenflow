// SPDX-License-Identifier: AGPL-3.0-or-later

// Acceptance scenarios 29, 34 and 39 of milestone 3. The others are beside what they are about:
// each test that covers one has its tag.

#include "../support/arrange.hpp"
#include "../support/device.hpp"
#include "output_tap.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/consolidate.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/tempo_map.hpp>
#include <evenflow/engine/timeline_export.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::test::timeline;
using evenflow::test::copy_to_timeline;
using evenflow::test::set_timeline_length;
using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;
using evenflow::test::set_outputs;

namespace {

// Two bars of the noise at this tempo, so that a clip in time plays it frame by frame.
const Tempo quick = Tempo::from_bpm(240.0);

struct Placed {
    std::int64_t begins = 0;
    std::int64_t frames = 0;
    std::int64_t first = 0; // of the noise
};

} // namespace

TEST_CASE("Eight tracks over 64 bars play from the start, each clip and note on its samples",
          "[engine][TLN-3][TLN-6][TEST-13][acceptance][scenario-29]")
{
    const std::uint32_t block = GENERATE(16U, 128U, 441U, 4096U);
    CAPTURE(block);
    Sound song;
    Project& project = song.project;
    project.set_tempo(quick);
    project.set_clip_anchors(song.source, {{.sample = 0, .tick = 0},
                                           {.sample = song.noise.size(), .tick = 4 * bar}});
    project.set_clip_source_tempo(song.source, quick);
    project.set_clip_tick_region(song.source, 0, 4 * bar);

    // Three Audio Tracks, one of each kind, each into an output of its own.
    constexpr std::size_t kinds = 3;
    std::array<TrackId, kinds> sounds{song.track, evenflow::test::add_unity_track(project, "Two"),
                                      evenflow::test::add_unity_track(project, "Three")};
    std::array<std::vector<Placed>, kinds> placed;
    std::vector<HardwareOutput> outputs;
    for (std::size_t kind = 0; kind < kinds; ++kind) {
        const std::string name = "Out " + std::to_string(kind);
        const auto first = static_cast<std::uint32_t>(2 + 2 * kind);
        outputs.push_back({name, first, first + 1});
        project.set_track_output(sounds[kind], AudioOutput::to_hardware(name));
        for (int n = 0; n < 8; ++n) {
            const Tick at = n * 8 * bar + static_cast<Tick>(kind + 1) * 7'001 * (n + 1);
            const ClipId clip = copy_to_timeline(project, song.source, sounds[kind], at);
            const std::int64_t begins = frame_of(at, 0, quick);
            if (kind == 0) {
                project.set_clip_stretch(clip, false);
                project.set_clip_region(clip, 1'000, 61'003);
                placed[kind].push_back({begins, 60'003, 1'000});
            } else {
                project.set_clip_stretch_mode(clip, kind == 1 ? StretchMode::repitch
                                                              : StretchMode::high_quality);
                const Tick length = bar + 1'234 * (n + 1);
                project.set_clip_tick_region(clip, quarter, quarter + length);
                placed[kind].push_back(
                    {begins, frame_of(at + length, 0, quick) - begins, rate / 4});
            }
        }
    }
    // Five MIDI Tracks, each on a channel of its own.
    std::vector<TrackId> notes;
    for (int n = 0; n < 5; ++n) {
        const TrackId track = notes.emplace_back(project.add_midi_track("Notes"));
        project.set_track_midi_output(
            track, MidiOutputTarget{.port = "Synth", .channel = static_cast<std::uint8_t>(n + 1)});
        const ClipId phrase = project.create_midi_clip(track, 0).id;
        project.set_midi_clip_length(phrase, 2 * bar);
        for (int note = 0; note < 9; ++note) {
            project.add_midi_note(phrase, {.pitch = static_cast<std::uint8_t>(50 + note),
                                           .start = note * (70'001 + n),
                                           .length = 30'003 + n,
                                           .velocity = 90});
        }
        for (int at = n; at < 64; at += 8) {
            const ClipId clip = copy_to_timeline(project, phrase, track, at * bar + n * 333);
            set_timeline_length(project, clip, 5 * bar + 77);
        }
    }

    Engine engine;
    set_midi_outputs(engine, {{"Synth"}});
    set_outputs(engine, {}, {}, outputs);
    engine.transport().set_tempo(quick);
    engine.update(project);
    evenflow::test::Tap tap(engine);
    LoopbackDevice device(tap, {.sample_rate = static_cast<double>(rate),
                                .max_block_frames = block,
                                .input_channels = 8,
                                .output_channels = 8,
                                .midi_output_ports = 1});
    device.start();
    REQUIRE(engine.transport().play());
    device.step(static_cast<std::size_t>(frame_of(66 * bar, 0, quick)) + 2 * block);
    device.stop();

    for (std::size_t n = 0; n < notes.size(); ++n) {
        std::vector<Event> heard;
        for (const auto& event : device.midi_events(0)) {
            if (static_cast<std::size_t>(event.message.status & 0x0F) == n) {
                const bool on = event.message.is_note_on();
                heard.push_back({static_cast<std::int64_t>(event.frame), on, event.message.data1,
                                 on ? event.message.data2 : 0});
            }
        }
        std::ranges::sort(heard);
        CHECK(heard == notes_by_hand(project.track(notes[n]), 0, 65 * bar, quick));
    }
    for (std::size_t kind = 0; kind < kinds; ++kind) {
        const std::vector<float> heard = tap.output(2 + 2 * kind);
        for (const Placed& clip : placed[kind]) {
            CAPTURE(kind, clip.begins);
            const auto at = static_cast<std::size_t>(clip.begins);
            CHECK((at == 0 || heard[at - 1] == 0.0F));
            for (std::int64_t n = 0; n < clip.frames; ++n) {
                const float wanted = song.noise[static_cast<std::size_t>(clip.first + n)];
                if (std::abs(heard[at + static_cast<std::size_t>(n)] - wanted) > 1.0e-6F) {
                    FAIL("frame " << n << " of the clip differs");
                }
            }
            CHECK(heard[at + static_cast<std::size_t>(clip.frames) + fade] == 0.0F);
        }
    }
}

TEST_CASE("Cut in ten places a clip sounds the same, and joined again, and turned round twice",
          "[engine][TED-7][TED-9][TED-10][TLN-8][acceptance][scenario-34]")
{
    const StretchMode mode = GENERATE(StretchMode::repitch, StretchMode::high_quality);
    Sound sound;
    Project& project = sound.project;
    project.set_tempo(Tempo::from_bpm(131.0));
    const ClipId whole = copy_to_timeline(project, sound.source, sound.track, 0);
    project.set_clip_stretch_mode(whole, mode);
    const auto frames = static_cast<std::size_t>(5 * rate);
    const std::vector<float> before = sound.render(frames, 256);

    ClipId rest = whole;
    for (int n = 1; n <= 10; ++n) {
        const auto next = project.split_clip(rest, n * (2 * bar / 11) + n * 17);
        REQUIRE(next.has_value());
        rest = *next;
    }
    REQUIRE(project.track(sound.track).timeline.size() == 11);
    CHECK(first_difference(sound.render(frames, 256), before) == frames);

    const TrackSpan span{.track = sound.track, .from = 0, .to = 2 * bar};
    const auto file = project.folder() / "media" / "made.wav";
    std::filesystem::create_directories(file.parent_path());
    ConsolidatingRender work = render_of(project, span, file, static_cast<std::uint32_t>(rate), 256);
    TimelineExport render(std::move(work.project), std::move(work.settings));
    while (render.running()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    INFO(render.failure());
    REQUIRE(render.state() == TimelineExport::State::done);
    TimelineClip joined = consolidated_audio(project, span, file);
    project.clear_timeline(span.track, span.from, span.to);
    const ClipId made = project.place_clip(span.track, std::move(joined), 0);
    REQUIRE(project.track(sound.track).timeline.size() == 1);
    const std::vector<float> after = sound.render(frames, 256);
    float apart = 0.0F;
    // Up to the end of it: that its last sample rings on for some frames more in the resampler
    // is after the time that was made one.
    const auto end = static_cast<std::size_t>(frame_of(2 * bar, 0, project.tempo()));
    for (std::size_t n = 0; n < end; ++n) {
        if (std::abs(after[n] - before[n]) > apart) {
            apart = std::abs(after[n] - before[n]);
            UNSCOPED_INFO("frame " << n << ": " << before[n] << " and " << after[n]);
        }
    }
    CHECK(apart < 1.0e-6F);

    project.reverse_clip(made);
    CHECK(first_difference(sound.render(frames, 256), after) < frames);
    project.reverse_clip(made);
    CHECK(first_difference(sound.render(frames, 256), after) == frames);
}

TEST_CASE("An Evenflow follows another through a ramp, a change of the bars and a loop",
          "[engine][midi][SYNC-12][SYNC-14][TMP-6][acceptance][scenario-39]")
{
    // From 140 down to 90 over eight bars, and to 7/8 on the way (scenario 38).
    constexpr std::uint32_t block = 64;
    const auto arrange = [](Project& project) {
        const TrackId track = project.add_midi_track("Beats");
        project.set_track_midi_output(track, MidiOutputTarget{.port = "Out", .channel = 1});
        const ClipId clip = project.create_midi_clip_at(track, 0, 24 * bar);
        for (int beat = 0; beat < 96; ++beat) {
            project.add_midi_note(clip, {.pitch = static_cast<std::uint8_t>(20 + beat),
                                         .start = beat * quarter,
                                         .length = quarter / 8,
                                         .velocity = 100});
        }
    };
    struct Side {
        evenflow::test::TempFolder folder;
        Project project{folder.path(), 1};
        Engine engine;
        LoopbackDevice device{engine, {.sample_rate = static_cast<double>(rate),
                                       .max_block_frames = block,
                                       .input_channels = 0,
                                       .output_channels = 2,
                                       .midi_output_ports = 1,
                                       .midi_input_ports = 1}};
        ~Side() { device.stop(); }
    };
    Side leader;
    arrange(leader.project);
    leader.project.set_tempo_changes(
        {{.tick = 0, .tempo = Tempo::from_bpm(140.0)},
         {.tick = 2 * bar, .tempo = Tempo::from_bpm(140.0), .ramps = true},
         {.tick = 10 * bar, .tempo = Tempo::from_bpm(90.0)}});
    leader.project.set_signature_changes(
        {{}, {.tick = 6 * bar, .signature = {.numerator = 7, .denominator = 8}}});
    leader.project.set_loop_range({.start = 10 * bar, .end = 12 * bar});
    leader.project.set_loops(true);
    set_midi_outputs(leader.engine, {{.name = "Out", .sync = true}});
    leader.engine.update(leader.project);
    leader.device.start();
    leader.device.step(3'008);
    REQUIRE(leader.engine.transport().play());
    leader.device.step(static_cast<std::size_t>(50 * rate));

    Side follower;
    arrange(follower.project);
    set_midi_outputs(follower.engine, {{.name = "Out"}});
    set_midi_inputs(follower.engine, {{.name = "In", .sync = true}});
    follower.engine.update(follower.project);
    follower.device.start();
    follower.device.step(block);
    constexpr std::uint64_t later = 1'024;
    for (const auto& event : leader.device.midi_events(0)) {
        if (event.message.is_clock_message()) {
            follower.device.send_midi(0, event.frame + later - block, event.message);
        }
    }
    follower.device.step(leader.device.frames_run() + later - block);

    struct Beat {
        std::int64_t frame = 0;
        int pitch = 0;
    };
    const auto beats = [](const Side& side, std::uint64_t late) {
        std::vector<Beat> all;
        for (const auto& event : side.device.midi_events(0)) {
            if (event.message.is_note_on()) {
                all.push_back({static_cast<std::int64_t>(event.frame)
                                   - static_cast<std::int64_t>(late),
                               event.message.data1});
            }
        }
        return all;
    };
    const std::vector<Beat> led = beats(leader, 0);
    const std::vector<Beat> followed = beats(follower, later);
    // Where the leader went back.
    std::vector<std::int64_t> jumps{led.front().frame};
    for (std::size_t n = 1; n < led.size(); ++n) {
        if (led[n].pitch < led[n - 1].pitch) {
            jumps.push_back(led[n].frame);
        }
    }
    REQUIRE(jumps.size() >= 4);
    constexpr std::int64_t beat_frames = 32'000; // at 90 BPM
    std::size_t checked = 0;
    for (const Beat& beat : led) {
        const bool settling = std::ranges::any_of(jumps, [&](std::int64_t jump) {
            return beat.frame >= jump && beat.frame < jump + 2 * beat_frames;
        });
        if (settling || beat.frame > led.back().frame - beat_frames) {
            continue;
        }
        const auto same = std::ranges::find_if(followed, [&](const Beat& other) {
            return other.pitch == beat.pitch && std::abs(other.frame - beat.frame) < 4'800;
        });
        CAPTURE(beat.frame, beat.pitch);
        REQUIRE(same != followed.end());
        // Within 5 ms, also in the ramp.
        CHECK(std::abs(same->frame - beat.frame) < 240);
        ++checked;
    }
    CHECK(checked > 40);
}
