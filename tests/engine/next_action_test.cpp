// SPDX-License-Identifier: AGPL-3.0-or-later

// What plays after a clip by itself (NEXT-1 to NEXT-9, NEXT-14).

#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr Tick beat = ticks_per_quarter_note;
constexpr Tick bar = 4 * beat;
constexpr std::uint64_t beat_frames = 24'000; // at 120 BPM

// Frame and pitch of each note that began.
using Begun = std::vector<std::pair<std::uint64_t, int>>;

NextAction next_to(NextChoice what)
{
    return {.on = true, .a = {.what = what}};
}

// A track of clips a beat long that loop, each with one note at its start: 60 for the clip in
// the first Scene, 61 in the second and so on.
struct Song {
    explicit Song(std::vector<std::size_t> filled = {0, 1, 2}, std::size_t scenes = 6)
        : project(folder.path(), scenes), track(project.add_midi_track("Notes"))
    {
        project.set_launch_quantization(LaunchQuantization::none());
        project.set_track_midi_output(track, MidiOutputTarget{.port = "Synth", .channel = 1});
        for (const std::size_t scene : filled) {
            add_clip(scene, beat);
        }
        engine.set_midi_outputs({{"Synth"}});
    }
    ~Song() { device.stop(); }
    Song(const Song&) = delete;
    Song& operator=(const Song&) = delete;

    void add_clip(std::size_t scene, Tick length)
    {
        project.create_midi_clip(track, scene);
        project.set_midi_clip_length(track, scene, length);
        project.add_midi_note(track, scene,
                              {.pitch = static_cast<std::uint8_t>(60 + scene),
                               .start = 0,
                               .length = std::min(beat / 4, length / 2),
                               .velocity = 100});
    }
    [[nodiscard]] ClipId clip(std::size_t scene) const
    {
        return project.track(track).slots[scene].midi_clip->id;
    }
    void set(std::size_t scene, const NextAction& action)
    {
        project.set_midi_clip_next_action(track, scene, action);
    }
    void launch(std::size_t scene)
    {
        engine.update(project);
        REQUIRE(engine.launch_clip(track, clip(scene)));
    }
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
    // The pitches alone of what played in `beats` beats and a bit.
    std::vector<int> play(std::size_t beats)
    {
        device.step(beats * beat_frames - 6'400);
        std::vector<int> pitches;
        for (const auto& note : begun()) {
            pitches.push_back(note.second);
        }
        return pitches;
    }

    TempFolder folder;
    Project project;
    TrackId track;
    Engine engine;
    LoopbackDevice device{engine, {.sample_rate = 48000.0,
                                   .max_block_frames = 64,
                                   .input_channels = 0,
                                   .output_channels = 2,
                                   .midi_output_ports = 1}};
};

} // namespace

TEST_CASE("Each choice at each end of a run leads where it should", "[engine][NEXT-3][NEXT-4]")
{
    struct Case {
        NextChoice what;
        std::size_t from;
        int then; // 0: silence
    };
    // The run is Scenes 1 to 3, between empty Slots.
    const auto [what, from, then] = GENERATE(
        Case{NextChoice::play_on, 1, 61}, Case{NextChoice::stop, 1, 0},
        Case{NextChoice::again, 1, 61}, Case{NextChoice::previous, 1, 63},
        Case{NextChoice::previous, 2, 61}, Case{NextChoice::next, 2, 63},
        Case{NextChoice::next, 3, 61}, Case{NextChoice::first, 3, 61},
        Case{NextChoice::first, 1, 61}, Case{NextChoice::last, 1, 63},
        Case{NextChoice::last, 3, 63});
    CAPTURE(static_cast<int>(what), from);
    Song song({1, 2, 3, 5});
    song.set(from, next_to(what));
    song.launch(from);
    const auto played = song.play(2);
    REQUIRE_FALSE(played.empty());
    CHECK(played[0] == 60 + static_cast<int>(from));
    if (then == 0) {
        CHECK(played.size() == 1);
        CHECK_FALSE(song.engine.playback(song.track).clip.has_value());
    } else {
        REQUIRE(played.size() == 2);
        CHECK(played[1] == then);
    }
}

