// SPDX-License-Identifier: AGPL-3.0-or-later

// Moving a clip that plays against the transport, and playing one from a place in it
// (GRID-50 to GRID-52).

#include "stretch_rig.hpp"
#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

namespace rigs = evenflow::test::stretch_rig;

constexpr Tick bar = 4 * ticks_per_quarter_note;

// A track whose clip is a bar of notes, one on each beat and each a key above the last.
struct Notes {
    explicit Notes(bool loop)
    {
        project.set_midi_clip_length(project.clip_at(track, 0), bar);
        project.set_midi_clip_loop(project.clip_at(track, 0), loop);
        for (int beat = 0; beat < 4; ++beat) {
            project.add_midi_note(project.clip_at(track, 0),
                                  {.pitch = static_cast<std::uint8_t>(40 + beat),
                                   .start = beat * ticks_per_quarter_note,
                                   .length = ticks_per_quarter_note / 2,
                                   .velocity = 100});
        }
        engine.set_midi_outputs({{"Synth"}});
    }
    ~Notes() { device.stop(); }
    Notes(const Notes&) = delete;
    Notes& operator=(const Notes&) = delete;

    // Frame and pitch of each note, those that end with a minus.
    [[nodiscard]] std::vector<std::pair<std::uint64_t, int>> played() const
    {
        std::vector<std::pair<std::uint64_t, int>> found;
        for (const auto& event : device.midi_events(0)) {
            if (event.message.is_note_on()) {
                found.emplace_back(event.frame, event.message.data1);
            } else if (event.message.is_note_off()) {
                found.emplace_back(event.frame, -event.message.data1);
            }
        }
        return found;
    }

    TempFolder folder;
    Project project{folder.path(), 2};
    TrackId track = [this] {
        const TrackId id = project.add_midi_track("Notes");
        project.set_track_midi_output(id, MidiOutputTarget{.port = "Synth", .channel = 1});
        return id;
    }();
    ClipId clip = project.create_midi_clip(track, 0).id;
    Engine engine;
    LoopbackDevice device{engine, {.sample_rate = 48000.0,
                                   .max_block_frames = 64,
                                   .input_channels = 0,
                                   .output_channels = 2,
                                   .midi_output_ports = 1}};
};
using Played = std::vector<std::pair<std::uint64_t, int>>;

// A track whose clip is not stretched, and where each sample says where it is.
struct Ramp {
    Ramp()
    {
        for (std::size_t n = 0; n < samples.size(); ++n) {
            samples[n] = static_cast<float>(n) / 262'144.0f;
        }
        clip = project
                   .import_audio_clip(track, 0,
                                      folder.write("ramp.wav", float_wav_file(48000, {samples})))
                   .id;
        project.set_launch_quantization({.grid = QuantizationGrid::quarter_note});
        engine.update(project);
    }
    std::vector<float> render(std::size_t frames) { return renderer.render(frames)[0]; }

    std::vector<float> samples = std::vector<float>(200'000);
    TempFolder folder;
    Project project{folder.path(), 2};
    TrackId track = evenflow::test::add_unity_track(project, "Audio");
    ClipId clip{};
    Engine engine;
    OfflineRenderer renderer{
        engine, {.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2}};
};

double largest_step(const std::vector<float>& sound, std::size_t from)
{
    double largest = 0.0;
    for (std::size_t n = std::max<std::size_t>(from, 1); n < sound.size(); ++n) {
        largest = std::max(largest, std::abs(static_cast<double>(sound[n]) - static_cast<double>(sound[n - 1])));
    }
    return largest;
}

} // namespace

