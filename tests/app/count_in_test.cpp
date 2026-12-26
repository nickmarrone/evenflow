// SPDX-License-Identifier: AGPL-3.0-or-later

// Count-in and Punch (REC-19 to REC-21), with the settings of it (PRJ-48).

#include "recording_bench.hpp"

#include <evenflow/engine/timeline_edit.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <vector>

using namespace evenflow::test;

namespace {

constexpr std::uint64_t beat_frames = 24'000; // at 120 BPM
constexpr std::uint64_t bar_frames = 4 * beat_frames;
constexpr Tick bar = 4 * beat;

// The sounds louder than a sample or two of something, by their first sample.
std::vector<std::size_t> bursts_in(const std::vector<float>& sound, std::size_t from)
{
    std::vector<std::size_t> found;
    std::size_t quiet = 10'000;
    for (std::size_t n = from; n < sound.size(); ++n) {
        if (std::abs(sound[n]) < 0.001f) {
            ++quiet;
            continue;
        }
        if (quiet > 2'000) {
            found.push_back(n - from);
        }
        quiet = 0;
    }
    return found;
}

std::size_t files_in(const std::filesystem::path& folder)
{
    std::error_code trouble;
    std::size_t many = 0;
    for (const auto& entry : std::filesystem::directory_iterator(folder, trouble)) {
        many += entry.path().filename().string().starts_with("Vox") ? 1U : 0U;
    }
    return many;
}

bool near(double a, double b, double by)
{
    return std::abs(a - b) <= by;
}

} // namespace

