// SPDX-License-Identifier: AGPL-3.0-or-later

#include "drum_loops.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/background_worker.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/transients.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <numbers>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

// Those that count at the default Sensitivity.
std::vector<Transient> by_default(const AudioData& audio)
{
    std::vector<Transient> found = find_transients(audio);
    std::erase_if(found, [](const Transient& each) {
        return each.strength_db < weakest_transient_db(0.5);
    });
    return found;
}

// Within 5 ms of the hit, or of those that sound together as one.
bool is_at(const Transient& found, const DrumHit& hit, double rate)
{
    const auto at = static_cast<double>(found.frame);
    return at >= static_cast<double>(hit.frame) - 0.005 * rate
           && at <= static_cast<double>(hit.until) + 0.005 * rate;
}

} // namespace

TEST_CASE("Hits of drums are found where they are", "[engine][AUD-51][AUD-52][TEST-21]")
{
    std::size_t hits = 0;
    std::size_t hits_found = 0;
    std::size_t found = 0;
    std::size_t none = 0;
    for (const DrumLoop& loop : drum_loops()) {
        const AudioData audio{loop.sample_rate, loop.channels};
        const std::vector<Transient> all = by_default(audio);
        std::size_t missed_here = 0;
        std::size_t none_here = 0;
        std::size_t loud = 0;
        for (const DrumHit& hit : loop.hits) {
            if (hit.level_db < -30.0) {
                continue;
            }
            ++loud;
            if (std::ranges::none_of(all, [&](const Transient& each) {
                    return is_at(each, hit, loop.sample_rate);
                })) {
                ++missed_here;
                UNSCOPED_INFO("missed " << hit.level_db << " dB at "
                                        << static_cast<double>(hit.frame) / loop.sample_rate);
            }
        }
        for (const Transient& each : all) {
            if (std::ranges::none_of(loop.hits, [&](const DrumHit& hit) {
                    return is_at(each, hit, loop.sample_rate);
                })) {
                ++none_here;
                UNSCOPED_INFO("none, " << each.strength_db << " dB, at "
                                       << static_cast<double>(each.frame) / loop.sample_rate);
            }
        }
        INFO(loop.name << " at " << loop.sample_rate << ": of " << loud << " hits " << missed_here
                       << " missed; of " << all.size() << " found " << none_here << " are none");
        // No kind of loop is far worse than the rest. One hi-hat in eight of one of them is
        // quieter than the snare that still sounds.
        CHECK(static_cast<double>(missed_here) <= 0.15 * static_cast<double>(loud));
        CHECK(static_cast<double>(none_here) <= 0.05 * static_cast<double>(all.size()));
        hits += loud;
        hits_found += loud - missed_here;
        found += all.size();
        none += none_here;
    }
    INFO(hits_found << " of " << hits << " hits; " << none << " of " << found << " are none");
    CHECK(static_cast<double>(hits_found) >= 0.95 * static_cast<double>(hits));
    CHECK(static_cast<double>(none) <= 0.05 * static_cast<double>(found));
}

