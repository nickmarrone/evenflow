// SPDX-License-Identifier: AGPL-3.0-or-later

// The random Modulator (RND-1 to RND-8): how each Character moves, synced to the
// transport or running freely, and what stays the same when it is played again.

#include "wav_writer.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/random_modulator.hpp>
#include <evenflow/engine/random_player.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using evenflow::test::TempFolder;

namespace {

constexpr double frame_seconds = 1.0 / 48000.0;
constexpr std::size_t fade = 240;
// A 1/16 note at 120 BPM.
constexpr std::size_t sixteenth = 6000;
constexpr LfoCycle sixteenth_note{.bars = 0, .note = 16};

struct At {
    double tick = 0.0;
    bool playing = false;
    bool starts = false;
    double ticks_per_frame = 3.36; // at 120 BPM
};

// Runs `frames` frames, in blocks of 64, from `at`; `at` moves on with them.
std::vector<double> run(RandomPlayer& player, std::size_t frames, At& at)
{
    std::vector<double> all(frames);
    for (std::size_t from = 0; from < frames; from += 64) {
        const std::size_t count = std::min<std::size_t>(64, frames - from);
        player.start_block({.seconds_per_frame = frame_seconds,
                            .ticks_per_frame = at.ticks_per_frame,
                            .tick = static_cast<Tick>(std::floor(at.tick)),
                            .into_tick = at.tick - std::floor(at.tick),
                            .playing = at.playing,
                            .starts = at.starts},
                           fade);
        player.run({all.data() + from, count});
        if (at.playing) {
            at.tick += at.ticks_per_frame * static_cast<double>(count);
        }
        at.starts = false;
    }
    return all;
}

RandomModulator with(RandomCharacter character)
{
    return {.character = character, .length = sixteenth_note};
}

// From the start of the song.
std::vector<double> from_start(const RandomModulator& settings, std::size_t frames,
                               std::uint64_t seed = 1)
{
    RandomPlayer player(settings, TimeSignature{}.ticks_per_bar(), seed);
    At at{.playing = true, .starts = true};
    return run(player, frames, at);
}

double largest_step(const std::vector<double>& values, double before)
{
    double largest = 0.0;
    for (const double value : values) {
        largest = std::max(largest, std::abs(value - before));
        before = value;
    }
    return largest;
}

double largest_step(const std::vector<double>& values)
{
    return largest_step(values, values.front());
}

bool within_range(const std::vector<double>& values)
{
    return std::ranges::all_of(values, [](double v) { return v >= -1.0 && v <= 1.0; });
}

// The most that a smooth motion goes in a frame: 1.5 times a straight line's, over the
// whole range.
constexpr double smooth_step = 1.5 * 2.0 / static_cast<double>(sixteenth);

} // namespace

TEST_CASE("A random Modulator starts drifting, synced to 1/2 notes", "[engine][RND-1][RND-2]")
{
    Project project("random-test", 1);
    const TrackId bass = project.add_midi_track("Bass");
    const Modulator& own = project.modulator(project.add_random());
    CHECK(own.name == "Project Random 1");
    CHECK_FALSE(own.unipolar());
    REQUIRE(own.random() != nullptr);
    CHECK(own.lfo() == nullptr);
    const RandomModulator settings = *own.random();
    CHECK(settings.character == RandomCharacter::drift);
    CHECK(settings.synced);
    CHECK(settings.length == LfoCycle{.bars = 0, .note = 2});
    CHECK(settings.glide == 0.0);
    CHECK(settings.step_size == 0.25);
    CHECK(own.trigger.kind == TriggerKind::transport);
    CHECK(project.modulator(project.add_random(bass)).name == "Random 1");
}