TEST_CASE("Notes are nudged by a step of the launch quantization, and none hangs",
          "[engine][GRID-50][GRID-52][MID-11][RT-1]")
{
    Notes rig(true);
    rig.project.set_launch_quantization({.grid = QuantizationGrid::quarter_note});
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    rig.device.step(6'016); // in the first note
    REQUIRE(rig.engine.nudge(rig.track, 1));
    rig.device.step(30'016 - 6'016); // in the third, which began on the second beat
    REQUIRE(rig.engine.nudge(rig.track, -1));
    rig.device.step(50'048 - 30'016);
    CHECK(rig.played()
          == Played{{0, 40}, {6'016, -40}, {24'000, 42}, {30'016, -42},
                    {48'000, 42}});
}

TEST_CASE("Notes are nudged by a sixteenth without quantization", "[engine][GRID-50]")
{
    Notes rig(true);
    rig.project.set_launch_quantization(LaunchQuantization::none());
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    rig.device.step(12'800);
    REQUIRE(rig.engine.nudge(rig.track, 1));
    rig.device.step(12'800);
    // A sixteenth is 6000 frames; one beat of the clip comes that much sooner.
    CHECK(rig.played() == Played{{0, 40}, {12'000, -40}, {18'000, 41}});

    // Launched again it is where the launch has it.
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    rig.device.step(25'600);
    const Played all = rig.played();
    REQUIRE(all.size() >= 6);
    CHECK(all[3] == std::pair<std::uint64_t, int>{25'600, -41});
    CHECK(all[4] == std::pair<std::uint64_t, int>{25'600, 40});
    CHECK(all.back() == std::pair<std::uint64_t, int>{49'600, 41});
}

TEST_CASE("Moved back past its start a loop comes round, and another clip starts again",
          "[engine][GRID-50]")
{
    const auto after = [](bool loop) {
        Notes rig(loop);
        rig.project.set_launch_quantization({.grid = QuantizationGrid::half_note});
        rig.engine.update(rig.project);
        REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
        rig.device.step(16'000); // after the first note
        REQUIRE(rig.engine.nudge(rig.track, -1));
        rig.device.step(16'000);
        return rig.played();
    };
    // From a third into the first beat to a third into the third.
    CHECK(after(true) == Played{{0, 40}, {12'000, -40}, {24'000, 43}});
    CHECK(after(false) == Played{{0, 40}, {12'000, -40}, {16'000, 40}, {28'000, -40}});
}

TEST_CASE("A nudge past the end of a clip without a loop stops it", "[engine][GRID-50]")
{
    Notes rig(false);
    rig.project.set_launch_quantization({.grid = QuantizationGrid::one_bar});
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    rig.device.step(6'400);
    REQUIRE(rig.engine.nudge(rig.track, 1));
    rig.device.step(6'400);
    CHECK_FALSE(rig.engine.playback(rig.track).clip.has_value());
    CHECK(rig.played() == Played{{0, 40}, {6'400, -40}});
}

TEST_CASE("Play from here takes a clip to a place in it on the next boundary",
          "[engine][GRID-51][GRID-52]")
{
    Notes rig(true);
    rig.project.set_launch_quantization({.grid = QuantizationGrid::quarter_note});
    rig.engine.update(rig.project);
    // It does not play yet: it is launched there.
    REQUIRE(rig.engine.launch_clip_from(rig.track, rig.clip,
                                        2.0 * static_cast<double>(ticks_per_quarter_note)));
    rig.device.step(6'400);
    REQUIRE(rig.engine.launch_clip_from(rig.track, rig.clip, 0.0));
    rig.device.step(25'600);
    CHECK(rig.played() == Played{{0, 42}, {12'000, -42}, {24'000, 40}});
    REQUIRE(rig.engine.launch_clip_from(rig.track, rig.clip,
                                        3.0 * static_cast<double>(ticks_per_quarter_note)));
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip)); // which replaces it
    rig.device.step(25'600);
    CHECK(rig.played().back() == std::pair<std::uint64_t, int>{48'000, 40});
}

TEST_CASE("A clip that is not stretched is nudged and played from a place without a click",
          "[engine][GRID-50][GRID-51][GRID-52][AUD-44]")
{
    Ramp rig;
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    const auto before = rig.render(12'800);
    REQUIRE(rig.engine.nudge(rig.track, 1));
    auto heard = rig.render(12'800);
    CHECK(heard[5'000] == rig.samples[12'800 + 24'000 + 5'000]);
    CHECK(std::abs(heard.front() - before.back()) < 0.002f);
    CHECK(largest_step(heard, 1) < 0.002);

    REQUIRE(rig.engine.nudge(rig.track, -1));
    heard = rig.render(6'400);
    CHECK(heard[5'000] == rig.samples[25'600 + 5'000]);

    // On the next beat, frame 48 000, to two seconds in.
    REQUIRE(rig.engine.launch_clip_from(rig.track, rig.clip, 2.0));
    heard = rig.render(25'600);
    CHECK(heard[15'000] == rig.samples[32'000 + 15'000]);
    CHECK(heard[20'000] == rig.samples[96'000 + 4'000]);
    CHECK(largest_step(heard, 1) < 0.002);

    // Launched again, from its start.
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    heard = rig.render(25'600); // from frame 57 600: the beat is at 72 000
    CHECK(heard[20'000] == rig.samples[20'000 - 14'400]);
}

TEST_CASE("A stretched loop that is nudged is exactly a step further on",
          "[engine][GRID-50][RT-1]")
{
    rigs::Rig rig;
    rig.play(500, [&](Tick now) {
        rig.player.launch(rig.clips[0], now, LaunchQuantization::none());
    });
    const LaunchQuantization beat{.grid = QuantizationGrid::quarter_note};
    const auto place = [&](std::size_t blocks, int beats) {
        const double bars =
            static_cast<double>(blocks) * rigs::block_frames / rigs::slow_bar_frames + beats / 4.0;
        return bars - std::floor(bars);
    };
    CHECK(std::abs(rig.player.progress({.grid = rig.clips}) - place(500, 0)) < 1.0e-6);
    rig.play(100, [&](Tick) { rig.player.nudge(1, beat); });
    CHECK(std::abs(rig.player.progress({.grid = rig.clips}) - place(600, 1)) < 1.0e-6);
    // Back past where the loop began.
    rig.play(100, [&](Tick) { rig.player.nudge(-3, beat); });
    CHECK(std::abs(rig.player.progress({.grid = rig.clips}) - place(700, -2)) < 1.0e-6);
    // A tone of 220 Hz at a half steps by 0.0144 from one sample to the next.
    CHECK(largest_step(rig.heard, 1'000) < 0.03);
    // And launched again it starts from its start.
    rig.play(100, [&](Tick now) {
        rig.player.launch(rig.clips[0], now, LaunchQuantization::none());
    });
    CHECK(std::abs(rig.player.progress({.grid = rig.clips}) - place(100, 0)) < 1.0e-6);
}

TEST_CASE("Nudging a Group moves the clips of its tracks, and an idle track not at all",
          "[engine][GRID-50]")
{
    Ramp rig;
    const TrackId group = rig.project.group_tracks({rig.track}, "Group");
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.nudge(rig.track, 1));
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    // The Group has a level of its own.
    const float level = rig.render(6'400)[5'000] / rig.samples[5'000];
    CHECK(level > 0.5f);
    CHECK(level < 1.5f);
    REQUIRE(rig.engine.nudge(group, 1));
    const float place = rig.render(6'400)[5'000] / level;
    CHECK(std::abs(place - rig.samples[6'400 + 24'000 + 5'000]) < 1.0e-5f);
}