TEST_CASE("Sounds that do not begin sharply have no transients", "[engine][AUD-51]")
{
    constexpr std::size_t second = 48'000;
    std::vector<float> sound(4 * second);
    const auto fill = [&](auto&& at) {
        for (std::size_t i = 0; i < sound.size(); ++i) {
            sound[i] = static_cast<float>(at(static_cast<double>(i) / second));
        }
    };
    std::mt19937 random(5);
    const auto noise = [&] { return static_cast<double>(random()) / 2'147'483'647.5 - 1.0; };
    std::size_t expected = 0;
    SECTION("Silence") {}
    SECTION("A tone that swells")
    {
        fill([](double t) {
            return 0.3 * (1.0 - std::cos(std::numbers::pi * t)) * std::sin(2'000.0 * t);
        });
    }
    SECTION("A low tone, after it has begun")
    {
        expected = 1;
        fill([](double t) { return 0.5 * std::sin(2.0 * std::numbers::pi * 41.2 * t); });
    }
    SECTION("Noise, after it has begun")
    {
        expected = 1;
        fill([&](double) { return 0.4 * noise(); });
    }
    SECTION("Noise that decays")
    {
        expected = 1;
        fill([&](double t) { return 0.4 * noise() * std::exp(-t / 0.5); });
    }
    const AudioData audio{48'000, {sound}};
    const std::vector<Transient> found = by_default(audio);
    CHECK(found.size() == expected);
    if (expected == 1 && !found.empty()) {
        CHECK(found[0].frame < 240);
        CHECK(found[0].strength_db > -10.0f);
    }
}

namespace {

// Ticks of noise a quarter of a second apart, each so many decibels below the first.
struct Ticking {
    TempFolder folder;
    TempFolder cache_folder;
    std::shared_ptr<DecodeCache> cache = std::make_shared<DecodeCache>(cache_folder.path());
    std::filesystem::path file;
    Project project{folder.path() / "Song", 8, MediaServices{.cache = cache}};
    TrackId track = project.add_audio_track("Audio");
    ClipId clip{};

    Ticking()
    {
        std::vector<float> sound(48'000);
        std::mt19937 random(3);
        for (const auto& [at, level] : {std::pair{0U, 0.8}, {12'000U, 0.25}, {24'000U, 0.8},
                                        {36'000U, 0.004}}) {
            for (std::size_t i = 0; i < 2'000; ++i) {
                const double noise = static_cast<double>(random()) / 2'147'483'647.5 - 1.0;
                sound[at + i] =
                    static_cast<float>(level * noise * std::exp(-static_cast<double>(i) / 400.0));
            }
        }
        file = folder.write("ticks.wav", float_wav_file(48'000, {sound}));
        clip = project.import_audio_clip(track, 0, file).id;
        wait(project);
    }
    [[nodiscard]] static const AudioClip& clip_of(const Project& of)
    {
        return *of.tracks()[0].slots[0].clip.audio();
    }
    static void wait(const Project& of)
    {
        for (int n = 0; n < 10'000 && !clip_of(of).found_transients->complete(); ++n) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        REQUIRE(clip_of(of).found_transients->complete());
    }
    [[nodiscard]] std::vector<std::size_t> all() const { return transients_of(clip_of(project)); }
};

// Within 2 ms each.
bool about(const std::vector<std::size_t>& a, const std::vector<std::size_t>& b)
{
    return std::ranges::equal(a, b, [](std::size_t x, std::size_t y) {
        return (x > y ? x - y : y - x) <= 96;
    });
}

} // namespace

TEST_CASE("The Sensitivity says how weak a transient may be", "[engine][AUD-51][AUD-53]")
{
    Ticking rig;
    CHECK(about(rig.all(), {0, 12'000, 24'000}));
    rig.project.set_transient_sensitivity(rig.clip, 1.0);
    CHECK(about(rig.all(), {0, 12'000, 24'000, 36'000}));
    rig.project.set_transient_sensitivity(rig.clip, 0.08);
    CHECK(about(rig.all(), {0, 24'000}));
    rig.project.set_transient_sensitivity(rig.clip, 0.0);
    CHECK(rig.all().size() <= 1);
    CHECK_THROWS_AS(rig.project.set_transient_sensitivity(rig.clip, 1.1), std::invalid_argument);
}

TEST_CASE("Transients are added, moved and removed, and saved with the clip",
          "[engine][AUD-53][PRJ-3]")
{
    Ticking rig;
    const ProjectSnapshot before = rig.project.snapshot();
    rig.project.add_transient(rig.clip, 30'000);
    rig.project.add_transient(rig.clip, 30'010); // there is one
    CHECK(about(rig.all(), {0, 12'000, 24'000, 30'000}));
    rig.project.remove_transient(rig.clip, rig.all()[1]);
    CHECK(about(rig.all(), {0, 24'000, 30'000}));
    rig.project.move_transient(rig.clip, rig.all()[1], 25'000);
    CHECK(rig.all()[1] == 25'000);
    // A little beside where it was found is a place too.
    rig.project.move_transient(rig.clip, 25'000, 24'040);
    CHECK(rig.all()[1] == 24'040);
    CHECK(rig.all().size() == 3);
    CHECK_THROWS_AS(rig.project.remove_transient(rig.clip, 40'000), std::invalid_argument);
    CHECK_THROWS_AS(rig.project.move_transient(rig.clip, 30'000, 48'000), std::invalid_argument);
    CHECK(rig.all().size() == 3);
    // What was removed stays away at every Sensitivity.
    rig.project.set_transient_sensitivity(rig.clip, 1.0);
    CHECK(about(rig.all(), {0, 24'040, 30'000, 36'000}));

    save_project(rig.project);
    const Project opened =
        open_project(rig.project.folder(), MediaServices{.cache = rig.cache});
    Ticking::wait(opened);
    CHECK(transients_of(Ticking::clip_of(opened)) == rig.all());
    CHECK(Ticking::clip_of(opened).transient_sensitivity == 1.0);

    // Backwards they are at the same moments of the sound.
    const std::vector<std::size_t> forwards = rig.all();
    rig.project.reverse_clip(rig.clip);
    std::vector<std::size_t> turned = rig.all();
    std::ranges::reverse(turned);
    for (std::size_t& frame : turned) {
        frame = 48'000 - frame;
    }
    CHECK(about(turned, forwards));
    rig.project.add_transient(rig.clip, 6'000);
    rig.project.reverse_clip(rig.clip);
    const std::vector<std::size_t> now = rig.all();
    CHECK(std::ranges::find(now, 42'000U) != now.end());

    rig.project.restore(before);
    CHECK(about(rig.all(), {0, 12'000, 24'000}));
}

TEST_CASE("The transients of a file seen before come from the cache", "[engine][AUD-51][AUD-3]")
{
    Ticking rig;
    const std::string hash = DecodeCache::content_hash(rig.file);
    FoundTransients kept;
    for (int n = 0; n < 10'000 && !rig.cache->load_transients(hash, kept); ++n) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE(kept.complete());
    CHECK(std::ranges::equal(kept.all(), Ticking::clip_of(rig.project).found_transients->all()));

    // Others in their place, to see that they are not looked for again.
    FoundTransients marked;
    marked.set({{.frame = 123, .strength_db = -1.0F}});
    rig.cache->store_transients(hash, marked);
    Project second{rig.folder.path() / "Second", 8, MediaServices{.cache = rig.cache}};
    const TrackId track = second.add_audio_track("Audio");
    (void)second.import_audio_clip(track, 0, rig.file);
    Ticking::wait(second);
    CHECK(transients_of(Ticking::clip_of(second)) == std::vector<std::size_t>{123});
}

TEST_CASE("A clip does not wait for its transients", "[engine][AUD-51]")
{
    TempFolder folder;
    TempFolder cache;
    const auto worker = std::make_shared<BackgroundWorker>();
    std::atomic<bool> go{false};
    worker->post([&go] {
        while (!go) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    Project project{folder.path() / "Song", 8,
                    MediaServices{.cache = std::make_shared<DecodeCache>(cache.path()),
                                  .worker = worker}};
    const TrackId track = project.add_audio_track("Audio");
    const auto file = folder.write(
        "tone.wav", float_wav_file(48'000, {std::vector<float>(4'800, 0.5F)}));
    const ClipId clip = project.import_audio_clip(track, 0, file).id;
    const AudioClip& there = *project.tracks()[0].slots[0].clip.audio();
    CHECK(there.audio->frames() == 4'800);
    CHECK_FALSE(there.found_transients->complete());
    CHECK(transients_of(there).empty());
    project.add_transient(clip, 100); // the user need not wait either
    CHECK(transients_of(there) == std::vector<std::size_t>{100});
    go = true;
}