TEST_CASE("A random Modulator's settings are checked and set by modulation",
          "[engine][RND-2][RND-3][RND-4][MOD-19]")
{
    const auto refused = [](RandomModulator broken) {
        CHECK_THROWS_AS(check_settings(broken), std::invalid_argument);
    };
    CHECK_NOTHROW(check_settings(RandomModulator{}));
    refused({.rate_hz = 0.009});
    refused({.rate_hz = 20.1});
    refused({.glide = 1.1});
    refused({.step_size = 0.0});
    refused({.step_size = 1.1});
    refused({.sequence = -1});

    Modulator modulator{.name = "Random 1", .kind = RandomModulator{}};
    REQUIRE(modulator_settings(modulator.kind).size() == RandomSetting::count);
    for (std::size_t n = 2; n < RandomSetting::count; ++n) {
        CAPTURE(n);
        const EffectSetting& setting = modulator_settings(modulator.kind)[n];
        CHECK(modulator_setting(modulator, n) == Approx(setting.initial));
        set_modulator_setting(*modulator.random(), n, 1.0e9);
        CHECK(modulator_setting(modulator, n) == Approx(setting.max));
        set_modulator_setting(*modulator.random(), n, std::numeric_limits<double>::quiet_NaN());
        CHECK(modulator_setting(modulator, n) == Approx(setting.min));
    }
}

TEST_CASE("Drift goes on a curve from one random value to the next", "[engine][RND-1]")
{
    const auto values = from_start(with(RandomCharacter::drift), 64 * sixteenth);
    CHECK(within_range(values));
    CHECK(largest_step(values) <= smooth_step);
    // Without a corner: its slope hardly changes from a frame to the next.
    double bend = 0.0;
    for (std::size_t n = 2; n < values.size(); ++n) {
        bend = std::max(bend, std::abs(values[n] - 2.0 * values[n - 1] + values[n - 2]));
    }
    CHECK(bend < 2.0e-6);
    // It gets about, and never plays the same step twice.
    CHECK(*std::ranges::max_element(values) > 0.8);
    CHECK(*std::ranges::min_element(values) < -0.8);
    std::vector<double> ends;
    for (std::size_t n = 0; n < values.size(); n += sixteenth) {
        ends.push_back(values[n]);
    }
    std::ranges::sort(ends);
    CHECK(std::ranges::adjacent_find(ends) == ends.end());
}

TEST_CASE("Wander keeps each value near the one before, and turns back at the ends",
          "[engine][RND-1][RND-4]")
{
    RandomModulator settings = with(RandomCharacter::wander);
    for (const double size : {0.01, 0.25, 1.0}) {
        CAPTURE(size);
        settings.step_size = size;
        const auto values = from_start(settings, 200 * sixteenth);
        CHECK(within_range(values));
        CHECK(largest_step(values) <= smooth_step * std::max(size, 0.02));
        int at_an_end = 0;
        for (std::size_t n = sixteenth; n < values.size(); n += sixteenth) {
            CHECK(std::abs(values[n] - values[n - sixteenth]) <= 2.0 * size + 1.0e-6);
            at_an_end += std::abs(values[n]) > 0.999 ? 1 : 0;
        }
        CHECK(at_an_end < 5);
    }
}

TEST_CASE("Turbulence is faster than Drift, and stays within the range", "[engine][RND-1]")
{
    const auto drift = from_start(with(RandomCharacter::drift), 100 * sixteenth);
    const auto turbulence = from_start(with(RandomCharacter::turbulence), 100 * sixteenth);
    CHECK(within_range(turbulence));
    CHECK(largest_step(turbulence) <= 4.0 * smooth_step);
    const auto turns = [](const std::vector<double>& values) {
        int count = 0;
        for (std::size_t n = 2; n < values.size(); ++n) {
            count += (values[n] - values[n - 1]) * (values[n - 1] - values[n - 2]) < 0.0 ? 1 : 0;
        }
        return count;
    };
    CHECK(turns(turbulence) > 3 * turns(drift));
}

