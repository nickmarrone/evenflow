// SPDX-License-Identifier: AGPL-3.0-or-later

#include "drum_loops.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/beats.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

struct Heard {
    std::vector<Transient> transients;
    std::size_t frames = 0;
};
Heard listen(const DrumLoop& loop)
{
    const AudioData audio{loop.sample_rate, loop.channels};
    Heard heard{.transients = find_transients(audio), .frames = audio.frames()};
    std::erase_if(heard.transients, [](const Transient& each) {
        return each.strength_db < weakest_transient_db(0.5);
    });
    return heard;
}

// How far, in ms, the nearest of the beats is.
double off_by(const std::vector<double>& beats, double frame, double rate)
{
    double least = 1e9;
    for (const double beat : beats) {
        least = std::min(least, std::abs(beat - frame) / rate * 1'000.0);
    }
    return least;
}

} // namespace

TEST_CASE("The tempo of music with a steady beat is found", "[engine][AUD-55][TEST-21]")
{
    int right = 0;
    int all = 0;
    for (const DrumLoop& piece : pieces()) {
        const Heard heard = listen(piece);
        const auto found = find_tempo(heard.transients, heard.frames, piece.sample_rate);
        ++all;
        if (!found) {
            UNSCOPED_INFO(piece.name << ": none found");
            continue;
        }
        const bool here = std::ranges::any_of(std::vector{0.5, 1.0, 2.0}, [&](double times) {
            return std::abs(found->bpm - times * piece.bpm) <= 0.05;
        });
        right += here && found->sure ? 1 : 0;
        UNSCOPED_INFO(piece.name << " at " << piece.bpm << ": " << found->bpm
                                 << (found->sure ? "" : ", not sure") << (here ? "" : "  WRONG")
                                 << ", first beat off by "
                                 << off_by(piece.beats, found->first_beat, piece.sample_rate));
    }
    INFO(right << " of " << all);
    CHECK(static_cast<double>(right) >= 0.9 * all);
}

TEST_CASE("What has no steady beat is not sure of a tempo", "[engine][AUD-54]")
{
    std::mt19937 random(9);
    std::vector<Transient> anywhere;
    std::size_t frame = 0;
    while (frame < 40 * 48'000U) {
        anywhere.push_back({.frame = frame, .strength_db = -static_cast<float>(random() % 20)});
        frame += 4'800 + random() % 30'000;
    }
    const auto found = find_tempo(anywhere, 40 * 48'000U, 48'000);
    CHECK((!found || !found->sure));
    CHECK_FALSE(find_tempo({}, 48'000, 48'000));
    CHECK_FALSE(find_tempo(std::span(anywhere).first(3), 48'000, 48'000));
    // One that gets faster all the time is not steady either.
    const DrumLoop faster = drummer(110.0, 130.0, 24);
    const Heard heard = listen(faster);
    const auto wandering = find_tempo(heard.transients, heard.frames, faster.sample_rate);
    CHECK((!wandering || !wandering->sure));
}

