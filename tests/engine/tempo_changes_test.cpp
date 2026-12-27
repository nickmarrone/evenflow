// SPDX-License-Identifier: AGPL-3.0-or-later

// The tempo and the time signature that change along the Timeline (TMP-1 to TMP-8): notes,
// audio, the metronome, clocks and launches, wherever playing starts and blocks end.

#include "../support/arrange.hpp"
#include "../support/device.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/tempo_map.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <numbers>
#include <string>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::timeline;
using evenflow::test::copy_to_timeline;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;
using evenflow::test::set_outputs;

namespace {

Tempo bpm(double value)
{
    return Tempo::from_bpm(value);
}

// Scenario 38: from bar 3 the tempo goes from 140 down to 90 over eight bars of 4/4; from
// bar 7 there are 7/8.
const std::vector<TempoChange> slowing{{.tick = 0, .tempo = bpm(140)},
                                       {.tick = 2 * bar, .tempo = bpm(140), .ramps = true},
                                       {.tick = 10 * bar, .tempo = bpm(90)}};
constexpr TimeSignature seven_eight{.numerator = 7, .denominator = 8};
const std::vector<SignatureChange> bars{{}, {.tick = 6 * bar, .signature = seven_eight}};

// The sample a tick sounds on, played from `from`: one sample after the other.
std::map<Tick, std::int64_t> played(const TempoMap& map, Tick from, std::vector<Tick> ticks)
{
    std::ranges::sort(ticks);
    std::map<Tick, std::int64_t> samples;
    TickPosition at{.tick = from};
    std::int64_t n = 0;
    for (const Tick tick : ticks) {
        while (at.tick < tick) {
            at = TickRate(static_cast<std::uint32_t>(rate), map.tempo_at(at.tick)).advance(at, 1);
            ++n;
        }
        samples[tick] = n;
    }
    return samples;
}

// A short click on every beat of so many bars at 120 BPM.
std::vector<float> beats(int count)
{
    std::vector<float> samples(static_cast<std::size_t>(count) * 96'000);
    for (std::size_t beat = 0; beat < static_cast<std::size_t>(count) * 4; ++beat) {
        for (std::size_t n = 0; n < 48; ++n) {
            samples[beat * 24'000 + n] = 0.8F * (1.0F - static_cast<float>(n) / 48.0F);
        }
    }
    return samples;
}

// The same with a slow swell of a tone on each beat but the first. A stretcher smears what is
// shorter than its window, but leaves the middle of a swell where it is; unless a cycle is a
// whole number of samples, when it is up to 2 ms off at any one tempo too.
std::vector<float> swells(int count, double cycle)
{
    std::vector<float> samples(static_cast<std::size_t>(count) * 96'000);
    for (std::size_t n = 0; n < samples.size(); ++n) {
        const double from_beat = std::remainder(static_cast<double>(n), 24'000.0);
        const double shape = std::exp(-from_beat * from_beat / (2.0 * 3'000.0 * 3'000.0));
        samples[n] = static_cast<float>(
            0.5 * shape * std::sin(static_cast<double>(n) * 2.0 * std::numbers::pi / cycle));
    }
    return samples;
}

double middle(const std::vector<float>& samples, std::int64_t at, std::int64_t around)
{
    double sum = 0.0;
    double weighed = 0.0;
    for (std::int64_t n = at - around; n < at + around; ++n) {
        const auto value = static_cast<double>(samples.at(static_cast<std::size_t>(n)));
        sum += value * value;
        weighed += value * value * static_cast<double>(n);
    }
    return weighed / sum;
}

// Where the sound is loudest within `around` samples of `at`.
std::int64_t loudest(const std::vector<float>& samples, std::int64_t at, std::int64_t around)
{
    const auto from = samples.begin() + std::max<std::int64_t>(at - around, 0);
    const auto to = samples.begin()
                    + std::min(at + around, static_cast<std::int64_t>(samples.size()));
    return std::max_element(from, to, [](float a, float b) { return std::abs(a) < std::abs(b); })
           - samples.begin();
}

struct Song {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId notes = project.add_midi_track("Notes");
    TrackId sound = evenflow::test::add_unity_track(project, "Sound");

    Song()
    {
        project.set_tempo_changes(slowing);
        project.set_signature_changes(bars);
        const ClipId clip = project.create_midi_clip_at(notes, 0, 14 * bar);
        for (int n = 0; n < 28; ++n) {
            project.add_midi_note(clip, {.pitch = static_cast<std::uint8_t>(40 + n),
                                         .start = n * 2 * quarter,
                                         .length = quarter,
                                         .velocity = 100});
        }
        project.set_track_midi_output(notes, MidiOutputTarget{.port = "Synth", .channel = 1});
    }
    // Clicks for each beat, from tick `at` of the Timeline.
    ClipId click_track(StretchMode mode, Tick at, int length, double swell_of = 0.0)
    {
        const auto file = sources.write(
            "clicks.wav", float_wav_file(static_cast<std::uint32_t>(rate), {swell_of > 0.0 ? swells(length, swell_of) : beats(length)}));
        const ClipId clip = project.import_audio_clip(sound, 0, file, true).id;
        project.set_clip_anchors(clip, {{.sample = 0, .tick = 0},
                                        {.sample = static_cast<std::size_t>(length) * 96'000,
                                         .tick = length * bar}});
        project.set_clip_source_tempo(clip, bpm(120));
        project.set_clip_loop(clip, false);
        project.set_clip_tick_region(clip, 0, length * bar);
        project.set_clip_stretch_mode(clip, mode);
        return copy_to_timeline(project, clip, sound, at);
    }
};

std::vector<float> rendered(const Project& project, std::uint32_t block, Tick from,
                            std::size_t frames, bool click = false)
{
    Engine engine;
    engine.update(project);
    engine.transport().set_tempo(project.tempo());
    engine.metronome().set_enabled(click);
    engine.metronome().set_volume(1.0);
    OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                      .max_block_frames = block,
                                      .output_channels = 2});
    (void)engine.transport().locate(from);
    (void)renderer.render(48'000); // gets ready
    (void)engine.transport().play();
    return renderer.render(frames)[0];
}

} // namespace

TEST_CASE("Notes and MIDI clocks fall on the sample that the changing tempo gives them",
          "[engine][TMP-1][TMP-2][TMP-3][TMP-6][RT-1][scenario-38]")
{
    const std::uint32_t block = GENERATE(16U, 480U, 4096U);
    const Tick from = GENERATE(as<Tick>{}, 0, 5 * bar + 77);
    CAPTURE(block, from);
    Song song;
    Engine engine;
    set_midi_outputs(engine, {{.name = "Synth", .sync = true}});
    engine.update(song.project);
    LoopbackDevice device(engine, {.sample_rate = static_cast<double>(rate),
                                   .max_block_frames = block,
                                   .output_channels = 2,
                                   .midi_output_ports = 1});
    device.start();
    REQUIRE(engine.transport().locate(from));
    device.step(4'096);
    REQUIRE(engine.transport().play());
    const std::uint64_t begins = device.frames_run();
    device.clear_midi_events();
    device.step(800'000);

    std::vector<Tick> ticks;
    for (int n = 0; n < 28; ++n) {
        if (n * 2 * quarter >= from) {
            ticks.push_back(n * 2 * quarter);
        }
    }
    const auto expected = played(song.project.tempo_map(), from, ticks);
    std::size_t found = 0;
    std::vector<std::int64_t> clocks;
    for (const auto& event : device.midi_events(0)) {
        const auto frame = static_cast<std::int64_t>(event.frame - begins);
        if (event.message == MidiMessage::clock()) {
            clocks.push_back(frame);
        }
        if (event.message.is_note_on()) {
            const Tick tick = (event.message.data1 - 40) * 2 * quarter;
            if (tick >= from) {
                ++found;
                REQUIRE(frame == expected.at(tick));
            }
        }
    }
    CHECK(found >= 12);
    // 24 clocks to the quarter note, whatever the tempo and the bars.
    constexpr Tick clock = quarter / 24;
    std::vector<Tick> clock_ticks;
    for (Tick at = (from + clock - 1) / clock; at * clock < 9 * bar; at += 7) {
        clock_ticks.push_back(at * clock);
    }
    for (const auto& [tick, frame] : played(song.project.tempo_map(), from, clock_ticks)) {
        if (frame > 799'000) {
            break;
        }
        INFO("clock at tick " << tick);
        REQUIRE(std::ranges::any_of(clocks, [f = frame](std::int64_t at) {
            return std::abs(at - f) <= 1;
        }));
    }
    device.stop();
}

TEST_CASE("The metronome counts from the last change of the time signature", "[engine][TMP-6][TMP-8][scenario-38]")
{
    const std::uint32_t block = GENERATE(64U, 1024U);
    const Tick from = GENERATE(as<Tick>{}, 0, 8 * bar);
    CAPTURE(block, from);
    Song song;
    const auto heard = rendered(song.project, block, from, 700'000, true);
    std::vector<Tick> ticks;
    for (Tick tick = from; tick < 6 * bar; tick += quarter) {
        ticks.push_back(tick);
    }
    const Tick eighth = quarter / 2;
    for (Tick tick = 6 * bar; tick < 12 * bar; tick += eighth) {
        if (tick >= from) {
            ticks.push_back(tick);
        }
    }
    float accent = 0.0F;
    for (const auto& [tick, frame] : played(song.project.tempo_map(), from, ticks)) {
        if (frame + 10 > static_cast<std::int64_t>(heard.size())) {
            break;
        }
        CAPTURE(tick, frame);
        const auto at = static_cast<std::size_t>(frame);
        REQUIRE(heard[at] != 0.0F);
        REQUIRE((at == 0 || heard[at - 1] == 0.0F));
        const bool first =
            tick < 6 * bar ? tick % bar == 0 : (tick - 6 * bar) % (7 * eighth) == 0;
        if (tick == from) {
            accent = std::abs(heard[at]);
        }
        if (from == 0) {
            REQUIRE((std::abs(heard[at]) >= accent * 0.99F) == first);
        }
    }
}

TEST_CASE("A launch waits for the bar that the song has there", "[engine][TMP-8][scenario-38]")
{
    Song song;
    const TrackId grid = song.project.add_midi_track("Grid");
    const ClipId clip = song.project.create_midi_clip(grid, 0).id;
    song.project.add_midi_note(clip, {.pitch = 100, .start = 0, .length = quarter, .velocity = 90});
    song.project.set_track_midi_output(grid, MidiOutputTarget{.port = "Synth", .channel = 2});
    Engine engine;
    set_midi_outputs(engine, {{.name = "Synth"}});
    engine.update(song.project);
    LoopbackDevice device(engine, {.sample_rate = static_cast<double>(rate),
                                   .max_block_frames = 512,
                                   .output_channels = 2,
                                   .midi_output_ports = 1});
    device.start();
    const Tick from = GENERATE(as<Tick>{}, 5 * bar + quarter, 7 * bar);
    REQUIRE(engine.transport().locate(from));
    device.step(4'096);
    REQUIRE(engine.transport().play());
    const std::uint64_t begins = device.frames_run();
    device.step(1'024);
    REQUIRE(engine.launch_clip(grid, clip));
    device.step(200'000);
    // The bar that 7/8 begins, or the second of those after it.
    const Tick due = from < 6 * bar ? 6 * bar : 6 * bar + 2 * 7 * quarter / 2;
    const auto expected = played(song.project.tempo_map(), from, {due}).at(due);
    const auto& events = device.midi_events(0);
    const auto begun = std::ranges::find_if(events, [](const auto& event) {
        return event.message.is_note_on() && event.message.data1 == 100;
    });
    REQUIRE(begun != events.end());
    CHECK(static_cast<std::int64_t>(begun->frame - begins) == expected);
    device.stop();
}

TEST_CASE("A stretched clip keeps to its ticks through a steep ramp", "[engine][TMP-5]")
{
    // From 60 to 180 BPM in a bar.
    const std::uint32_t block = GENERATE(64U, 512U, 4096U);
    CAPTURE(block);
    const auto play = [block](StretchMode mode, double swell_of) {
        Song song;
        song.project.set_tempo_changes({{.tick = 0, .tempo = bpm(60)},
                                        {.tick = 2 * bar, .tempo = bpm(60), .ramps = true},
                                        {.tick = 3 * bar, .tempo = bpm(180)}});
        (void)song.click_track(mode, 0, 8, swell_of);
        std::vector<Tick> ticks;
        for (int beat = 1; beat < 30; ++beat) {
            ticks.push_back(beat * quarter);
        }
        return std::pair(rendered(song.project, block, 0, 850'000),
                         played(song.project.tempo_map(), 0, ticks));
    };
    // In Tape each beat is on its sample.
    const auto [clicks, at] = play(StretchMode::repitch, 0.0);
    for (const auto& [tick, frame] : at) {
        CAPTURE(tick);
        CHECK(std::abs(loudest(clicks, frame, 4'000) - frame) <= 1);
    }
    // In Smooth it is where it is in Tape, to a millisecond, and once the tempo has
    // held for a beat to the frame that a step is off at most.
    const double cycle = GENERATE(60.1, 220.9);
    const auto exact = play(StretchMode::repitch, cycle).first;
    const auto stretched = play(StretchMode::high_quality, cycle).first;
    std::string late;
    double most = 0.0;
    double most_after = 0.0;
    for (const auto& [tick, frame] : at) {
        const double off = middle(stretched, frame, 7'500) - middle(exact, frame, 7'500);
        late += std::to_string(tick / quarter) + ": " + std::to_string(off) + "  ";
        (tick < 13 * quarter ? most : most_after) =
            std::max(tick < 13 * quarter ? most : most_after, std::abs(off));
    }
    INFO(late);
    CHECK(most <= 48.0);
    CHECK(most_after <= 2.0);
}

TEST_CASE("Playing from any bar gives what playing through gives there",
          "[engine][TMP-3][TMP-5][TMP-8][scenario-38]")
{
    const int kind = GENERATE(0, 1, 2);
    CAPTURE(kind);
    Song song;
    const ClipId clip =
        song.click_track(kind == 1 ? StretchMode::high_quality : StretchMode::repitch, bar, 10);
    if (kind == 2) {
        song.project.set_clip_stretch(clip, false); // at its own speed, whatever the tempo
    }
    const TempoMap& map = song.project.tempo_map();
    const auto through = rendered(song.project, 512, 0, 900'000);
    for (const Tick from : {3 * bar, 7 * bar + quarter}) {
        CAPTURE(from);
        const auto begins = played(map, 0, {from}).at(from);
        const auto part = rendered(song.project, 512, from, 300'000);
        int checked = 0;
        for (std::int64_t at = 30'000; at < 250'000; at += 15'000) {
            const std::int64_t there = loudest(through, begins + at, 9'000);
            if (std::abs(through[static_cast<std::size_t>(there)]) < 0.3F) {
                continue;
            }
            ++checked;
            const std::int64_t here = loudest(part, there - begins, 200);
            CAPTURE(at, there - begins, here);
            REQUIRE(std::abs(here - (there - begins)) <= (kind == 1 ? 48 : 2));
        }
        CHECK(checked > 6);
    }
}

TEST_CASE("The tempo and the bars of a place do not depend on how the transport got there",
          "[engine][TMP-3][TMP-8]")
{
    const std::uint32_t block = GENERATE(64U, 960U);
    Song song;
    Engine engine;
    engine.update(song.project);
    OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                      .max_block_frames = block,
                                      .output_channels = 2});
    Transport& transport = engine.transport();
    const TempoMap& map = song.project.tempo_map();
    for (const Tick to : {Tick{0}, 6 * bar, 12 * bar, 3 * bar + 5}) {
        REQUIRE(transport.locate(to));
        (void)renderer.render(block);
        const TransportState state = transport.state();
        CHECK(state.tick == to);
        CHECK(state.tempo == map.tempo_at(to));
        CHECK(state.meter == map.meter_at(to));
    }
    REQUIRE(transport.play());
    (void)renderer.render(48'000 * 6);
    const TransportState state = transport.state();
    // Sample by sample, at any buffer size; and so far ahead, the table is within a sample.
    TickPosition at{.tick = 3 * bar + 5};
    for (int n = 0; n < 48'000 * 6; ++n) {
        at = TickRate(48'000, map.tempo_at(at.tick)).advance(at, 1);
    }
    CHECK(state.tick == at.tick);
    CHECK(std::abs(SongRate(48'000, map).advance({.tick = 3 * bar + 5}, 48'000 * 6).tick - at.tick)
          <= 4);
    CHECK(state.meter == map.meter_at(state.tick));
    // What is typed now does not count.
    transport.set_tempo(bpm(200));
    (void)renderer.render(block);
    CHECK(transport.state().tempo != bpm(200));
}

TEST_CASE("Changing the tempos moves no clip, and they are saved", "[engine][TMP-1][TMP-4][TMP-8]")
{
    Song song;
    const ClipId clip = song.click_track(StretchMode::repitch, bar, 4);
    const auto before = song.project.tracks();
    song.project.set_tempo_changes({{.tick = 0, .tempo = bpm(100), .ramps = true},
                                    {.tick = 3 * bar, .tempo = bpm(70.35)}});
    CHECK(song.project.tracks() == before);
    CHECK(song.project.tempo() == bpm(100));
    CHECK_THROWS(song.project.set_tempo_changes({{.tick = 4}}));
    CHECK_THROWS(song.project.set_signature_changes({}));
    save_project(song.project);
    CHECK(open_project(song.folder.path()).tempo_map() == song.project.tempo_map());

    // One at its own speed is longer in ticks where the song is faster.
    song.project.set_clip_stretch(clip, false);
    const auto end = [&] {
        return song.project.find_clip(clip)->timeline->end(song.project.tempo_map());
    };
    const Tick slow = end();
    song.project.set_tempo(bpm(200));
    CHECK(end() > slow);
    const TempoMap& map = song.project.tempo_map();
    CHECK(std::abs(map.seconds_at(static_cast<double>(end()))
                   - map.seconds_at(static_cast<double>(bar)) - 8.0)
          < 0.0001);
    const auto taken = song.project.snapshot();
    song.project.set_tempo_changes({{}});
    song.project.restore(taken);
    CHECK(song.project.tempo_map().tempos().size() == 2);
}

TEST_CASE("What follows the tempo sounds the same wherever the blocks end",
          "[engine][TMP-3][TMP-6][TMP-8][RT-1][scenario-38]")
{
    Song song;
    // A steady signal under a square LFO of a bar, a synced delay on a track of clicks, and
    // the CV clock.
    const TrackId steady = evenflow::test::add_unity_track(song.project, "Steady");
    const auto file = song.sources.write(
        "steady.wav", float_wav_file(static_cast<std::uint32_t>(rate),
                                     {std::vector<float>(900'000, 0.25F)}));
    const ClipId held = song.project.import_audio_clip(steady, 0, file).id;
    song.project.set_clip_stretch(held, false);
    song.project.set_clip_loop(held, false);
    copy_to_timeline(song.project, held, steady, 0);
    song.project.set_track_output(steady, AudioOutput::to_hardware("Steady"));
    const ModulatorId lfo = song.project.add_lfo(steady);
    song.project.set_lfo(lfo, {.waveform = LfoWaveform::square,
                               .synced = true,
                               .cycle = {.bars = 1}});
    song.project.add_offset(lfo, TrackVolumeDestination{steady}, -0.5);
    (void)song.click_track(StretchMode::repitch, bar, 10);
    EffectDevice delay{.effect = EffectKind::delay,
                       .values = effect_type(EffectKind::delay).initial()};
    delay.values[DelaySetting::synced] = 1.0;
    delay.values[DelaySetting::left_note] = static_cast<double>(DelayNote::eighth_dotted);
    delay.values[DelaySetting::right_note] = static_cast<double>(DelayNote::quarter);
    song.project.add_device(song.sound, delay);
    song.project.add_device(song.sound, ClockDevice{.output = "Clock"});

    const auto render = [&](std::uint32_t block) {
        Engine engine;
        set_outputs(engine, {}, {{"Clock", 2, 10.0}}, {{"Steady", 3, 4}});
        engine.update(song.project);
        OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                          .max_block_frames = block,
                                          .output_channels = 5});
        (void)renderer.render(48'000);
        REQUIRE(engine.transport().play());
        return renderer.render(800'000);
    };
    const RenderedChannels all = render(64);
    REQUIRE(all.size() == 5);
    for (const std::uint32_t block : {480U, 4096U}) {
        const RenderedChannels other = render(block);
        for (std::size_t c = 0; c < all.size(); ++c) {
            double furthest = 0.0;
            for (std::size_t n = 0; n < all[c].size(); ++n) {
                furthest = std::max(furthest, std::abs(static_cast<double>(all[c][n])
                                                       - static_cast<double>(other[c][n])));
            }
            CAPTURE(block, c);
            CHECK(furthest < 1.0e-4);
        }
    }

    // Four pulses to the quarter note, each on the first sample at its tick.
    std::vector<Tick> pulses;
    for (Tick tick = 0; tick < 12 * bar; tick += quarter / 4) {
        pulses.push_back(tick);
    }
    const TempoMap& map = song.project.tempo_map();
    for (const auto& [tick, frame] : played(map, 0, pulses)) {
        if (frame >= 799'000) {
            break;
        }
        const auto at = static_cast<std::size_t>(frame);
        CAPTURE(tick, frame);
        REQUIRE(all[2][at] > 0.0F);
        REQUIRE((at == 0 || all[2][at - 1] == 0.0F));
    }
    // The LFO is up in the first half of each bar, of four quarters or seven eighths.
    std::vector<Tick> starts;
    for (Tick tick = bar; tick < 6 * bar; tick += bar) {
        starts.push_back(tick);
    }
    for (int n = 0; n < 5; ++n) {
        starts.push_back(6 * bar + n * 7 * quarter / 2);
    }
    for (const auto& [tick, frame] : played(map, 0, starts)) {
        if (frame >= 790'000) {
            break;
        }
        const auto at = static_cast<std::size_t>(frame);
        CAPTURE(tick, frame);
        const float before = all[3][at - 1'000];
        const float after = all[3][at + 4'000];
        CHECK(std::abs(before - after) > 0.02F);
        CHECK(std::abs(all[3][at - 10] - before) < 0.002F);
        CHECK(std::abs(all[3][at + 2'000] - after) < 0.002F);
    }
}

TEST_CASE("Repeating the loop range starts again at the tempo and the bar of its start",
          "[engine][TMP-3][TMP-8]")
{
    const std::uint32_t block = GENERATE(64U, 4096U);
    CAPTURE(block);
    Song song;
    song.project.set_loop_range({.start = 5 * bar, .end = 7 * bar});
    song.project.set_loops(true);
    Engine engine;
    set_midi_outputs(engine, {{.name = "Synth"}});
    engine.update(song.project);
    LoopbackDevice device(engine, {.sample_rate = static_cast<double>(rate),
                                   .max_block_frames = block,
                                   .output_channels = 2,
                                   .midi_output_ports = 1});
    device.start();
    REQUIRE(engine.transport().locate(5 * bar));
    device.step(4'096);
    REQUIRE(engine.transport().play());
    const std::uint64_t begins = device.frames_run();
    device.step(700'000);
    device.stop();
    const auto length =
        played(song.project.tempo_map(), 5 * bar, {6 * bar, 7 * bar});
    std::vector<std::int64_t> sixth; // the first note of bar 7, which 7/8 begins
    std::vector<std::int64_t> fifth;
    for (const auto& event : device.midi_events(0)) {
        if (event.message.is_note_on() && event.message.data1 == 40 + 12) {
            sixth.push_back(static_cast<std::int64_t>(event.frame - begins));
        }
        if (event.message.is_note_on() && event.message.data1 == 40 + 10) {
            fifth.push_back(static_cast<std::int64_t>(event.frame - begins));
        }
    }
    REQUIRE(sixth.size() >= 3);
    for (std::size_t n = 0; n < sixth.size(); ++n) {
        const auto round = static_cast<std::int64_t>(n) * length.at(7 * bar);
        CAPTURE(n);
        // Where the range starts again is between two samples.
        CHECK(std::abs(fifth[n] - round) <= static_cast<std::int64_t>(n));
        CHECK(std::abs(sixth[n] - round - length.at(6 * bar)) <= static_cast<std::int64_t>(n));
    }
}

TEST_CASE("Under a clock that is followed the tempo changes rest, the time signatures count",
          "[engine][TMP-7][TMP-8]")
{
    Song song;
    song.project.set_signature_changes({{}, {.tick = bar, .signature = seven_eight}});
    Engine engine;
    set_midi_inputs(engine, {{.name = "In", .sync = true}});
    engine.update(song.project);
    LoopbackDevice device(engine, {.sample_rate = static_cast<double>(rate),
                                   .max_block_frames = 512,
                                   .output_channels = 2,
                                   .midi_input_ports = 1});
    device.start();
    // At 125 BPM: 960 frames a clock.
    device.send_midi(0, 0, MidiMessage::start());
    for (std::uint64_t n = 0; n < 500; ++n) {
        device.send_midi(0, 960 * n, MidiMessage::clock());
    }
    device.step(300'000); // in the fourth bar, where the song has a ramp down from 140
    const TransportState state = engine.transport().state();
    CHECK(state.playing);
    CHECK(std::abs(state.tempo.bpm() - 125.0) < 0.05);
    CHECK(state.meter == Meter{.signature = seven_eight, .origin = bar, .bars_before = 1});
    device.stop();
}

TEST_CASE("A tempo that is set holds against the song until its release",
          "[engine][TMP-10][TMP-11]")
{
    Song song;
    const Scene scene = song.project.scenes().at(0);
    song.project.set_scene_tempo(0, bpm(150));
    song.project.set_scene_time_signature(0, TimeSignature{.numerator = 5, .denominator = 4});
    song.project.set_launch_quantization(LaunchQuantization::none());
    const std::string before = project_document(song.project);
    Engine engine;
    engine.update(song.project);
    OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                      .max_block_frames = 480,
                                      .output_channels = 2});
    Transport& transport = engine.transport();
    REQUIRE(transport.locate(4 * bar));
    REQUIRE(transport.play());
    (void)renderer.render(4'800);
    const TempoMap& map = song.project.tempo_map();
    const auto as_the_song = [&] {
        const TransportState state = transport.state();
        CHECK_FALSE(state.tempo_held);
        CHECK_FALSE(state.time_signature_held);
        CHECK(std::abs(state.tempo.bpm() - map.tempo_at(state.tick).bpm()) < 1.0);
        CHECK(state.meter == map.meter_at(state.tick));
    };
    as_the_song();

    SECTION("Typed")
    {
        transport.hold_tempo(bpm(200));
        const Tick from = transport.state().tick;
        (void)renderer.render(48'000);
        CHECK(transport.state().tempo_held);
        CHECK(transport.state().tempo == bpm(200));
        const Tick went = transport.state().tick - from;
        CHECK(std::abs(went - quarter * 200 / 60) <= 6);
        CHECK(transport.state().meter == map.meter_at(from)); // by itself
        transport.release_tempo();
    }
    SECTION("By a Scene")
    {
        const Tick set = transport.state().tick;
        REQUIRE(engine.launch_scene(scene.id));
        (void)renderer.render(48'000);
        CHECK(transport.state().tempo == bpm(150));
        CHECK(transport.state().tempo_held);
        CHECK(transport.state().time_signature_held);
        // Bars count from there, and from tick 0 once it goes back before that.
        CHECK(transport.state().meter.signature.numerator == 5);
        CHECK(std::abs(transport.state().meter.origin - set) <= 4);
        CHECK_FALSE(engine.take_scene_change().has_value()); // nothing for the document
        REQUIRE(transport.stop());
        (void)renderer.render(480);
        REQUIRE(transport.locate(bar));
        (void)renderer.render(480);
        CHECK(transport.state().meter
              == Meter{.signature = {.numerator = 5, .denominator = 4}});
        engine.release_all();
    }
    SECTION("Until the song has no changes")
    {
        transport.hold_tempo(bpm(200));
        (void)renderer.render(4'800);
        song.project.set_tempo_changes({{.tick = 0, .tempo = bpm(90)}});
        engine.update(song.project);
        transport.set_tempo(bpm(90));
        (void)renderer.render(4'800);
        CHECK_FALSE(transport.state().tempo_held);
        CHECK(transport.state().tempo == bpm(90));
        return;
    }
    (void)renderer.render(4'800);
    as_the_song();
    CHECK(project_document(song.project) == before);
}
