// SPDX-License-Identifier: AGPL-3.0-or-later

// Legato (GRID-36, GRID-37): a clip that takes over the time of the clip it replaces.

#include "stretch_rig.hpp"
#include "unity_level.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using evenflow::test::set_midi_outputs;

namespace {

namespace rigs = evenflow::test::stretch_rig;

// The rig's track with two loops of the same sound, so that one that has taken over from
// the other in step cannot be told from it.
struct Loops : rigs::Rig {
    Loops(bool high_quality, double bpm)
    {
        transport.set_tempo(Tempo::from_bpm(bpm));
        if (!high_quality) {
            stretchers = nullptr;
        }
        clips = {clip(1, 217.0), clip(2, 217.0)};
        clips[1].legato = true;
    }
    [[nodiscard]] double progress() const { return player.progress({.grid = clips}); }
};

double furthest_apart(const std::vector<float>& a, const std::vector<float>& b, std::size_t from)
{
    REQUIRE(a.size() == b.size());
    double furthest = 0.0;
    for (std::size_t n = from; n < a.size(); ++n) {
        furthest = std::max(furthest, std::abs(static_cast<double>(a[n]) - static_cast<double>(b[n])));
    }
    return furthest;
}

// Tracks of clips that play as their files are, or of notes, without quantization.
struct Song {
    explicit Song()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        set_midi_outputs(engine, {{"Synth"}});
    }
    ~Song() { device.stop(); }
    Song(const Song&) = delete;
    Song& operator=(const Song&) = delete;

    // The clip's notes on every quarter of it, each a key above the last.
    ClipId add_notes(std::size_t scene, int lowest, Tick length, bool loop)
    {
        const ClipId id = project.create_midi_clip(notes, scene).id;
        project.set_midi_clip_length(project.clip_at(notes, scene), length);
        project.set_midi_clip_loop(project.clip_at(notes, scene), loop);
        for (Tick at = 0; at < length; at += ticks_per_quarter_note) {
            project.add_midi_note(project.clip_at(notes, scene),
                {.pitch = static_cast<std::uint8_t>(lowest + at / ticks_per_quarter_note),
                 .start = at,
                 .length = ticks_per_quarter_note / 2,
                 .velocity = 100});
        }
        return id;
    }
    // Frame and pitch of each note that began.
    [[nodiscard]] std::vector<std::pair<std::uint64_t, int>> begun() const
    {
        std::vector<std::pair<std::uint64_t, int>> found;
        for (const auto& event : device.midi_events(0)) {
            if (event.message.is_note_on()) {
                found.emplace_back(event.frame, event.message.data1);
            }
        }
        return found;
    }

    TempFolder folder;
    Project project{folder.path(), 3};
    TrackId notes = [this] {
        const TrackId track = project.add_midi_track("Notes");
        project.set_track_midi_output(track, MidiOutputTarget{.port = "Synth", .channel = 1});
        return track;
    }();
    Engine engine;
    LoopbackDevice device{engine, {.sample_rate = 48000.0,
                                   .max_block_frames = 64,
                                   .input_channels = 0,
                                   .output_channels = 2,
                                   .midi_output_ports = 1}};
};

constexpr Tick bar = 4 * ticks_per_quarter_note;
using Begun = std::vector<std::pair<std::uint64_t, int>>;

} // namespace