TEST_CASE("Hold keeps a value for each step, and Glide goes to it in a straight line",
          "[engine][RND-1][RND-3]")
{
    RandomModulator settings = with(RandomCharacter::hold);
    const auto held = from_start(settings, 4 * sixteenth);
    for (std::size_t step = 0; step < 4; ++step) {
        CHECK(held[step * sixteenth] == held[(step + 1) * sixteenth - 1]);
    }
    CHECK(held[0] != held[sixteenth]);
    settings.glide = 0.5;
    const auto glided = from_start(settings, 4 * sixteenth);
    CHECK(glided[10] == held[10]); // nothing before it to come from
    CHECK(glided[sixteenth + sixteenth / 4]
          == Approx(0.5 * (held[0] + held[sixteenth])).margin(1e-3));
    CHECK(glided[2 * sixteenth - 1] == held[2 * sixteenth - 1]);
    // The others are smooth already.
    RandomModulator drift = with(RandomCharacter::drift);
    const auto plain = from_start(drift, 2 * sixteenth);
    drift.glide = 0.5;
    CHECK(from_start(drift, 2 * sixteenth) == plain);
}

TEST_CASE("A random Modulator plays the same again, and each has its own sequence",
          "[engine][RND-5][RND-8]")
{
    for (const auto& word : random_character_words) {
        CAPTURE(word.word);
        RandomModulator settings = with(word.value);
        const auto first = from_start(settings, 4 * sixteenth);
        CHECK(from_start(settings, 4 * sixteenth) == first);
        // Another Modulator, such as a copy.
        CHECK(from_start(settings, 4 * sixteenth, 2) != first);
        // Reseeded, and with the old sequence back.
        settings.sequence = 7;
        const auto reseeded = from_start(settings, 4 * sixteenth);
        CHECK(reseeded.front() != first.front());
        CHECK(reseeded != first);
        settings.sequence = 0;
        CHECK(from_start(settings, 4 * sixteenth) == first);

        // Stopped, and played from the start again.
        RandomPlayer player(settings, TimeSignature{}.ticks_per_bar(), 1);
        At at{.playing = true, .starts = true};
        (void)run(player, 5000, at);
        at.playing = false;
        const auto standing = run(player, 1000, at);
        CHECK(largest_step(standing) == Approx(0.0).margin(1e-9));
        at = {.playing = true, .starts = true};
        CHECK(run(player, 4 * sixteenth, at) == first);
    }
}

TEST_CASE("Synced, a place in the song has the same value; Wander goes on from its own",
          "[engine][RND-6][RND-7]")
{
    for (const auto& word : random_character_words) {
        CAPTURE(word.word);
        const RandomModulator settings = with(word.value);
        const auto song = from_start(settings, 8 * sixteenth);
        RandomPlayer player(settings, TimeSignature{}.ticks_per_bar(), 1);
        At at{.playing = true, .starts = true};
        const auto before = run(player, 64 * 40, at);
        // To the sixth step.
        at.tick = 3.36 * static_cast<double>(5 * sixteenth);
        const auto after = run(player, 2 * sixteenth, at);
        // Up to the next step, where Hold jumps of its own accord.
        const std::vector<double> arriving(after.begin(), after.begin() + sixteenth - 10);
        CHECK(largest_step(arriving, before.back()) < 0.02);
        if (word.value == RandomCharacter::wander) {
            CHECK(after.front() == Approx(before.back()).margin(1e-3));
            CHECK(after[sixteenth - 100] == Approx(before.back()).margin(1e-3));
            CHECK(after.back() != after.front());
        } else {
            for (std::size_t n = 2 * fade; n < after.size(); n += 97) {
                CHECK(after[n] == Approx(song[5 * sixteenth + n]).margin(1e-5));
            }
        }
    }
}

