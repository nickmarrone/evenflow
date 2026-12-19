// SPDX-License-Identifier: AGPL-3.0-or-later

// A step sequencer's steps and how it runs through them (SEQ-1 to SEQ-6): its
// directions, glide and randomness, synced to the transport or running freely.

#include "wav_writer.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/step_sequencer.hpp>
#include <evenflow/engine/step_sequencer_player.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using evenflow::test::TempFolder;

namespace {

// Four steps, each its number over ten, so that the value says which it is.
StepSequencer four()
{
    StepSequencer sequencer;
    sequencer.count = 4;
    for (int n = 0; n < 4; ++n) {
        sequencer.steps[static_cast<std::size_t>(n)] = 0.1 * n;
    }
    return sequencer;
}

std::vector<int> order(const StepSequencer& sequencer, std::uint64_t played,
                       std::uint64_t seed = 0)
{
    std::vector<int> all;
    for (std::uint64_t n = 0; n < played; ++n) {
        all.push_back(step_played(sequencer, n, seed));
    }
    return all;
}

constexpr double frame_seconds = 1.0 / 48000.0;
// At 120 BPM and 48 kHz.
constexpr double tempo_ticks_per_frame = 3.36;
// A 1/16 note at 120 BPM is 6000 frames.
constexpr std::size_t sixteenth = 6000;

struct At {
    double tick = 0.0;
    bool playing = false;
    bool starts = false;
    double ticks_per_frame = tempo_ticks_per_frame;
};

ModulationTime time_at(const At& at)
{
    return {.seconds_per_frame = frame_seconds,
            .ticks_per_frame = at.ticks_per_frame,
            .tick = static_cast<Tick>(std::floor(at.tick)),
            .into_tick = at.tick - std::floor(at.tick),
            .playing = at.playing,
            .starts = at.starts};
}

// Runs `frames` frames, in blocks of 64, from `at`; `at` moves on with them.
std::vector<double> run(StepSequencerPlayer& player, std::size_t frames, At& at)
{
    std::vector<double> all;
    while (all.size() < frames) {
        player.start_block(time_at(at));
        const std::size_t count = std::min<std::size_t>(64, frames - all.size());
        for (std::size_t n = 0; n < count; ++n) {
            all.push_back(player.next());
        }
        if (at.playing) {
            at.tick += at.ticks_per_frame * static_cast<double>(count);
        }
        at.starts = false;
    }
    return all;
}

} // namespace

TEST_CASE("A step sequencer starts with eight steps at zero, synced to 1/16 notes",
          "[engine][SEQ-1][SEQ-2]")
{
    Project project("sequencer-test", 1);
    const TrackId bass = project.add_midi_track("Bass");
    const Modulator& own = project.modulator(project.add_step_sequencer());
    CHECK(own.name == "Project Sequencer 1");
    REQUIRE(own.step_sequencer() != nullptr);
    CHECK(own.lfo() == nullptr);
    CHECK(own.envelope() == nullptr);
    CHECK(own.trigger.kind == TriggerKind::transport);
    const StepSequencer& settings = *own.step_sequencer();
    CHECK(settings.count == 8);
    CHECK(settings.synced);
    CHECK(settings.length == LfoCycle{.bars = 0, .note = 16});
    CHECK(settings.steps == std::array<double, StepSequencer::max_steps>{});
    CHECK(settings.direction == StepDirection::forward);
    CHECK(settings.glide == 0.0);
    CHECK(settings.randomness == 0.0);
    const Modulator& on_track = project.modulator(project.add_step_sequencer(bass));
    CHECK(on_track.name == "Sequencer 1");
    CHECK(on_track.trigger.kind == TriggerKind::transport);
}

