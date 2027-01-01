// SPDX-License-Identifier: AGPL-3.0-or-later

// Notes that play by chance, are repeated, or are one of a group (NOTE-6, NOTE-7).

#include "../../engine/src/note_odds.hpp"
#include "../support/device.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/consolidate.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/note_tools.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::set_midi_outputs;
using evenflow::test::TempFolder;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;
constexpr int passes = 10'000;

std::uint64_t pass(int n)
{
    return ClipPass{.clip = 7, .began = n * bar}.place();
}

struct Rig {
    explicit Rig(std::uint32_t block = 64)
        : device(engine, {.sample_rate = 48000.0,
                          .max_block_frames = block,
                          .input_channels = 0,
                          .output_channels = 2,
                          .midi_output_ports = 1})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        project.set_track_midi_output(track, MidiOutputTarget{.port = "Synth", .channel = 1});
        set_midi_outputs(engine, {{"Synth"}});
        MidiClip& clip = made;
        clip.name = "Odds";
        clip.length = quarter;
        clip.notes = {{.pitch = 60, .start = 0, .length = 40000, .chance = 50},
                      {.pitch = 64, .start = 0, .length = 40000, .velocity = 40,
                       .velocity_spread = 60, .repeats = 4},
                      {.pitch = 67, .start = 100, .length = 40000, .chance = 30, .group = 1},
                      {.pitch = 69, .start = 100, .length = 40000, .chance = 10, .group = 1}};
    }
    ~Rig() { device.stop(); }

    // Note ons: frame since `from`, pitch, velocity.
    using Ons = std::vector<std::tuple<std::uint64_t, int, int>>;
    Ons heard_since(std::uint64_t from, std::uint64_t less = 0) const
    {
        Ons ons;
        for (const auto& event : device.midi_events(0)) {
            if (event.message.is_note_on() && event.frame >= from) {
                ons.emplace_back(event.frame - less, event.message.data1, event.message.data2);
            }
        }
        return ons;
    }

    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_midi_track("Keys");
    MidiClip made;
    Engine engine;
    LoopbackDevice device;
};

} // namespace

TEST_CASE("Of 10 000 passes a note plays in the share that is set, and of a group one by weight",
          "[engine][NOTE-6][NOTE-7][acceptance]")
{
    for (const int chance : {0, 10, 50, 75, 99, 100}) {
        const std::vector<MidiNote> notes{
            {.pitch = 60, .start = 100, .chance = static_cast<std::uint8_t>(chance)},
            {.pitch = 61, .start = 100, .chance = 50}};
        const PlayedNotes played = played_notes(notes, 0, bar);
        int first = 0;
        int both = 0;
        for (int n = 0; n < passes; ++n) {
            const bool plays_now = plays(played.odds[0], pass(n));
            first += plays_now ? 1 : 0;
            both += plays_now && plays(played.odds[1], pass(n)) ? 1 : 0;
        }
        CHECK(std::abs(first - chance * passes / 100) <= passes / 50);
        CHECK(std::abs(both - chance * passes / 200) <= passes / 50); // each for itself
        CHECK((chance > 0 || first == 0));
        CHECK((chance < 100 || first == passes));
    }

    const std::vector<MidiNote> group{{.pitch = 60, .start = 0, .chance = 60, .group = 4},
                                      {.pitch = 61, .start = 0, .chance = 0, .group = 4},
                                      {.pitch = 62, .start = 9, .chance = 30, .group = 4},
                                      {.pitch = 63, .start = 9, .chance = 30, .group = 4},
                                      // Not in what plays, so it takes no pass from the others.
                                      {.pitch = 64, .start = bar, .chance = 100, .group = 4}};
    const PlayedNotes played = played_notes(group, 0, bar);
    std::array<int, 4> times{};
    for (int n = 0; n < passes; ++n) {
        int together = 0;
        for (std::size_t each = 0; each < times.size(); ++each) {
            if (plays(played.odds[each], pass(n))) {
                ++times[each];
                ++together;
            }
        }
        CHECK(together == 1);
    }
    CHECK(times[1] == 0);
    CHECK(std::abs(times[0] - passes / 2) <= passes / 50);
    CHECK(std::abs(times[2] - passes / 4) <= passes / 50);
}

