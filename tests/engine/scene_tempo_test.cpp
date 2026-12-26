// SPDX-License-Identifier: AGPL-3.0-or-later

// The tempo and the time signature that a Scene sets as its clips start (GRID-45 to 47),
// and the bars counted from there (TR-13).

#include "cv_patches.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/cv_lfo.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/transport.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using Catch::Approx;
using evenflow::test::Built;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;
using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;
constexpr TimeSignature three_four{.numerator = 3, .denominator = 4};
const Tempo slow = Tempo::from_bpm(90.0);
using Begun = std::vector<std::pair<std::uint64_t, int>>;

// A MIDI Track with a loop of four quarter notes in each of three Scenes, at 120 BPM: a
// quarter is 24 000 frames. The second Scene plays at 90 BPM, 32 000 frames, in 3/4.
struct Song {
    explicit Song(std::uint32_t block_frames = 64)
        : device(engine, {.sample_rate = 48000.0,
                          .max_block_frames = block_frames,
                          .input_channels = 0,
                          .output_channels = 2,
                          .midi_output_ports = 1,
                          .midi_input_ports = 1})
    {
        for (std::size_t scene = 0; scene < 3; ++scene) {
            (void)project.create_midi_clip(notes, scene);
            project.set_midi_clip_length(project.clip_at(notes, scene), bar);
            project.set_midi_clip_loop(project.clip_at(notes, scene), true);
            for (int n = 0; n < 4; ++n) {
                project.add_midi_note(project.clip_at(notes, scene),
                    {.pitch = static_cast<std::uint8_t>(40 + 20 * static_cast<int>(scene) + n),
                     .start = n * quarter,
                     .length = quarter / 2,
                     .velocity = 100});
            }
        }
        project.set_track_midi_output(notes, MidiOutputTarget{.port = "Synth", .channel = 1});
        project.set_scene_tempo(1, slow);
        project.set_scene_time_signature(1, three_four);
        set_midi_outputs(engine, {{.name = "Synth", .sync = true}});
        engine.update(project);
    }
    ~Song() { device.stop(); }
    Song(const Song&) = delete;
    Song& operator=(const Song&) = delete;

    void launch(std::size_t scene) { REQUIRE(engine.launch_scene(project.scenes()[scene].id)); }
    // Frame and pitch of each note that began.
    [[nodiscard]] Begun begun() const
    {
        Begun found;
        for (const auto& event : device.midi_events(0)) {
            if (event.message.is_note_on()) {
                found.emplace_back(event.frame, event.message.data1);
            }
        }
        return found;
    }
    // The frames of the clocks sent from `from` on.
    [[nodiscard]] std::vector<std::uint64_t> clocks(std::uint64_t from) const
    {
        std::vector<std::uint64_t> frames;
        for (const auto& event : device.midi_events(0)) {
            if (event.message == MidiMessage::clock() && event.frame >= from) {
                frames.push_back(event.frame);
            }
        }
        return frames;
    }
    [[nodiscard]] TransportState state() { return engine.transport().state(); }

    TempFolder folder;
    Project project{folder.path(), 3};
    TrackId notes = project.add_midi_track("Notes");
    Engine engine;
    LoopbackDevice device;
};

} // namespace

TEST_CASE("Bars are counted from the last change of the time signature", "[engine][TR-13]")
{
    // In the third beat of the second bar: the third bar starts there.
    const Meter meter = Meter{}.changed(three_four, bar + 2 * quarter + 5);
    CHECK(meter.bars_before == 2);
    CHECK(bar_beat_tick(meter.origin, meter) == BarBeatTick{.bar = 3, .beat = 1, .tick = 0});
    CHECK(bar_beat_tick(meter.origin + 4 * quarter + 7, meter)
          == BarBeatTick{.bar = 4, .beat = 2, .tick = 7});
    // On a bar line none is cut short.
    CHECK(Meter{}.changed(three_four, 2 * bar).bars_before == 2);

    const LaunchQuantization whole_bar{};
    CHECK(next_launch_boundary(meter.origin, whole_bar, meter) == meter.origin);
    CHECK(next_launch_boundary(meter.origin + 1, whole_bar, meter) == meter.origin + 3 * quarter);
}