TEST_CASE("In a run of one, and with no other that is active, a choice means Again",
          "[engine][NEXT-4]")
{
    const NextChoice what = GENERATE(NextChoice::previous, NextChoice::next, NextChoice::first,
                                     NextChoice::last, NextChoice::any, NextChoice::other);
    CAPTURE(static_cast<int>(what));
    Song alone({0, 2, 4});
    alone.set(2, next_to(what));
    alone.launch(2);
    CHECK(alone.play(3) == std::vector{62, 62, 62});

    Song passed({0, 1, 2});
    passed.project.set_midi_clip_active(passed.track, 0, false);
    passed.project.set_midi_clip_active(passed.track, 2, false);
    passed.set(1, next_to(what));
    passed.launch(1);
    CHECK(passed.play(3) == std::vector{61, 61, 61});
}

TEST_CASE("Clips that are not active are passed over", "[engine][NEXT-4]")
{
    Song song({0, 1, 2});
    song.project.set_midi_clip_active(song.track, 1, false);
    song.set(0, next_to(NextChoice::next));
    song.set(2, next_to(NextChoice::previous));
    song.launch(0);
    CHECK(song.play(4) == std::vector{60, 62, 60, 62});
}

TEST_CASE("Jump goes to a Scene, whatever is between", "[engine][NEXT-3]")
{
    Song song({0, 4});
    const auto jump_to = [&](std::size_t scene) {
        song.set(0, {.on = true,
                     .a = {.what = NextChoice::jump, .scene = song.project.scenes()[scene].id}});
        song.launch(0);
        return song.play(2);
    };
    SECTION("With a clip") { CHECK(jump_to(4) == std::vector{60, 64}); }
    SECTION("An empty Slot with its stop mark stops the track")
    {
        CHECK(jump_to(2) == std::vector{60});
        CHECK_FALSE(song.engine.playback(song.track).clip.has_value());
    }
    SECTION("And without lets it play on")
    {
        song.project.set_stop_mark(song.track, 2, false);
        CHECK(jump_to(2) == std::vector{60, 60});
        CHECK(song.engine.playback(song.track).clip == song.clip(0));
    }
}