TEST_CASE("A step sequencer's settings are checked", "[engine][SEQ-1][SEQ-2][SEQ-4][SEQ-5]")
{
    StepSequencer sequencer;
    CHECK_NOTHROW(check_settings(sequencer));
    const auto refused = [](StepSequencer broken) {
        CHECK_THROWS_AS(check_settings(broken), std::invalid_argument);
    };
    StepSequencer changed = sequencer;
    changed.count = 0;
    refused(changed);
    changed.count = 65;
    refused(changed);
    changed = sequencer;
    changed.steps[3] = 1.5;
    refused(changed);
    changed = sequencer;
    changed.rate_hz = 41.0;
    refused(changed);
    changed.rate_hz = 0.005;
    refused(changed);
    changed = sequencer;
    changed.glide = 1.5;
    refused(changed);
    changed = sequencer;
    changed.randomness = -0.1;
    refused(changed);
}

TEST_CASE("A step sequencer plays its steps forward, backward, there and back, or at random",
          "[engine][SEQ-4]")
{
    StepSequencer sequencer = four();
    CHECK(order(sequencer, 9) == std::vector<int>{0, 1, 2, 3, 0, 1, 2, 3, 0});
    sequencer.direction = StepDirection::backward;
    CHECK(order(sequencer, 9) == std::vector<int>{3, 2, 1, 0, 3, 2, 1, 0, 3});
    sequencer.direction = StepDirection::there_and_back;
    CHECK(order(sequencer, 9) == std::vector<int>{0, 1, 2, 3, 2, 1, 0, 1, 2});
    sequencer.count = 1;
    CHECK(order(sequencer, 3) == std::vector<int>{0, 0, 0});

    sequencer = four();
    sequencer.direction = StepDirection::random_order;
    const std::vector<int> random = order(sequencer, 400);
    std::vector<int> times(4, 0);
    for (const int each : random) {
        REQUIRE(each >= 0);
        REQUIRE(each < 4);
        ++times[static_cast<std::size_t>(each)];
    }
    for (const int each : times) {
        CHECK(each > 60); // every step is played, about as often
    }
    // The same order each time from the start, and another with another seed.
    CHECK(order(sequencer, 400) == random);
    CHECK(order(sequencer, 400, 7) != random);
}

TEST_CASE("Glide moves from one step to the next in a straight line", "[engine][SEQ-5]")
{
    StepSequencer sequencer = four();
    CHECK(step_output(sequencer, 2, 0.0, 0) == 0.2);
    CHECK(step_output(sequencer, 2, 0.9, 0) == 0.2);
    sequencer.glide = 0.5;
    CHECK(step_output(sequencer, 2, 0.0, 0) == Approx(0.1));
    CHECK(step_output(sequencer, 2, 0.25, 0) == Approx(0.15));
    CHECK(step_output(sequencer, 2, 0.5, 0) == Approx(0.2));
    CHECK(step_output(sequencer, 2, 0.9, 0) == Approx(0.2));
    // From the last step to the first when it goes round again.
    CHECK(step_output(sequencer, 4, 0.25, 0) == Approx(0.15));
    // The first of all has nothing to come from.
    CHECK(step_output(sequencer, 0, 0.0, 0) == 0.0);
}

TEST_CASE("Randomness moves each step towards a random value that repeats",
          "[engine][SEQ-5][SEQ-6]")
{
    StepSequencer sequencer = four();
    sequencer.randomness = 1.0;
    std::vector<double> first;
    for (std::uint64_t n = 0; n < 16; ++n) {
        first.push_back(step_output(sequencer, n, 0.0, 3));
        CHECK(first.back() >= -1.0);
        CHECK(first.back() <= 1.0);
    }
    // Not the steps' own values, nor the same for each time round.
    CHECK(first[1] != Approx(0.1));
    CHECK(first[1] != first[5]);
    for (std::uint64_t n = 0; n < 16; ++n) {
        CHECK(step_output(sequencer, n, 0.0, 3) == first[n]);
    }
    // Half way: half way between its own value and the random one.
    sequencer.randomness = 0.5;
    CHECK(step_output(sequencer, 1, 0.0, 3) == Approx(0.5 * (0.1 + first[1])));
}