TEST_CASE("Two bars are counted in, and then all starts on the beat", "[app][REC-19]")
{
    const std::uint32_t buffer = GENERATE(16u, 128u, 441u, 4096u);
    CAPTURE(buffer);
    Bench bench(buffer);
    bench.clicks(0, 4);
    const TrackId vox = bench.armed("Vox", "Line");
    bench.record().set_count_in(2);
    bench.record().toggle();
    CHECK_FALSE(bench.engine.metronome().enabled());
    const std::size_t from = bench.sent.size();
    REQUIRE(bench.engine.transport().play());
    bench.run(buffer);
    CHECK(bench.engine.transport().state().count_in == 2);
    CHECK_FALSE(bench.engine.transport().state().playing);
    CHECK(bench.record().state() == State::waits);
    bench.run(bar_frames);
    CHECK(bench.engine.transport().state().count_in == 1);
    CHECK(bench.engine.transport().state().tick == 0);
    bench.run(bar_frames + 4 * beat_frames - 2'000);
    CHECK(bench.engine.transport().state().count_in == 0);
    CHECK(bench.record().state() == State::records);
    CHECK(bench.stop().written);

    // Eight clicks of the metronome, then the Song's own: 0.5 on one sample.
    const std::vector<std::size_t> bursts = bursts_in(bench.sent, from);
    REQUIRE(bursts.size() == 12);
    for (std::size_t n = 0; n < 8; ++n) {
        CHECK(near(static_cast<double>(bursts[n]), static_cast<double>(n * beat_frames), 2.0));
    }
    for (std::size_t n = 8; n < 12; ++n) {
        CHECK(bursts[n] == n * beat_frames);
        CHECK(std::abs(bench.sent[from + bursts[n]]) == 0.5f);
    }
    REQUIRE(bench.clips(vox).size() == 1);
    CHECK(bench.clips(vox).front().position == 0);
}

TEST_CASE("Nothing is counted in unless a track is armed, Record waits and it starts from standing",
          "[app][REC-19]")
{
    Bench bench;
    const TrackId vox = bench.armed("Vox", "Line");
    bench.record().set_count_in(1);
    const auto counted = [&] { return bench.engine.transport().state().count_in > 0; };
    SECTION("without Record")
    {
        REQUIRE(bench.engine.transport().play());
        bench.run(256);
        CHECK_FALSE(counted());
    }
    SECTION("without a track that is armed")
    {
        bench.engine.recorder().arm(vox, false);
        bench.record().toggle();
        REQUIRE(bench.engine.transport().play());
        bench.run(256);
        CHECK_FALSE(counted());
        CHECK(bench.engine.transport().state().playing);
    }
    SECTION("while it plays")
    {
        REQUIRE(bench.engine.transport().play());
        bench.run(beat_frames);
        bench.record().toggle();
        REQUIRE(bench.engine.transport().play());
        bench.run(256);
        CHECK_FALSE(counted());
        CHECK(bench.record().state() == State::records);
    }
    SECTION("and Stop ends it where it is, with nothing recorded")
    {
        REQUIRE(bench.engine.transport().locate(3 * beat));
        bench.record().toggle();
        REQUIRE(bench.engine.transport().play());
        bench.run(beat_frames);
        CHECK(counted());
        REQUIRE(bench.engine.transport().stop());
        bench.run(2 * bar_frames);
        CHECK_FALSE(counted());
        CHECK_FALSE(bench.engine.transport().state().playing);
        CHECK(bench.engine.transport().state().tick == 3 * beat);
        CHECK(bench.record().state() == State::waits);
        // What came in by then is not kept.
        bench.run_until([&] { return files_in(bench.project().folder() / "media") == 0; });
        // And it can be started again.
        REQUIRE(bench.engine.transport().play());
        bench.run(bar_frames + beat_frames);
        CHECK(bench.record().state() == State::records);
        CHECK(bench.stop().written);
        REQUIRE(bench.clips(vox).size() == 1);
        CHECK(bench.clips(vox).front().position == 3 * beat);
        CHECK(files_in(bench.project().folder() / "media") == 1);
    }
}

TEST_CASE("A clip that is launched is counted in too", "[app][REC-19][TR-3]")
{
    Bench bench;
    (void)bench.armed("Vox", "Line");
    const std::filesystem::path file = bench.folder.path() / "one.wav";
    std::vector<float> sound(1'000, 0.0f);
    sound[0] = 0.25f;
    write_file(file, float_wav_file(48'000, {sound}));
    ClipId clip{};
    (void)bench.session->editor().edit("Clip", [&] {
        clip = bench.project().import_audio_clip(bench.song, 0, file).id;
    });
    bench.run(256);
    bench.record().set_count_in(1);
    bench.record().toggle();
    const std::size_t from = bench.sent.size();
    REQUIRE(bench.engine.launch_clip(bench.song, clip));
    bench.run(bar_frames + beat_frames);
    const std::vector<std::size_t> bursts = bursts_in(bench.sent, from);
    REQUIRE(bursts.size() == 5);
    CHECK(bursts.back() == bar_frames);
    (void)bench.stop();
}

TEST_CASE("What is played while it is counted in lies before the clip's start",
          "[app][REC-20]")
{
    const std::uint32_t buffer = GENERATE(64u, 512u);
    Bench bench(buffer, {.input = 700, .output = 900});
    bench.clicks(2 * bar, 4);
    const TrackId vox = bench.armed("Vox", "Mic"); // which hears the count-in come back
    bench.record().set_count_in(1);
    bench.record().toggle();
    REQUIRE(bench.engine.transport().locate(2 * bar));
    REQUIRE(bench.engine.transport().play());
    bench.run(2 * bar_frames);
    CHECK(bench.stop().written);
    REQUIRE(bench.clips(vox).size() == 1);
    const TimelineClip clip = bench.clips(vox).front();
    CHECK(clip.position == 2 * bar);
    const AudioClip& of = audio(clip);
    CHECK(near(static_cast<double>(of.start_tick), static_cast<double>(bar), beat / 5.0));
    // The Song's click lies on the start, to the sample, and the metronome's before it.
    const auto start = static_cast<std::size_t>(std::llround(frame_at(clip, 2 * bar)));
    CHECK(std::abs(of.audio->channel(0)[start]) == 0.5f);
    for (int n = 1; n <= 4; ++n) {
        const auto counted =
            static_cast<std::size_t>(std::llround(frame_at(clip, 2 * bar - n * beat)));
        CHECK(near(static_cast<double>(counted + static_cast<std::size_t>(n) * beat_frames),
                   static_cast<double>(start), 1.0));
        float before = 0.0f;
        float loudest = 0.0f;
        for (std::size_t frame = counted; frame < counted + 100; ++frame) {
            loudest = std::max(loudest, std::abs(of.audio->channel(0)[frame]));
            before = std::max(before, std::abs(of.audio->channel(0)[frame - 102]));
        }
        CHECK(loudest > 0.1f);
        CHECK(before == 0.0f);
    }
    // Made longer to the left it has them.
    CHECK(near(static_cast<double>(reach_of(clip, bench.project().tempo_map()).first),
               static_cast<double>(bar), beat / 5.0));
}

TEST_CASE("With Punch only what lies inside the loop range is recorded, to the sample",
          "[app][REC-21]")
{
    const std::uint32_t buffer = GENERATE(16u, 441u, 4096u);
    const bool loops = false; // which is #487's
    CAPTURE(buffer);
    Bench bench(buffer, {.input = 700, .output = 900});
    const std::vector<float> song = bench.noise(0, 5 * bar_frames);
    const TrackId vox = bench.armed("Vox", "Mic");
    // A clip there already, which plays outside the range.
    (void)bench.session->editor().edit("There", [&] {
        TimelineClip there = bench.clips(bench.song).front();
        there.clip->id = {};
        (void)bench.project().place_clip(vox, std::move(there), 0);
        bench.project().set_loop_range({.start = bar + 100, .end = 2 * bar + 77});
        bench.project().set_loops(loops);
    });
    bench.run(256);
    bench.record().set_punches(true);
    bench.record().toggle();
    REQUIRE(bench.engine.transport().play());
    bench.run(bar_frames / 2);
    CHECK(bench.record().state() == State::waits);
    bench.run(bar_frames);
    CHECK(bench.record().state() == State::records);
    CHECK(bench.record().records(vox));
    bench.run(bar_frames);
    CHECK(bench.record().state() == State::waits); // it is on, and past the range
    CHECK(bench.engine.recorder().state().on);
    const RecordModel::Result result = bench.stop();
    CHECK(result.written);
    CHECK(bench.record().state() == State::off);

    const std::vector<TimelineClip>& clips = bench.clips(vox);
    REQUIRE(clips.size() == 3);
    CHECK(clips[1].position == bar + 100);
    CHECK(clips[1].end(bench.project().tempo_map()) == 2 * bar + 77);
    CHECK(clips[2].position == 2 * bar + 77);
    // What was played before the range is there too.
    CHECK(near(static_cast<double>(audio(clips[1]).start_tick), static_cast<double>(bar), beat / 5.0));
    CHECK(files_in(bench.project().folder() / "media") == 1);
}

TEST_CASE("The track plays its clips up to the range and from its end on", "[app][REC-21][REC-15]")
{
    Bench bench;
    const TrackId vox = bench.armed("Vox", "Line"); // which is silent
    // The Song is a clip a beat, on Vox, between the beats: it rests with a short fade.
    bench.clicks(beat / 2, 12);
    (void)bench.session->editor().edit("There", [&] {
        const std::vector<TimelineClip> all = bench.clips(bench.song);
        for (TimelineClip clip : all) {
            const Tick at = clip.position;
            clip.clip->id = {};
            (void)bench.project().place_clip(vox, std::move(clip), at);
        }
        bench.project().clear_timeline(bench.song, 0, 20 * beat);
        bench.project().set_loop_range({.start = 4 * beat, .end = 8 * beat});
    });
    bench.run(256);
    bench.record().set_punches(true);
    bench.record().toggle();
    const std::size_t from = bench.sent.size();
    REQUIRE(bench.engine.transport().play());
    bench.run(12 * beat_frames);
    const std::vector<std::size_t> heard = clicks_in(std::span(bench.sent).subspan(from));
    std::vector<std::size_t> all;
    for (const std::size_t n : {0U, 1U, 2U, 3U, 8U, 9U, 10U, 11U}) {
        all.push_back(n * beat_frames + beat_frames / 2);
    }
    CHECK(heard == all);
    (void)bench.stop();
}

TEST_CASE("Scenario 47: over a finished track bars 9 to 12 are punched in",
          "[app][scenario-47][REC-20][REC-21]")
{
    Bench bench(256, {.input = 700, .output = 900});
    const std::vector<float> song = bench.noise(0, 14 * bar_frames);
    const TrackId vox = bench.armed("Vox", "Mic");
    (void)bench.session->editor().edit("Finish", [&] {
        TimelineClip there = bench.clips(bench.song).front();
        there.clip->id = {};
        (void)bench.project().place_clip(vox, std::move(there), 0);
        bench.project().set_loop_range({.start = 8 * bar, .end = 12 * bar});
    });
    const auto played = [&] {
        REQUIRE(bench.engine.transport().locate(0));
        bench.run(4'096);
        const std::size_t from = bench.sent.size();
        REQUIRE(bench.engine.transport().play());
        bench.run(14 * bar_frames);
        std::vector<float> sound(bench.sent.begin() + static_cast<std::ptrdiff_t>(from),
                                 bench.sent.end());
        return sound;
    };
    // What the track plays by itself, before and after: the Song is only what is recorded.
    const auto alone = [&] {
        (void)bench.session->editor().edit("Mute", [&] {
            bench.project().set_track_mute(bench.song, true);
        });
        std::vector<float> sound = played();
        bench.engine.transport().stop();
        (void)bench.session->editor().undo();
        bench.run(8'192);
        return sound;
    };
    const std::vector<float> before = alone();
    bench.record().set_punches(true);
    bench.record().toggle();
    (void)played();
    CHECK(bench.stop().written);
    const std::vector<float> after = alone();

    const std::size_t from = 8 * bar_frames;
    const std::size_t until = 12 * bar_frames;
    // The fades of the edges reach a few milliseconds into the range, not out of it.
    CHECK(std::equal(before.begin(), before.begin() + static_cast<std::ptrdiff_t>(from),
                     after.begin()));
    CHECK(std::equal(before.begin() + static_cast<std::ptrdiff_t>(until), before.end(),
                     after.begin() + static_cast<std::ptrdiff_t>(until)));
    CHECK_FALSE(std::equal(before.begin(), before.end(), after.begin()));

    const std::vector<TimelineClip>& clips = bench.clips(vox);
    REQUIRE(clips.size() == 3);
    const std::optional<TimelineClip> pulled =
        with_edges(clips[1], 6 * bar, 12 * bar, bench.project().tempo_map());
    REQUIRE(pulled);
    CHECK(pulled->position == 6 * bar);
    // What was played there: the Song on both tracks.
    const auto place = static_cast<std::ptrdiff_t>(std::llround(frame_at(*pulled, 7 * bar)));
    const std::span<const float> file = audio(*pulled).audio->channel(0);
    const auto is_there = [&](std::ptrdiff_t off) {
        for (std::size_t n = 0; n < 100; ++n) {
            const float there = file[static_cast<std::size_t>(place + off) + n];
            if (std::abs(there - 2.0f * song[7 * bar_frames + n]) >= 0.0001f) {
                return false;
            }
        }
        return true;
    };
    std::ptrdiff_t off = -50;
    while (off < 50 && !is_there(off)) {
        ++off;
    }
    CAPTURE(frame_at(*pulled, 7 * bar));
    CHECK(std::abs(off) <= 1); // to the sample (REC-14)
}

TEST_CASE("Of what is played before the range the last ten seconds are kept", "[app][REC-20][REC-21]")
{
    Bench bench;
    const TrackId vox = bench.armed("Vox", "Line");
    (void)bench.session->editor().edit("Range", [&] {
        bench.project().set_loop_range({.start = 8 * bar, .end = 9 * bar}); // 16 s in
    });
    bench.run(256);
    bench.record().set_punches(true);
    bench.record().toggle();
    REQUIRE(bench.engine.transport().play());
    SECTION("once it is reached")
    {
        bench.run(9 * bar_frames + beat_frames);
        CHECK(bench.stop().written);
        REQUIRE(bench.clips(vox).size() == 1);
        const double before = static_cast<double>(audio(bench.clips(vox).front()).start_tick);
        CHECK(near(before, 5.0 * static_cast<double>(bar), beat / 5.0));
    }
    SECTION("and nothing if it is not")
    {
        bench.run(5 * bar_frames);
        CHECK(files_in(bench.project().folder() / "media") <= 1);
        REQUIRE(bench.engine.transport().locate(0));
        bench.run(bar_frames);
        bench.run_until([&] { return files_in(bench.project().folder() / "media") == 0; });
        REQUIRE(bench.engine.transport().stop());
        bench.run(256);
        CHECK(bench.record().state() == State::waits);
    }
    CHECK(bench.engine.transport().state().count_in == 0);
}

TEST_CASE("What lies before a range that a tempo change leads to is where it was played",
          "[app][REC-20][REC-21][REC-14]")
{
    Bench bench;
    bench.project().set_tempo_changes({{.tick = 0, .tempo = Tempo::from_bpm(120.0)},
                                       {.tick = 2 * beat, .tempo = Tempo::from_bpm(90.0)},
                                       {.tick = 3 * beat, .tempo = Tempo::from_bpm(150.0)}});
    bench.clicks(0, 12);
    const TrackId vox = bench.armed("Vox", "Mic");
    (void)bench.session->editor().edit("Range", [&] {
        bench.project().set_loop_range({.start = 4 * beat, .end = 8 * beat});
    });
    bench.run(256);
    bench.record().set_punches(true);
    bench.record().toggle();
    REQUIRE(bench.engine.transport().play());
    bench.run(12 * beat_frames);
    CHECK(bench.stop().written);
    REQUIRE(bench.clips(vox).size() == 1);
    const TimelineClip clip = bench.clips(vox).front();
    const std::vector<std::size_t> clicks = clicks_in(audio(clip).audio->channel(0));
    REQUIRE(clicks.size() >= 8);
    for (int n = 0; n < 8; ++n) {
        CAPTURE(n);
        CHECK(near(frame_at(clip, n * beat), static_cast<double>(clicks[static_cast<std::size_t>(n)]),
                   1.5));
    }
}

TEST_CASE("What is set for recording is saved, and an undo leaves it", "[app][PRJ-48]")
{
    Bench bench;
    const RecordSettings settings{.count_in = 2, .punches = true, .adds_notes = true};
    CHECK(bench.record().settings() == RecordSettings{});
    bench.record().set_count_in(2);
    bench.record().set_punches(true);
    bench.record().set_adds_notes(true);
    CHECK(bench.record().settings() == settings);
    CHECK(bench.session->has_unsaved_changes());
    const std::size_t steps = bench.session->editor().history().size();
    (void)bench.session->editor().undo();
    CHECK(bench.record().settings() == settings);
    CHECK(bench.session->editor().history().size() == steps);

    save_project(bench.project());
    CHECK(open_project(bench.project().folder()).record_settings() == settings);
}