TEST_CASE("A drummer is followed from beat to beat", "[engine][AUD-57]")
{
    const DrumLoop drums = drummer(118.0, 124.0, 32);
    const Heard heard = listen(drums);
    const std::vector<Beat> beats =
        follow_beats(heard.transients, heard.frames, drums.sample_rate, 121.0);
    REQUIRE(beats.size() == drums.beats.size());
    for (std::size_t n = 0; n < beats.size(); ++n) {
        INFO("beat " << n);
        CHECK(std::abs(beats[n].frame - drums.beats[n]) / drums.sample_rate * 1'000.0 < 10.0);
        CHECK(beats[n].told);
    }
}

TEST_CASE("A clean loop fits its own number of bars", "[engine][AUD-54][TEST-21]")
{
    for (const DrumLoop& loop : drum_loops()) {
        INFO(loop.name << " at " << loop.sample_rate);
        const Heard heard = listen(loop);
        const auto beats = static_cast<double>(loop.beats.size());
        CHECK(fits_beats(heard.transients, heard.frames, loop.sample_rate, beats));
        // Cut too long, it does not.
        CHECK_FALSE(fits_beats(heard.transients, heard.frames * 21 / 20, loop.sample_rate, beats));
        CHECK_FALSE(fits_beats(heard.transients, heard.frames, loop.sample_rate, beats * 1.25));
    }
}

namespace {

struct Imports {
    TempFolder folder;
    TempFolder cache;
    Project project{folder.path() / "Song", 8,
                    MediaServices{.cache = std::make_shared<DecodeCache>(cache.path())}};
    TrackId track = project.add_audio_track("Audio");

    // The clip of the drums, without their first `cut` frames.
    const AudioClip& import(const DrumLoop& drums, std::size_t cut = 0)
    {
        auto channels = drums.channels;
        for (std::vector<float>& channel : channels) {
            channel.erase(channel.begin(), channel.begin() + static_cast<std::ptrdiff_t>(cut));
        }
        const auto file = folder.write("drums " + std::to_string(++files) + ".wav",
                                       float_wav_file(drums.sample_rate, channels));
        (void)project.import_audio_clip(track, 0, file, true);
        return clip();
    }
    [[nodiscard]] const AudioClip& clip() const
    {
        return *project.track(track).slots[0].clip.audio();
    }
    int files = 0;
};

} // namespace

TEST_CASE("A loop is imported with the bars that its hits fit", "[engine][AUD-54]")
{
    Imports rig;
    for (const DrumLoop& loop : drum_loops()) {
        // Where its own number of bars is the nearest.
        rig.project.set_tempo(Tempo::from_bpm(std::round(loop.bpm * 1.1)));
        const AudioClip& clip = rig.import(loop);
        INFO(loop.name << " at " << loop.sample_rate);
        CHECK(clip.tempo_from == TempoFrom::loop);
        CHECK(clip.tempo_sure);
        CHECK(std::abs(clip.implied_tempo().bpm() - loop.bpm) < 0.02);
    }
}

TEST_CASE("Music that is no loop is imported at the tempo its hits tell, from a downbeat on",
          "[engine][AUD-54][AUD-56]")
{
    Imports rig;
    for (const DrumLoop& piece : pieces()) {
        if (piece.name != "boom bap" && piece.name != "sticks and shaker"
            && piece.name != "four on the floor, otherwise") {
            continue;
        }
        INFO(piece.name);
        // It begins somewhere before a bar, and is no whole number of them.
        constexpr std::size_t cut = 9'000;
        const AudioClip& clip = rig.import(piece, cut);
        CHECK(clip.tempo_from == TempoFrom::transients);
        CHECK(clip.tempo_sure);
        REQUIRE(clip.anchors.size() == 2);
        CHECK(clip.anchors[0].tick == 0);
        // Both Anchors are on beats, and the last on the last one: where the next bar would
        // begin, if the last drums ring on till then.
        std::vector<double> beats = piece.beats;
        REQUIRE(beats.size() >= 2);
        beats.push_back(2.0 * beats.back() - beats[beats.size() - 2]);
        const auto off = [&](const Anchor& anchor) {
            return off_by(beats, static_cast<double>(anchor.sample + cut),
                          piece.sample_rate);
        };
        CHECK(off(clip.anchors[0]) < 5.0);
        CHECK(off(clip.anchors[1]) < 5.0);
        CHECK(clip.audio->frames() - clip.anchors[1].sample
              < static_cast<std::size_t>(1.01 * 60.0 / clip.implied_tempo().bpm() * piece.sample_rate));
        const double times = clip.implied_tempo().bpm() / piece.bpm;
        CHECK((std::abs(times - 1.0) < 0.0006 || std::abs(times - 2.0) < 0.0006));
    }
}

TEST_CASE("What tells no tempo is fitted by its length, and says so", "[engine][AUD-54][AUD-20]")
{
    Imports rig;
    DrumLoop tone{.name = "tone", .sample_rate = 48'000, .channels = {}, .hits = {}};
    tone.channels = {std::vector<float>(174'545, 0.5F)};
    CHECK(rig.import(tone).tempo_from == TempoFrom::length);
    CHECK(rig.clip().tempo_sure);
    CHECK(rig.clip().implied_tempo() == Tempo::from_bpm(132.0));
    // One whose tempo changes: there is no one tempo, and it does not pretend.
    CHECK(rig.import(drummer(90.0, 130.0, 20)).tempo_from == TempoFrom::length);
    CHECK_FALSE(rig.clip().tempo_sure);
}

TEST_CASE("How the tempo was found is saved, and a clip that is there keeps its own",
          "[engine][AUD-54][AUD-58][PRJ-3]")
{
    Imports rig;
    const DrumLoop loop = drum_loops()[1];
    rig.project.set_tempo(Tempo::from_bpm(loop.bpm));
    const ClipId id = rig.import(loop).id;
    const Tempo right = rig.clip().implied_tempo();
    // The user halves it: that is theirs, and stays so.
    std::vector<Anchor> anchors = rig.clip().anchors;
    REQUIRE_FALSE(anchors.empty());
    anchors.back().tick /= 2;
    rig.project.set_clip_anchors(id, anchors);
    CHECK(rig.clip().tempo_from == TempoFrom::user);
    save_project(rig.project);
    const Project opened = open_project(
        rig.project.folder(), MediaServices{.cache = std::make_shared<DecodeCache>(rig.cache.path())});
    const AudioClip& there = *opened.tracks()[0].slots[0].clip.audio();
    CHECK(there.tempo_from == TempoFrom::user);
    CHECK(there.anchors == anchors);

    CHECK(rig.project.find_tempo_again(id));
    CHECK(rig.clip().implied_tempo() == right);
    CHECK(rig.clip().tempo_from == TempoFrom::loop);
    rig.project.set_clip_stretch(id, false);
    CHECK_THROWS_AS(rig.project.find_tempo_again(id), std::invalid_argument);
    CHECK_THROWS_AS(rig.project.follow_beats(id, Project::Follow::bars), std::invalid_argument);
}

TEST_CASE("A clip follows a drummer, with an Anchor on every bar or beat", "[engine][AUD-57]")
{
    Imports rig;
    const DrumLoop drums = drummer(118.0, 124.0, 32);
    const ClipId id = rig.import(drums).id;
    REQUIRE(rig.project.follow_beats(id, Project::Follow::bars));
    const auto check = [&](std::size_t every, std::size_t expected) {
        const std::vector<Anchor>& anchors = rig.clip().anchors;
        REQUIRE(anchors.size() == expected);
        for (std::size_t n = 0; n < anchors.size(); ++n) {
            INFO("Anchor " << n);
            CHECK(anchors[n].tick - anchors[0].tick
                  == static_cast<Tick>(n * every) * ticks_per_quarter_note);
            CHECK(off_by(drums.beats, static_cast<double>(anchors[n].sample), 48'000.0) < 10.0);
        }
    };
    check(4, 32);
    CHECK(rig.clip().tempo_from == TempoFrom::transients);
    REQUIRE(rig.project.follow_beats(id, Project::Follow::beats));
    check(1, 128);

    // Where they tell none, nothing changes.
    DrumLoop tone = drums;
    tone.channels = {std::vector<float>(200'000, 0.5F)};
    const ClipId other = rig.import(tone).id;
    const std::vector<Anchor> before = rig.clip().anchors;
    CHECK_FALSE(rig.project.follow_beats(other, Project::Follow::bars));
    CHECK(rig.clip().anchors == before);
}

namespace {

// How far each transient of the clip is from the nearest step, in ms at 120 BPM.
std::vector<double> off_the_grid(const AudioClip& clip, Tick step)
{
    const AnchorMap map(clip.anchors, 1.0,
                        frames_per_tick(clip.audio->sample_rate(), clip.source_tempo));
    std::vector<double> all;
    for (const std::size_t frame : transients_of(clip)) {
        const double at = map.tick_at(static_cast<double>(frame)) / static_cast<double>(step);
        all.push_back(std::abs(at - std::round(at)) * static_cast<double>(step)
                      / static_cast<double>(ticks_per_quarter_note) * 500.0);
    }
    return all;
}

} // namespace

TEST_CASE("Anchors are set on the transients without changing what is heard", "[engine][AUD-59]")
{
    Imports rig;
    const DrumLoop loop = drum_loops()[1];
    rig.project.set_tempo(Tempo::from_bpm(loop.bpm));
    const ClipId id = rig.import(loop).id;
    const AudioClip before = rig.clip();
    const auto place = [&](const AudioClip& clip, double tick) {
        std::size_t hint = 0;
        return AnchorMap(clip.anchors, 1.0,
                         frames_per_tick(clip.audio->sample_rate(), clip.source_tempo))
            .frame_at(tick, hint);
    };
    const std::size_t hits = transients_of(before).size();
    const std::size_t half = before.audio->frames() / 2;
    const std::size_t came = rig.project.set_anchors_on_transients(id, {.first = 0, .last = half});
    CHECK(came > 4);
    CHECK(came < hits);
    CHECK(std::ranges::count_if(rig.clip().anchors, [half](const Anchor& anchor) {
              return anchor.sample >= half;
          }) == 1); // the one at the end
    // The first is on the Anchor at the start already.
    CHECK(rig.project.set_anchors_on_transients(id, {}) + came == hits - 1);
    CHECK(rig.project.set_anchors_on_transients(id, {}) == 0);
    CHECK(rig.clip().tempo_from == before.tempo_from);
    const auto end = static_cast<double>(before.region_end_tick());
    for (double tick = 0.0; tick < end; tick += 10'001.0) {
        CHECK(std::abs(place(rig.clip(), tick) - place(before, tick)) < 1.0);
    }
}

TEST_CASE("Quantize moves the hits to the grid by its strength", "[engine][AUD-60]")
{
    Imports rig;
    const DrumLoop drums = drummer(118.0, 124.0, 16, 30.0);
    const ClipId id = rig.import(drums).id;
    REQUIRE(rig.project.follow_beats(id, Project::Follow::bars));
    constexpr Tick sixteenth = ticks_per_quarter_note / 4;
    const auto most = [&] { return std::ranges::max(off_the_grid(rig.clip(), sixteenth)); };
    const double before = most();
    REQUIRE(before > 15.0);
    const std::vector<Anchor> anchors = rig.clip().anchors;
    CHECK(rig.project.quantize_transients(id, sixteenth, 0.0, {}) == 0);
    CHECK(rig.clip().anchors == anchors);

    const std::size_t hits = transients_of(rig.clip()).size();
    SECTION("All the way")
    {
        CHECK(rig.project.quantize_transients(id, sixteenth, 1.0, {}) + 2 >= hits);
        CHECK(most() < 5.0);
        const std::vector<Anchor> there = rig.clip().anchors;
        CHECK(rig.project.quantize_transients(id, sixteenth, 1.0, {}) + 2 >= hits);
        CHECK(rig.clip().anchors.size() == there.size()); // nothing is left to do
    }
    SECTION("Half of it")
    {
        CHECK(rig.project.quantize_transients(id, sixteenth, 0.5, {}) + 2 >= hits);
        CHECK(most() < 0.55 * before);
        CHECK(most() > 0.3 * before);
    }
    SECTION("Only a part")
    {
        const std::size_t frames = rig.clip().audio->frames();
        const std::vector<double> off = off_the_grid(rig.clip(), sixteenth);
        CHECK(rig.project.quantize_transients(id, sixteenth, 1.0, {.first = 0, .last = frames / 2})
              < hits * 6 / 10);
        const std::vector<double> now = off_the_grid(rig.clip(), sixteenth);
        CHECK(std::ranges::max(std::span(now).first(now.size() / 3)) < 5.0);
        CHECK(std::ranges::max(std::span(now).last(now.size() / 3))
              == Catch::Approx(std::ranges::max(std::span(off).last(off.size() / 3))).margin(1.0));
    }
    CHECK_THROWS_AS(rig.project.quantize_transients(id, 0, 1.0, {}), std::invalid_argument);
    CHECK_THROWS_AS(rig.project.quantize_transients(id, sixteenth, 1.5, {}), std::invalid_argument);
}

TEST_CASE("Quantize keeps a loop as long as it is, and the nearest of two hits on a step",
          "[engine][AUD-60]")
{
    Imports rig;
    rig.project.set_tempo(Tempo::from_bpm(120.0));
    // A bar at 120 BPM with a hit a little late on each beat, and one in front of the third.
    DrumLoop bar{.name = "bar", .sample_rate = 48'000, .channels = {std::vector<float>(96'000)},
                 .hits = {}};
    for (const std::size_t at : {0U, 24'800U, 46'500U, 48'300U, 72'600U, 94'500U}) {
        for (std::size_t i = 0; i < 1'400; ++i) {
            bar.channels[0][at + i] +=
                static_cast<float>(0.7 * std::sin(0.13 * static_cast<double>(i))
                                   * std::exp(-static_cast<double>(i) / 300.0));
        }
    }
    const ClipId id = rig.import(bar).id;
    rig.project.set_clip_anchors(id, {{.sample = 0, .tick = 0},
                                      {.sample = 96'000, .tick = 4 * ticks_per_quarter_note}});
    REQUIRE(transients_of(rig.clip()).size() == 6);
    // The last is nearest to the next bar, where it would not be heard: it stays.
    CHECK(rig.project.quantize_transients(id, ticks_per_quarter_note, 1.0, {}) == 4);
    const std::vector<Anchor>& anchors = rig.clip().anchors;
    REQUIRE(anchors.size() == 5);
    CHECK(rig.clip().region_end_tick() == 4 * ticks_per_quarter_note);
    for (const auto& [n, at] : {std::pair{1U, 24'800U}, {2U, 48'300U}, {3U, 72'600U}}) {
        CHECK(std::abs(static_cast<double>(anchors[n].sample) - at) < 100.0);
        CHECK(anchors[n].tick == static_cast<Tick>(n) * ticks_per_quarter_note);
    }
}