TEST_CASE("A synced step sequencer follows the song, through stops and tempo changes",
          "[engine][SEQ-2][SEQ-3]")
{
    StepSequencerPlayer player(four());
    At at{.playing = true, .starts = true};
    const std::vector<double> played = run(player, 5 * sixteenth, at);
    for (std::size_t n = 0; n < played.size(); ++n) {
        if (n % sixteenth == 0) {
            continue; // where rounding may still say the step before
        }
        INFO("frame " << n);
        REQUIRE(played[n] == Approx(0.1 * static_cast<double>((n / sixteenth) % 4)));
    }
    // Stopped, it stands where the transport does.
    at.playing = false;
    const std::vector<double> stopped = run(player, 1000, at);
    CHECK(stopped.front() == Approx(0.1));
    CHECK(stopped.back() == Approx(0.1));
    // Twice as fast, it moves on twice as fast, from where the song is.
    at.playing = true;
    at.ticks_per_frame = 2.0 * tempo_ticks_per_frame;
    const std::vector<double> faster = run(player, sixteenth, at);
    CHECK(faster.front() == Approx(0.1));
    CHECK(faster[sixteenth / 2 - 1] == Approx(0.1));
    CHECK(faster[sixteenth / 2 + 1] == Approx(0.2));

    // Put somewhere else in the song (by a locate, or by MIDI clock), it is where
    // the song is there.
    At elsewhere{.tick = 11.0 * 20160.0, .playing = true};
    const std::vector<double> there = run(player, 10, elsewhere);
    CHECK(there.front() == Approx(0.3));
    // A retrigger does not move it.
    player.retrigger();
    CHECK(run(player, 10, elsewhere).front() == Approx(0.3));
}

TEST_CASE("A free step sequencer runs at its rate, from its start and its trigger",
          "[engine][SEQ-2][SEQ-3]")
{
    StepSequencer sequencer = four();
    sequencer.synced = false;
    sequencer.rate_hz = 10.0; // 4800 frames a step
    StepSequencerPlayer player(sequencer);
    At at{};
    const std::vector<double> played = run(player, 3 * 4800, at);
    CHECK(played[4799] == Approx(0.0));
    CHECK(played[4801] == Approx(0.1));
    CHECK(played[2 * 4800 + 1] == Approx(0.2));
    player.retrigger();
    CHECK(run(player, 10, at).front() == Approx(0.0));
    (void)run(player, 5000, at);
    at.playing = true;
    at.starts = true;
    CHECK(run(player, 10, at).front() == Approx(0.0));
}

TEST_CASE("An edit lets a step sequencer go on from where it is", "[engine][SEQ-1][MOD-19]")
{
    StepSequencer sequencer = four();
    sequencer.synced = false;
    sequencer.rate_hz = 10.0;
    StepSequencerPlayer player(sequencer);
    At at{};
    (void)run(player, 4800 + 100, at);
    StepSequencer changed = sequencer;
    changed.steps[1] = -0.5;
    StepSequencerPlayer after(changed);
    after.take_over_from(player);
    CHECK(run(after, 10, at).front() == Approx(-0.5));
}

TEST_CASE("A step sequencer is saved and opened, its steps up to its count",
          "[engine][SEQ-1][SEQ-7][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId bass = project.add_midi_track("Bass");
    Modulator changed = project.modulator(project.add_step_sequencer(bass));
    StepSequencer settings = four();
    settings.steps[1] = -0.75;
    settings.steps[3] = 0.5;
    settings.synced = false;
    settings.rate_hz = 2.5;
    settings.direction = StepDirection::there_and_back;
    settings.glide = 0.25;
    settings.randomness = 0.5;
    changed.kind = settings;
    project.set_modulator(changed);

    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"("kind": "step_sequencer")"));
    CHECK_THAT(document, ContainsSubstring(R"("steps": [0, -0.75, 0.2)"));
    CHECK_THAT(document, ContainsSubstring(R"("direction": "there_and_back")"));
    CHECK(document.find(R"("trigger": "transport")") == std::string::npos);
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
    refused(R"("steps": [0, -0.75)", R"("steps": [0, -1.75)");
    refused(R"("steps": [0, -0.75, 0.2, 0.5])", R"("steps": [])");
    refused(R"("direction": "there_and_back")", R"("direction": "sideways")");
    refused(R"("glide": 0.25)", R"("glide": 2)");
    refused(R"("kind": "step_sequencer")", R"("kind": "sequence")");
}