TEST_CASE("Stretched loops swapped with Legato at any moment stay in phase",
          "[engine][GRID-36][RT-1]")
{
    // At its own speed Smooth plays the file itself; Tape is exact at any.
    const bool high_quality = GENERATE(true, false);
    const double bpm = high_quality ? 120.0 : GENERATE(120.0, 100.0, 133.37);
    CAPTURE(high_quality, bpm);
    Loops whole(high_quality, bpm);
    whole.play(2'500, [&](Tick now) { whole.player.launch(whole.clips[0], now, LaunchQuantization::none()); });

    Loops swapped(high_quality, bpm);
    swapped.play(301, [&](Tick now) { swapped.player.launch(swapped.clips[0], now, LaunchQuantization::none()); });
    // At once, in the first pass and in the second.
    swapped.play(802, [&](Tick now) { swapped.player.launch(swapped.clips[1], now, LaunchQuantization::none()); });
    REQUIRE(swapped.player.playing() == ClipId{2});
    CHECK(std::abs(swapped.progress() - std::fmod(1'103.0 * 128.0 * bpm / 120.0 / 96'000.0, 1.0))
          < 1.0e-6);
    std::swap(swapped.clips[0].legato, swapped.clips[1].legato);
    swapped.play(397, [&](Tick now) { swapped.player.launch(swapped.clips[0], now, LaunchQuantization::none()); });
    swapped.clips[1].legato = true;
    // And on a boundary, inside a block.
    swapped.play(1'000, [&](Tick now) {
        swapped.player.launch(swapped.clips[1], now,
                               {.grid = QuantizationGrid::eighth_note, .triplet = true});
    });
    REQUIRE(swapped.player.playing() == ClipId{2});

    for (const std::size_t block : {301U, 1'103U, 1'500U}) {
        // While one fades into the other their gains add up to 1.
        const std::size_t from = block * rigs::block_frames;
        const std::vector<float> a(whole.heard.begin(), whole.heard.begin() + static_cast<std::ptrdiff_t>(from + 9'000));
        const std::vector<float> b(swapped.heard.begin(), swapped.heard.begin() + static_cast<std::ptrdiff_t>(from + 9'000));
        CHECK(furthest_apart(a, b, from) < 0.005);
    }
    CHECK(furthest_apart(whole.heard, swapped.heard, 2'000 * rigs::block_frames) < 1.0e-4);
}

TEST_CASE("A Legato launch that waits is got ready at the place it will start from",
          "[engine][GRID-36][PERF-1]")
{
    Loops rig(true, 100.0);
    rig.play(2 * rigs::slow_bar_blocks, [&](Tick now) { rig.player.launch(rig.clips[0], now, LaunchQuantization::none()); });
    const std::size_t before = rig.pushed.size();
    // Two and a half beats on, so in the middle of the loop.
    rig.play(200);
    rig.play(600, [&](Tick now) { rig.player.launch(rig.clips[1], now, {.grid = QuantizationGrid::eighth_note}); });
    REQUIRE(rig.player.playing() == ClipId{2});
    CHECK(rig.most_pushed(before) <= 4);
    const double played = static_cast<double>(rig.heard.size()) / rigs::slow_bar_frames;
    CHECK(std::abs(rig.progress() - (played - std::floor(played))) < 1.0e-4);
}

TEST_CASE("Note loops swapped with Legato stay in phase, on the launch's own boundary",
          "[engine][GRID-36][GRID-37]")
{
    Song song;
    const ClipId first = song.add_notes(0, 40, bar, true);
    const ClipId second = song.add_notes(1, 60, bar, true);
    const ClipId third = song.add_notes(2, 80, 2 * bar, true);
    song.project.set_clip_legato(song.project.clip_at(song.notes, 1), true);
    song.project.set_clip_legato(song.project.clip_at(song.notes, 2), true);
    song.project.set_clip_launch_quantization(song.project.clip_at(song.notes, 2),
        LaunchQuantization{.grid = QuantizationGrid::quarter_note});
    song.engine.update(song.project);
    REQUIRE(song.engine.launch_clip(song.notes, first));
    song.device.step(30'016); // past the second beat
    REQUIRE(song.engine.launch_clip(song.notes, second));
    song.device.step(100'032 - 30'016); // into the second bar
    REQUIRE(song.engine.launch_clip(song.notes, third));
    song.device.step(170'000 - 100'032);

    // The third is two bars long: it starts from its sixth beat, where the first would be
    // had it been as long, and not from the first beat of the loop.
    CHECK(song.begun()
          == Begun{{0, 40}, {24'000, 41}, {48'000, 62}, {72'000, 63}, {96'000, 60},
                   {120'000, 85}, {144'000, 86}, {168'000, 87}});
}

TEST_CASE("A Legato clip starts from its start where nothing plays, and after itself",
          "[engine][GRID-37]")
{
    Song song;
    const ClipId clip = song.add_notes(0, 40, bar, true);
    song.project.set_clip_legato(song.project.clip_at(song.notes, 0), true);
    song.engine.update(song.project);
    REQUIRE(song.engine.transport().play());
    song.device.step(9'984);
    REQUIRE(song.engine.launch_clip(song.notes, clip));
    song.device.step(30'016);
    REQUIRE(song.engine.launch_clip(song.notes, clip));
    song.device.step(6'400);
    const Begun begun = song.begun();
    REQUIRE(begun.size() == 3);
    CHECK(begun[0] == std::pair<std::uint64_t, int>{9'984, 40});
    CHECK(begun[1].second == 41);
    CHECK(begun[2] == std::pair<std::uint64_t, int>{40'000, 40});
}

TEST_CASE("A Legato clip that would be over is silent, and the track with it", "[engine][GRID-37]")
{
    Song song;
    const ClipId loop = song.add_notes(0, 40, bar, true);
    const ClipId once = song.add_notes(1, 60, ticks_per_quarter_note, false);
    song.project.set_clip_legato(song.project.clip_at(song.notes, 1), true);
    const TrackId audio = evenflow::test::add_unity_track(song.project, "Audio");
    const auto file = [&](const std::string& name, std::size_t frames) {
        return song.folder.write(name, float_wav_file(48000, {std::vector<float>(frames, 0.5f)}));
    };
    const ClipId drone = song.project.import_audio_clip(audio, 0, file("a.wav", 90'000)).id;
    const ClipId blip = song.project.import_audio_clip(audio, 1, file("b.wav", 20'000)).id;
    song.project.set_clip_legato(song.project.clip_at(audio, 1), true);
    song.engine.update(song.project);
    REQUIRE(song.engine.launch_clip(song.notes, loop));
    REQUIRE(song.engine.launch_clip(audio, drone));
    song.device.step(30'016);
    REQUIRE(song.engine.launch_clip(song.notes, once));
    REQUIRE(song.engine.launch_clip(audio, blip));
    song.device.step(10'048);
    CHECK_FALSE(song.engine.playback(song.notes).clip.has_value());
    CHECK_FALSE(song.engine.playback(audio).clip.has_value());
    CHECK(song.begun() == Begun{{0, 40}, {24'000, 41}});
}

TEST_CASE("A clip that is not stretched takes over by the time that has passed",
          "[engine][GRID-36]")
{
    TempFolder folder;
    Project project{folder.path(), 2};
    project.set_launch_quantization(LaunchQuantization::none());
    const TrackId track = evenflow::test::add_unity_track(project, "Audio");
    // Each sample says where it is.
    std::vector<float> ramp(60'000);
    for (std::size_t n = 0; n < ramp.size(); ++n) {
        ramp[n] = static_cast<float>(n) / 65'536.0f;
    }
    const auto file = folder.write("ramp.wav", float_wav_file(48000, {ramp}));
    const ClipId first = project.import_audio_clip(track, 0, file).id;
    const ClipId second = project.import_audio_clip(track, 1, file).id;
    project.set_clip_legato(project.clip_at(track, 1), true);
    Engine engine;
    engine.update(project);
    OfflineRenderer renderer(engine,
                             {.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2});
    REQUIRE(engine.launch_clip(track, first));
    (void)renderer.render(12'800);
    REQUIRE(engine.launch_clip(track, second));
    const auto heard = renderer.render(12'800)[0];
    CHECK(engine.playback(track).clip == second);
    bool in_step = true;
    for (std::size_t n = 0; n < heard.size(); ++n) {
        in_step = in_step && std::abs(heard[n] - ramp[12'800 + n]) < 1.0e-3f;
    }
    CHECK(in_step);
    CHECK(heard[5'000] == ramp[17'800]);
}