TEST_CASE("The next clip follows on the sample, at odd lengths and after several passes",
          "[engine][NEXT-5][NEXT-6]")
{
    Song song({});
    song.add_clip(0, 25'913); // 7 712.2 frames
    song.add_clip(1, 16'321); // 4 857.4
    song.set(0, {.on = true, .a = {.what = NextChoice::next}, .times = 3});
    song.set(1, next_to(NextChoice::next));
    song.launch(0);
    song.device.step(60'032);
    const auto frame = [](Tick tick) {
        return static_cast<std::uint64_t>((tick * 24'000 + beat - 1) / beat);
    };
    Begun wanted;
    Tick at = 0;
    while (frame(at) < 60'032) {
        for (int pass = 0; pass < 3; ++pass, at += 25'913) {
            wanted.emplace_back(frame(at), 60);
        }
        wanted.emplace_back(frame(at), 61);
        at += 16'321;
    }
    std::erase_if(wanted, [](const auto& note) { return note.first >= 60'032; });
    CHECK(song.begun() == wanted);
}

TEST_CASE("A fixed time counts from the launch, and does not wait for a boundary",
          "[engine][NEXT-5][NEXT-6]")
{
    Song song({0, 1});
    song.project.set_launch_quantization({.grid = QuantizationGrid::one_bar});
    song.set(0, {.on = true, .a = {.what = NextChoice::next}, .fixed = true, .length = beat / 2});
    song.set(1, {.on = true, .a = {.what = NextChoice::next}, .fixed = true}); // a bar
    song.launch(0);
    song.device.step(5 * beat_frames);
    CHECK(song.begun()
          == Begun{{0, 60}, {12'000, 61}, {36'000, 61}, {60'000, 61}, {84'000, 61}, {108'000, 60}});
}

TEST_CASE("A clip without a loop hands over as it ends, or later by a fixed time",
          "[engine][NEXT-5][NEXT-6]")
{
    Song song({0, 1});
    song.project.set_midi_clip_loop(song.track, 0, false);
    song.project.set_midi_clip_loop(song.track, 1, false);
    song.set(0, next_to(NextChoice::next));
    song.set(1, {.on = true, .a = {.what = NextChoice::next}, .fixed = true, .length = 2 * beat});
    song.launch(0);
    song.device.step(4 * beat_frames);
    CHECK(song.begun() == Begun{{0, 60}, {24'000, 61}, {72'000, 60}});
}

TEST_CASE("The chance holds over many draws, and comes out the same from the start",
          "[engine][NEXT-2][NEXT-14]")
{
    const auto play = [] {
        Song song({});
        song.add_clip(0, beat / 8);
        song.add_clip(1, beat / 8);
        song.project.set_tempo(Tempo::from_bpm(960.0));
        song.engine.transport().set_tempo(Tempo::from_bpm(960.0));
        for (const std::size_t scene : {0U, 1U}) {
            song.set(scene, {.on = true,
                             .a = {.what = NextChoice::first},
                             .b = {.what = NextChoice::last},
                             .chance = 30});
        }
        song.launch(0);
        song.device.step(1'000 * 375);
        std::vector<int> pitches;
        for (const auto& note : song.begun()) {
            pitches.push_back(note.second);
        }
        return pitches;
    };
    const auto once = play();
    REQUIRE(once.size() >= 990);
    const auto first = std::ranges::count(once, 60);
    const double share = static_cast<double>(first) / static_cast<double>(once.size());
    CHECK(share > 0.25);
    CHECK(share < 0.35);
    CHECK(play() == once);
}

TEST_CASE("Any takes every clip of the run, and Other every one but this", "[engine][NEXT-3]")
{
    const bool any = GENERATE(true, false);
    Song song({0, 1, 2, 4});
    for (const std::size_t scene : {0U, 1U, 2U}) {
        song.set(scene, next_to(any ? NextChoice::any : NextChoice::other));
    }
    song.launch(0);
    const auto played = song.play(120);
    REQUIRE(played.size() == 120);
    std::size_t again = 0;
    for (std::size_t n = 1; n < played.size(); ++n) {
        again += played[n] == played[n - 1] ? 1U : 0U;
    }
    for (const int pitch : {60, 61, 62}) {
        CHECK(std::ranges::count(played, pitch) > 24);
    }
    CHECK(std::ranges::count(played, 64) == 0);
    if (any) {
        CHECK(again > 20);
    } else {
        CHECK(again == 0);
    }
}

TEST_CASE("A launch by hand waits on through a Next Action, and drops that of what it replaces",
          "[engine][NEXT-8]")
{
    Song song({0, 1, 3});
    song.project.set_launch_quantization({.grid = QuantizationGrid::one_bar});
    song.set(0, next_to(NextChoice::next));
    song.set(1, next_to(NextChoice::next));
    song.launch(0);
    song.device.step(6'400);
    REQUIRE(song.engine.launch_clip(song.track, song.clip(3)));
    song.device.step(beat_frames);
    CHECK(song.engine.playback(song.track).clip == song.clip(1));
    CHECK(song.engine.playback(song.track).pending == song.clip(3));
    song.device.step(5 * beat_frames);
    CHECK(song.begun()
          == Begun{{0, 60}, {24'000, 61}, {48'000, 60}, {72'000, 61}, {96'000, 63},
                   {120'000, 63}, {144'000, 63}});

    // And a stop.
    song.set(3, {.on = true, .a = {.what = NextChoice::first}, .fixed = true, .length = 2 * bar});
    song.engine.update(song.project);
    REQUIRE(song.engine.stop_track(song.track));
    song.device.step(12 * beat_frames);
    CHECK_FALSE(song.engine.playback(song.track).clip.has_value());
    CHECK_FALSE(song.engine.playback(song.track).next_left.has_value());
}

TEST_CASE("The clip to come is pending for the last bar, and the time left is told",
          "[engine][NEXT-7][UI-35]")
{
    Song song({});
    song.add_clip(0, 2 * bar);
    song.add_clip(1, bar);
    song.set(0, next_to(NextChoice::next));
    song.launch(0);
    song.device.step(2 * beat_frames);
    CHECK_FALSE(song.engine.playback(song.track).pending.has_value());
    // Counted from the tick after the last sample's, which is up to a sample early.
    const auto left = [&] {
        return song.engine.playback(song.track).next_left.value_or(0) / 10 * 10;
    };
    CHECK(left() == 6 * beat);
    song.device.step(3 * beat_frames);
    CHECK(song.engine.playback(song.track).pending == song.clip(1));
    CHECK(left() == 3 * beat);

    // Changed meanwhile, and switched off.
    song.set(0, next_to(NextChoice::stop));
    song.engine.update(song.project);
    song.device.step(64);
    CHECK_FALSE(song.engine.playback(song.track).pending.has_value());
    CHECK(song.engine.playback(song.track).next_left.has_value());
    song.set(0, {});
    song.engine.update(song.project);
    song.device.step(64);
    CHECK_FALSE(song.engine.playback(song.track).next_left.has_value());
}

TEST_CASE("Turned off for the Project, clips play as if they had no Next Action",
          "[engine][NEXT-1][NEXT-9]")
{
    Song song({0, 1});
    song.set(0, next_to(NextChoice::next));
    song.project.set_next_actions(false);
    song.launch(0);
    CHECK(song.play(3) == std::vector{60, 60, 60});
    song.project.set_next_actions(true);
    song.engine.update(song.project);
    CHECK(song.play(2).back() == 61);

    // And one that is off by itself.
    Song off({0, 1});
    off.set(0, {.on = false, .a = {.what = NextChoice::next}});
    off.launch(0);
    CHECK(off.play(3) == std::vector{60, 60, 60});
}

TEST_CASE("Play on begins the time and the chance again", "[engine][NEXT-3]")
{
    Song song({0, 1});
    // One of four goes on to the next.
    song.set(0, {.on = true, .a = {.what = NextChoice::next}, .chance = 25});
    song.launch(0);
    const auto played = song.play(60);
    CHECK(std::ranges::count(played, 61) > 0);
    CHECK(played[0] == 60);
}

TEST_CASE("Audio hands over without a gap, stretched or not", "[engine][NEXT-6]")
{
    const bool stretched = GENERATE(false, true);
    CAPTURE(stretched);
    TempFolder folder;
    Project project{folder.path(), 2};
    project.set_launch_quantization(LaunchQuantization::none());
    const TrackId track = evenflow::test::add_unity_track(project, "Audio");
    const std::size_t length = stretched ? 96'000 : 33'333; // a bar, or whatever
    for (const std::size_t scene : {0U, 1U}) {
        const std::vector<float> level(length, scene == 0 ? 0.25f : 0.5f);
        project.import_audio_clip(
            track, scene,
            folder.write(scene == 0 ? "a.wav" : "b.wav", float_wav_file(48000, {level})));
        project.set_clip_stretch(track, scene, stretched);
        project.set_clip_loop(track, scene, false);
        project.set_clip_next_action(track, scene, next_to(NextChoice::next));
    }
    Engine engine;
    engine.update(project);
    OfflineRenderer renderer(engine,
                             {.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2});
    REQUIRE(engine.launch_clip(track, project.track(track).slots[0].clip->id));
    const auto heard = renderer.render(4 * length)[0];
    std::size_t silent = 0;
    for (const float sample : heard) {
        silent += sample < 0.2f ? 1U : 0U;
    }
    CHECK(silent <= (stretched ? 4U : 0U));
    CHECK(heard[length / 2] == 0.25f);
    CHECK(heard[length + 2'000] == 0.5f);
    CHECK(heard[2 * length + 2'000] == 0.25f);
    if (!stretched) {
        CHECK(heard[length - 1] == 0.25f);
        CHECK(heard[length] == 0.5f);
    }
}

TEST_CASE("A Next Action's numbers are held to their ranges", "[engine][NEXT-2][NEXT-5]")
{
    Song song({0});
    CHECK_THROWS_AS(song.set(0, {.chance = 101}), std::invalid_argument);
    CHECK_THROWS_AS(song.set(0, {.chance = -1}), std::invalid_argument);
    CHECK_THROWS_AS(song.set(0, {.times = 0}), std::invalid_argument);
    CHECK_THROWS_AS(song.set(0, {.length = 0}), std::invalid_argument);
    CHECK_THROWS_AS(song.project.set_midi_clip_next_action(song.track, 1, {}),
                    std::invalid_argument);
    CHECK(song.project.track(song.track).slots[0].midi_clip->next_action == NextAction{});
}