TEST_CASE("Free, a random Modulator runs at its rate from its trigger", "[engine][RND-2][RND-6]")
{
    for (const auto& word : random_character_words) {
        CAPTURE(word.word);
        RandomModulator settings = with(word.value);
        settings.synced = false;
        settings.rate_hz = 8.0; // a step is 6000 frames, as a 1/16 note is
        RandomPlayer player(settings, TimeSignature{}.ticks_per_bar(), 1);
        At at; // the transport stands still
        const auto first = run(player, 3 * sixteenth, at);
        const auto synced = from_start(with(word.value), 3 * sixteenth);
        for (std::size_t n = 50; n < first.size(); n += 97) {
            CHECK(first[n] == Approx(synced[n]).margin(1e-5));
        }
        player.retrigger();
        CHECK(run(player, 3 * sixteenth, at) == first);
    }
}

TEST_CASE("Edits and modulation change a random Modulator without a click",
          "[engine][RND-7][RND-8][MOD-19]")
{
    struct Change {
        const char* name;
        RandomModulator to;
    };
    for (const auto& word : random_character_words) {
        const RandomModulator from = with(word.value);
        std::vector<Change> changes;
        for (const auto& other : random_character_words) {
            changes.push_back({"character", with(other.value)});
        }
        const auto changed = [&](const char* name, auto&& set) {
            RandomModulator to = from;
            set(to);
            changes.push_back({name, to});
        };
        changed("glide", [](RandomModulator& to) { to.glide = 0.9; });
        changed("step size", [](RandomModulator& to) { to.step_size = 1.0; });
        changed("free", [](RandomModulator& to) { to.synced = false; });
        changed("length", [](RandomModulator& to) { to.length = {.bars = 0, .note = 4}; });
        changed("reseeded", [](RandomModulator& to) { to.sequence = 3; });
        for (const Change& change : changes) {
            CAPTURE(word.word, change.name, static_cast<int>(change.to.character));
            RandomPlayer player(from, TimeSignature{}.ticks_per_bar(), 1);
            At at{.playing = true, .starts = true};
            // Into the second step, where Hold's Glide would be on its way.
            const double before = run(player, 64 * 110, at).back();
            // An edit compiles another graph.
            RandomPlayer edited(change.to, TimeSignature{}.ticks_per_bar(), 1);
            edited.take_over_from(player);
            At also = at;
            const auto after = run(edited, 2000, also);
            CHECK(largest_step(after, before) < 0.02);
            if (change.to.sequence == from.sequence) {
                // Modulation changes the one that runs.
                player.change(change.to);
                CHECK(largest_step(run(player, 2000, at), before) < 0.02);
            }
        }
    }
}

TEST_CASE("Each note's copy has a sequence of its own", "[engine][RND-5][VOX-1]")
{
    RandomModulator settings = with(RandomCharacter::drift);
    settings.synced = false;
    RandomPlayer player(settings, TimeSignature{}.ticks_per_bar(), 1);
    At at;
    player.restart(11);
    const auto first = run(player, 1000, at);
    player.restart(12);
    CHECK(run(player, 1000, at).front() != first.front());
    player.restart(11);
    CHECK(run(player, 1000, at) == first);
}

TEST_CASE("A random Modulator is saved and opened, with its sequence",
          "[engine][RND-5][RND-8][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId bass = project.add_midi_track("Bass");
    Modulator changed = project.modulator(project.add_random(bass));
    changed.kind = RandomModulator{.character = RandomCharacter::wander,
                                   .synced = false,
                                   .length = {.bars = 2},
                                   .rate_hz = 2.5,
                                   .glide = 0.25,
                                   .step_size = 0.5,
                                   .sequence = 2147483647};
    project.set_modulator(changed);
    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"("kind": "random")"));
    CHECK_THAT(document, ContainsSubstring(R"("character": "wander")"));
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.modulator(changed.id) == changed);
    CHECK(project_document(opened) == document);

    const auto refused = [&](std::string_view from, std::string_view to) {
        std::string text = document;
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        CHECK_THROWS_AS(read_project_document(text, folder.path()), ProjectFileError);
    };
    refused(R"("character": "wander")", R"("character": "lost")");
    refused(R"("step_size": 0.5)", R"("step_size": 0)");
    refused(R"("sequence": 2147483647)", R"("sequence": -1)");
}