TEST_CASE("A note is repeated within its length, each time with a velocity of its own",
          "[engine][NOTE-6]")
{
    const std::vector<MidiNote> notes{
        {.pitch = 60, .start = 10, .length = 100, .velocity_spread = 20, .repeats = 3},
        {.pitch = 62, .start = 50, .length = 2, .repeats = 16}};
    const PlayedNotes played = played_notes(notes, 0, bar);
    REQUIRE(played.notes.size() == 5); // none is shorter than a tick
    CHECK(valid_notes(played.notes));
    CHECK(played.notes[0].length == 33);
    CHECK(played.notes[1].start == 43);
    CHECK(played.notes.back().end() == 110);
    std::set<int> added;
    bool differ = false;
    for (int n = 0; n < passes; ++n) {
        const int first = velocity_drawn(played.odds[0], pass(n));
        added.insert(first);
        differ = differ || first != velocity_drawn(played.odds[1], pass(n));
    }
    CHECK(differ);
    CHECK(added.size() == 21);
    CHECK(*added.begin() == 0);
    CHECK(*added.rbegin() == 20);
    CHECK(played_notes(std::vector<MidiNote>{{}, {.pitch = 61}}, 0, bar).odds.empty());
}

TEST_CASE("Played again from the start the same notes are heard, whatever the size of a block",
          "[engine][NOTE-6][NOTE-7][NEXT-14][acceptance][scenario-68]")
{
    constexpr int times_through = 100;
    constexpr std::size_t frames = times_through * 24000; // at 120 BPM
    std::vector<Rig::Ons> all;
    for (const std::uint32_t block : {64U, 1000U}) {
        Rig rig(block);
        TimelineClip placed;
        placed.length = times_through * quarter;
        placed.clip = rig.made;
        rig.project.place_clip(rig.track, placed, 0);
        rig.engine.update(rig.project);
        REQUIRE(rig.engine.transport().play());
        rig.device.step(frames);
        all.push_back(rig.heard_since(0));
        const std::uint64_t again = frames;
        rig.engine.transport().stop();
        rig.device.step(block);
        REQUIRE(rig.engine.transport().locate(0));
        REQUIRE(rig.engine.transport().play());
        rig.device.step(frames);
        const Rig::Ons second = rig.heard_since(again + block, again + block);
        CHECK(second == all.back());
    }
    CHECK(all[0] == all[1]);
    // Not all passes are alike, and each has one of the group.
    std::array<int, 128> times{};
    for (const auto& [frame, pitch, velocity] : all[0]) {
        ++times[static_cast<std::size_t>(pitch)];
    }
    CHECK(times[60] > 35); // half of them, by chance
    CHECK(times[60] < 65);
    CHECK(times[64] == 4 * times_through);
    CHECK(times[67] + times[69] == times_through);
    CHECK(times[67] > 60); // three in four
    CHECK(times[67] < 90);
}

TEST_CASE("Chances, repeats and groups are kept in the document, and when clips are joined",
          "[engine][NOTE-6][NOTE-7][PRJ-2]")
{
    Rig rig;
    TimelineClip mine;
    mine.clip = rig.made;
    mine.length = 2 * quarter;
    rig.project.place_clip(rig.track, mine, 0);
    const Project read =
        read_project_document(project_document(rig.project), rig.folder.path());
    CHECK(read.track(rig.track).timeline.front().clip.midi()->notes == rig.made.notes);

    // Both passes choose for themselves.
    const TimelineClip joined =
        consolidated_notes(rig.project, {.track = rig.track, .from = 0, .to = 2 * quarter});
    const auto& made = joined.clip.midi()->notes;
    REQUIRE(made.size() == 8);
    CHECK(made[0].chance == 50);
    CHECK(made[1].repeats == 4);
    CHECK(made[2].group == made[3].group);
    CHECK(made[6].group == made[7].group);
    CHECK(made[2].group != made[6].group);
}

TEST_CASE("Notes are put in a new group, and out of it", "[engine][NOTE-7]")
{
    const std::vector<MidiNote> notes{{.pitch = 60, .group = 1}, {.pitch = 61}, {.pitch = 62}};
    const std::vector<std::size_t> chosen{1, 2};
    const auto grouped = group_notes(notes, chosen, true).notes;
    CHECK(grouped[0].group == 1);
    CHECK(grouped[1].group == 2);
    CHECK(grouped[2].group == 2);
    CHECK(group_notes(grouped, chosen, false).notes == notes);
    CHECK(set_chance(notes, chosen, 130).notes[1].chance == 100);
    CHECK(set_repeats(notes, chosen, 0).notes[1].repeats == 1);
    CHECK(set_velocity_spread(notes, chosen, 30).notes[2].velocity_spread == 30);
}