TEST_CASE("A time signature typed while the transport runs starts a bar, and one typed before not",
          "[engine][TR-13][TR-5]")
{
    Transport transport;
    transport.prepare(48'000);
    transport.set_time_signature(three_four);
    CHECK(transport.process(64).meter() == Meter{.signature = three_four});
    REQUIRE(transport.play());
    (void)transport.process(30'000);
    transport.set_time_signature({});
    const TransportBlock block = transport.process(1'000);
    CHECK(block.meter() == Meter{.signature = {}, .origin = block.first_tick(), .bars_before = 1});
    CHECK(transport.state().meter == block.meter());
    // The same again changes nothing.
    transport.set_time_signature({});
    CHECK(transport.process(1'000).meter() == block.meter());

    // Stopped where it is, it is still so; back at the start, only the signature is left.
    REQUIRE(transport.stop());
    CHECK(transport.process(64).meter() == block.meter());
    REQUIRE(transport.stop());
    CHECK(transport.process(64).meter() == Meter{});
}

TEST_CASE("A Scene's tempo and time signature come on the sample its clips start on",
          "[engine][GRID-45][TR-13][RT-1]")
{
    // The bar line is at the edge of a block, or inside one.
    Song song(GENERATE(64U, 77U, 1'000U, 4'096U));
    song.launch(0);
    song.device.step(30'000);
    song.launch(1);
    song.device.step(170'000);
    song.launch(2);
    song.device.step(150'000);

    // The third Scene, without either, waits for a bar of three beats, and leaves both.
    CHECK(song.begun()
          == Begun{{0, 40}, {24'000, 41}, {48'000, 42}, {72'000, 43},
                   {96'000, 60}, {128'000, 61}, {160'000, 62}, {192'000, 63}, {224'000, 60},
                   {256'000, 61}, {288'000, 80}, {320'000, 81}});
    const std::vector<std::uint64_t> clocks = song.clocks(94'000);
    REQUIRE(clocks.size() > 5);
    CHECK(clocks[0] == 94'000);
    CHECK(clocks[1] == 95'000);
    CHECK(clocks[2] == 96'000);
    CHECK(clocks[3] == 97'334);
    CHECK(clocks[4] == 98'667);
    CHECK(clocks[5] == 100'000);
    CHECK(song.state().tempo == slow);
    CHECK(song.state().meter
          == Meter{.signature = three_four, .origin = bar, .bars_before = 1});

    // The Project is told, once.
    const std::optional<SceneChange> change = song.engine.take_scene_change();
    REQUIRE(change.has_value());
    CHECK(change->tempo == slow);
    CHECK(change->time_signature == three_four);
    CHECK_FALSE(song.engine.take_scene_change().has_value());
    // With them it is as it was, and an edit starts no bar.
    song.project.set_tempo(slow);
    song.project.set_time_signature(three_four);
    song.project.rename_scene(0, "First");
    song.engine.update(song.project);
    song.device.step(5'000);
    CHECK(song.state().meter.origin == bar);
}

TEST_CASE("An edit before the Project has a Scene's time signature does not bring the old one back",
          "[engine][GRID-46]")
{
    Song song;
    song.launch(1);
    song.device.step(10'000);
    song.engine.update(song.project); // in 4/4
    song.device.step(10'000);
    CHECK(song.state().meter == Meter{.signature = three_four});
    CHECK(song.state().tempo == slow);
    // The user can go back to it.
    REQUIRE(song.engine.take_scene_change().has_value());
    song.engine.update(song.project);
    song.device.step(64);
    CHECK(song.state().meter.signature == TimeSignature{});
    CHECK(song.state().tempo == song.project.tempo());
}

TEST_CASE("A Scene launched without quantization, or while stopped, changes the tempo at once",
          "[engine][GRID-45]")
{
    Song song(77);
    song.project.set_launch_quantization(LaunchQuantization::none());
    song.engine.update(song.project);
    song.launch(1); // the transport starts with it
    song.device.step(77 * 1'000);
    CHECK(song.begun() == Begun{{0, 60}, {32'000, 61}, {64'000, 62}});
    CHECK(song.state().meter == Meter{.signature = three_four});

    song.engine.transport().set_tempo(Tempo::from_bpm(120.0));
    song.device.step(77);
    song.launch(1);
    song.device.step(77 * 500);
    const Begun begun = song.begun();
    REQUIRE(begun.size() == 5);
    CHECK(begun[3] == std::pair<std::uint64_t, int>{77'077, 60});
    // Its clip counts from the first tick of the block, which began a part of a sample before.
    CHECK(begun[4] == std::pair<std::uint64_t, int>{77'077 + 31'999, 61});
}

TEST_CASE("A Scene that does not start changes neither the tempo nor the time signature",
          "[engine][GRID-45][GRID-41]")
{
    Song song;
    song.launch(0);
    song.device.step(30'000);
    song.launch(1);
    song.device.step(1'000);
    SECTION("cancelled")
    {
        REQUIRE(song.engine.cancel_scene_launch(song.project.scenes()[1].id));
    }
    SECTION("everything is cancelled")
    {
        REQUIRE(song.engine.cancel_launches());
    }
    SECTION("everything is stopped")
    {
        REQUIRE(song.engine.stop_all());
    }
    SECTION("another Scene is launched instead")
    {
        song.launch(2);
    }
    SECTION("the transport stops")
    {
        REQUIRE(song.engine.transport().stop());
        song.device.step(64);
        REQUIRE(song.engine.transport().play());
    }
    SECTION("it is removed")
    {
        song.project.remove_scene(1);
        song.engine.update(song.project);
    }
    song.device.step(100'000);
    CHECK(song.state().tempo == Tempo{});
    CHECK(song.state().meter == Meter{});
    CHECK_FALSE(song.engine.take_scene_change().has_value());
}

TEST_CASE("While a MIDI clock is followed a Scene's tempo is ignored",
          "[engine][midi][GRID-47][SYNC-10]")
{
    Song song;
    set_midi_inputs(song.engine, {{.name = "In", .sync = true}});
    // At 125 BPM: 960 frames a clock.
    song.device.send_midi(0, 0, MidiMessage::start());
    for (std::uint64_t n = 0; n < 200; ++n) {
        song.device.send_midi(0, 960 * n, MidiMessage::clock());
    }
    song.device.step(40'000);
    song.launch(1);
    song.device.step(130'000);
    CHECK(song.state().tempo.bpm() == Approx(125.0).margin(0.05));
    // Its time signature counts, from the bar line its clips start on.
    CHECK(song.state().meter
          == Meter{.signature = three_four, .origin = bar, .bars_before = 1});
    const std::optional<SceneChange> change = song.engine.take_scene_change();
    REQUIRE(change.has_value());
    CHECK_FALSE(change->tempo.has_value());
    CHECK(change->time_signature == three_four);
    // Nothing of the clock went missing where the block was split: a quarter is 23 040
    // frames, and the clip starts after four.
    CHECK(song.begun().size() == 4);
}

TEST_CASE("What a Scene's tempo changes sounds the same wherever the blocks end",
          "[engine][GRID-45][TR-13][RT-1]")
{
    // A stretched clip, an LFO of a bar on its track's volume, the metronome and the CV
    // clock, all of which go by the transport.
    const auto render = [](std::uint32_t block_frames) {
        TempFolder folder;
        Project project(folder.path(), 2);
        const TrackId track = project.add_audio_track("Audio");
        std::vector<float> sound(96'000);
        for (std::size_t n = 0; n < sound.size(); ++n) {
            sound[n] = 0.4f * static_cast<float>(std::sin(0.01 * static_cast<double>(n)));
        }
        const auto file = folder.write("sound.wav", float_wav_file(48'000, {sound}));
        for (std::size_t scene = 0; scene < 2; ++scene) {
            (void)project.import_audio_clip(track, scene, file);
            project.set_clip_stretch(project.clip_at(track, scene), true);
            project.set_clip_stretch_mode(project.clip_at(track, scene), StretchMode::repitch);
            project.set_clip_source_tempo(project.clip_at(track, scene), Tempo::from_bpm(120.0));
        }
        project.set_scene_tempo(1, slow);
        project.set_scene_time_signature(1, three_four);
        (void)project.add_device(track, ClockDevice{.output = "Clock"});
        Engine engine;
        set_cv_outputs(engine, {{"Clock", 2, 10.0}});
        engine.metronome().set_enabled(true);
        engine.update(project);
        OfflineRenderer renderer(engine, {.sample_rate = 48'000.0,
                                          .max_block_frames = block_frames,
                                          .output_channels = 3});
        REQUIRE(engine.launch_scene(project.scenes()[0].id));
        RenderedChannels all = renderer.render(48'000);
        REQUIRE(engine.launch_scene(project.scenes()[1].id));
        const RenderedChannels rest = renderer.render(150'000);
        for (std::size_t c = 0; c < all.size(); ++c) {
            all[c].insert(all[c].end(), rest[c].begin(), rest[c].end());
        }
        return all;
    };
    const RenderedChannels edge = render(64); // the bar line, 96 000, is where a block ends
    const RenderedChannels inside = render(1'000 + 23);
    REQUIRE(edge.size() == 3);
    for (std::size_t c = 0; c < edge.size(); ++c) {
        double furthest = 0.0;
        for (std::size_t n = 0; n < edge[c].size(); ++n) {
            furthest = std::max(furthest, std::abs(static_cast<double>(edge[c][n])
                                                   - static_cast<double>(inside[c][n])));
        }
        CAPTURE(c);
        CHECK(furthest < 1.0e-5);
    }
    // The CV clock's pulses change over on the bar line.
    std::vector<std::size_t> rises;
    for (std::size_t n = 95'000; n < 101'000; ++n) {
        if (inside[2][n] > 0.0f && inside[2][n - 1] == 0.0f) {
            rises.push_back(n);
        }
    }
    const int per_quarter = ClockDevice{}.pulses_per_quarter;
    REQUIRE_FALSE(rises.empty());
    CHECK(std::ranges::find(rises, 96'000U) != rises.end());
    const auto next = static_cast<std::size_t>(std::ceil(32'000.0 / per_quarter));
    if (96'000 + next < 101'000) {
        CHECK(std::ranges::find(rises, 96'000 + next) != rises.end());
    }
}

TEST_CASE("A cycle of bars starts with the bar that a time signature starts", "[engine][TR-13][LFO-3]")
{
    Lfo lfo{.waveform = LfoWaveform::ramp_up, .synced = true};
    lfo.cycle = {.bars = 1};
    const auto first_output = [&lfo](Tick tick, Tick first_bar, const TimeSignature& signature) {
        Built built;
        built.add<CvLfo>(cv_inputs_of(lfo), 1U, cv_bipolar, false);
        const auto graph = built.graph(64);
        graph->run(64, 0, {.seconds_per_frame = 1.0 / 48'000.0,
                            .ticks_per_frame = 3.5,
                            .tick = tick,
                            .playing = true,
                            .starts = true,
                            .ticks_per_bar = signature.ticks_per_bar(),
                            .first_bar = first_bar});
        return graph->at(0, 0, 0);
    };
    const double start = first_output(0, 0, {});
    const double third = first_output(quarter, 0, three_four);
    CHECK(first_output(5 * quarter + 11, 5 * quarter + 11, three_four)
          == Approx(start).margin(1.0e-6));
    CHECK(first_output(9 * quarter + 11, 5 * quarter + 11, three_four)
          == Approx(third).margin(1.0e-6));
    // One of a note goes on as it was.
    lfo.cycle = {.bars = 0, .note = 4};
    CHECK(first_output(5 * quarter, 5 * quarter - 1'000, three_four)
          == Approx(first_output(0, 0, {})).margin(1.0e-6));
}
