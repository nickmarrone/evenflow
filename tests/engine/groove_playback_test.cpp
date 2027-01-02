// SPDX-License-Identifier: AGPL-3.0-or-later

// Grooves as clips play with them, written, and in the document (GRV-3 to GRV-7).

#include "../../engine/src/note_odds.hpp"
#include "../support/device.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/consolidate.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/groove_file.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/note_tools.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <set>
#include <tuple>
#include <utility>
#include <vector>
#include <cmath>
#include <stdexcept>
#include <string>

using namespace evenflow::engine;
using evenflow::test::set_midi_outputs;
using evenflow::test::TempFolder;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick sixteenth = quarter / 4;
constexpr Tick bar = 4 * quarter;
constexpr double ticks_per_frame = static_cast<double>(quarter) / 24000.0; // at 120 BPM

// A clip of a bar of straight sixteenths, each of a pitch of its own.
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
        made.name = "Straight";
        made.length = bar;
        made.loop = true;
        for (int n = 0; n < 16; ++n) {
            made.notes.push_back({.pitch = static_cast<std::uint8_t>(40 + n),
                                  .start = n * sixteenth,
                                  .length = sixteenth / 2,
                                  .velocity = 80});
        }
    }
    ~Rig() { device.stop(); }

    ClipId place(Tick at, Tick length = bar)
    {
        TimelineClip placed;
        placed.length = length;
        placed.clip = made;
        project.place_clip(track, placed, at);
        return project.track(track).timeline.front().id();
    }
    // Plays from the start: where each note is heard, in ticks, with its pitch and velocity.
    using Ons = std::vector<std::tuple<double, int, int>>;
    Ons play(std::size_t frames)
    {
        engine.update(project);
        REQUIRE(engine.transport().play());
        device.step(frames);
        Ons ons;
        int sounding = 0;
        for (const auto& event : device.midi_events(0)) {
            if (event.message.is_note_on()) {
                ++sounding;
                ons.emplace_back(static_cast<double>(event.frame) * ticks_per_frame,
                                 event.message.data1, event.message.data2);
            } else if (event.message.is_note_off()) {
                --sounding;
            }
        }
        CHECK(sounding >= 0);
        CHECK(sounding <= 2);
        return ons;
    }

    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_midi_track("Keys");
    MidiClip made;
    Engine engine;
    LoopbackDevice device;
};

// Every second sixteenth late and soft, and the first a little early.
Groove some_groove()
{
    return {.id = {},
            .name = "Mine",
            .step = sixteenth,
            .steps = {{.move = -800, .velocity = 20}, {.move = 6000, .velocity = -30}}};
}

} // namespace

TEST_CASE("Each note is heard where the groove has it, and the notes stay",
          "[engine][GRV-3][GRV-7]")
{
    for (const std::uint32_t block : {64U, 1000U}) {
        CAPTURE(block);
        Rig rig(block);
        const ClipId clip = rig.place(0, 2 * bar);
        rig.project.set_clip_groove(clip, GrooveUse{.groove = rig.project.add_groove(some_groove())});
        const Rig::Ons heard = rig.play(2 * 96000 + 2000);
        REQUIRE(heard.size() == 32);
        for (std::size_t n = 0; n < heard.size(); ++n) {
            const auto& [at, pitch, velocity] = heard[n];
            CAPTURE(n);
            CHECK(pitch == 40 + static_cast<int>(n % 16));
            CHECK(velocity == (n % 2 == 0 ? 100 : 50));
            // The first of each pass is not before where the pass begins.
            const double straight = static_cast<double>(n) * static_cast<double>(sixteenth);
            const double moved = n % 16 == 0 ? 0.0 : n % 2 == 0 ? -800.0 : 6000.0;
            CHECK(std::abs(at - straight - moved) <= 2.0 * ticks_per_frame);
        }
        CHECK(rig.project.track(rig.track).timeline.front().clip.midi()->notes == rig.made.notes);
    }
}

TEST_CASE("On the Timeline a groove counts from its bars, in a Slot from the clip's start",
          "[engine][GRV-7]")
{
    Rig rig;
    const ClipId clip = rig.place(quarter + sixteenth, bar);
    CHECK(rig.project.groove_begins(clip) == -(quarter + sixteenth));
    rig.project.set_clip_groove(clip, GrooveUse{.groove = rig.project.add_groove(some_groove())});
    const Rig::Ons heard = rig.play(30000 + 96000);
    REQUIRE(heard.size() == 16);
    // Its first note is on a second sixteenth of the bar.
    CHECK(std::get<2>(heard[0]) == 50);
    CHECK(std::abs(std::get<0>(heard[0]) - static_cast<double>(quarter + sixteenth) - 6000.0)
          <= 2.0 * ticks_per_frame);

    const ClipId in_slot = rig.project.create_midi_clip(rig.track, 0).id;
    CHECK(rig.project.groove_begins(in_slot) == 0);
}

TEST_CASE("The Project's amount scales the timing, and can be automated", "[engine][GRV-4]")
{
    for (const double amount : {0.0, 0.5, 1.3}) {
        CAPTURE(amount);
        Rig rig;
        const ClipId clip = rig.place(0);
        rig.project.set_clip_groove(clip, GrooveUse{.groove = rig.project.add_groove(some_groove())});
        if (amount == 0.5) {
            rig.project.set_automation(GrooveAmountDestination{}, {{.tick = 0, .value = amount}});
        } else {
            rig.project.set_groove_amount(amount);
        }
        const Rig::Ons heard = rig.play(96000);
        REQUIRE(heard.size() == 16);
        CHECK(std::abs(std::get<0>(heard[5]) - 5.0 * static_cast<double>(sixteenth)
                       - amount * 6000.0)
              <= 2.0 * ticks_per_frame);
        CHECK(std::get<2>(heard[5]) == 50); // the velocities are the clip's own affair
    }
    Rig rig;
    rig.project.set_groove_amount(7.0);
    CHECK(rig.project.groove_amount() == groove_most_amount);
    CHECK(rig.project.track_of(GrooveAmountDestination{}) == main_track);
}

TEST_CASE("Written, the notes are where they were heard, and the groove is gone",
          "[engine][GRV-5]")
{
    Rig rig;
    const ClipId clip = rig.place(0);
    rig.project.set_clip_groove(clip, GrooveUse{.groove = rig.project.add_groove(some_groove()),
                                                .timing = 150,
                                                .velocity = 50,
                                                .quantize = 30});
    const Rig::Ons before = rig.play(96000);
    rig.project.write_groove(clip);
    const MidiClip& written = *rig.project.track(rig.track).timeline.front().clip.midi();
    CHECK_FALSE(written.groove);
    REQUIRE(written.notes.size() == before.size());
    for (std::size_t n = 0; n < before.size(); ++n) {
        const auto& [at, pitch, velocity] = before[n];
        CHECK(written.notes[n].pitch == pitch);
        CHECK(written.notes[n].velocity == velocity);
        CHECK(std::abs(static_cast<double>(written.notes[n].start) - at) <= 2.0 * ticks_per_frame);
    }
    CHECK_THROWS_AS(rig.project.write_groove(clip), std::invalid_argument);

    // What was written gives the groove that it was written with.
    const Groove again = rig.project.groove_from_clip(clip, sixteenth, "Again");
    CHECK(again.steps[1].move == 9000);
    CHECK(again.steps[3].move == 9000);
}

TEST_CASE("Grooves are copied into the Project, kept in its document, and taken out of clips",
          "[engine][GRV-2][GRV-3][GRV-4][PRJ-2]")
{
    Rig rig;
    const ClipId clip = rig.place(0);
    const GrooveId groove = rig.project.add_groove(some_groove());
    CHECK(rig.project.add_groove(some_groove()) == groove);
    CHECK(rig.project.grooves().size() == 1);
    const GrooveUse use{
        .groove = groove, .timing = -50, .velocity = 200, .quantize = 10, .random = 5};
    rig.project.set_clip_groove(clip, use);
    rig.project.set_groove_amount(0.8);
    const auto read = [&] {
        return read_project_document(project_document(rig.project), rig.folder.path());
    };
    CHECK(read().grooves() == rig.project.grooves());
    CHECK(read().groove_amount() == 0.8);
    CHECK(read().track(rig.track).timeline.front().clip.midi()->groove == use);

    CHECK_THROWS_AS(rig.project.set_clip_groove(clip, GrooveUse{.groove = GrooveId{9999}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(rig.project.set_clip_groove(clip, GrooveUse{.groove = groove, .timing = 300}),
                    std::invalid_argument);
    Groove wrong = some_groove();
    wrong.steps[0].move = sixteenth;
    CHECK_THROWS_AS(rig.project.add_groove(wrong), std::invalid_argument);

    const ProjectSnapshot before = rig.project.snapshot();
    rig.project.remove_groove(groove);
    CHECK_FALSE(rig.project.track(rig.track).timeline.front().clip.midi()->groove);
    rig.project.restore(before);
    CHECK(rig.project.track(rig.track).timeline.front().clip.midi()->groove == use);
}

TEST_CASE("A groove that is removed leaves every clip, and the takes", "[engine][GRV-8]")
{
    Rig rig;
    const ClipId placed = rig.place(0);
    const GrooveUse use{.groove = rig.project.add_groove(some_groove())};
    rig.project.set_clip_groove(placed, use);
    TimelineClip take = rig.project.track(rig.track).timeline.front();
    (void)rig.project.add_takes(rig.track, {take});
    const auto its = [&]() -> const ClipBasics& {
        return *rig.project.track(rig.track).takes.front().front().clip.operator->();
    };
    REQUIRE(its().groove == use);
    CHECK(rig.project.clips_with_groove(use.groove) == 2);
    rig.project.remove_groove(use.groove);
    CHECK(rig.project.grooves().empty());
    CHECK_FALSE(its().groove);
    CHECK(rig.project.clips_with_groove(use.groove) == 0);
}

TEST_CASE("What a groove leaves to chance is the same from the start each time",
          "[engine][GRV-3][NEXT-14]")
{
    std::vector<Rig::Ons> all;
    for (const std::uint32_t block : {64U, 1000U}) {
        Rig rig(block);
        const ClipId clip = rig.place(0, 2 * bar);
        rig.project.set_clip_groove(clip, GrooveUse{.groove = rig.project.add_groove(some_groove()),
                                                    .timing = 0,
                                                    .random = 100});
        all.push_back(rig.play(2 * 96000));
        REQUIRE(all.back().size() == 32);
        std::set<long> ways;
        for (std::size_t n = 1; n < 32; ++n) {
            const double way = std::get<0>(all.back()[n])
                               - static_cast<double>(n) * static_cast<double>(sixteenth);
            CHECK(std::abs(way) <= static_cast<double>(sixteenth) / 4.0 + 2.0 * ticks_per_frame);
            ways.insert(std::lround(way));
        }
        CHECK(ways.size() > 20); // both passes on their own
    }
    CHECK(all[0] == all[1]);
}

TEST_CASE("Grooves are kept in files of the user's", "[engine][GRV-2]")
{
    const TempFolder folder;
    const auto grooves = folder.path() / "grooves";
    CHECK(grooves_in(grooves).empty());
    Groove groove = some_groove();
    write_groove_file(grooves, groove);
    groove.name = "Another";
    groove.steps.front().move = 3;
    write_groove_file(grooves, groove);
    std::ofstream(grooves / "Broken.json") << "{";
    std::ofstream(grooves / "Notes.txt") << "mine";
    CHECK(grooves_in(grooves) == std::vector<Groove>{groove, some_groove()});
    groove.name = "a/b";
    CHECK_THROWS_AS(write_groove_file(grooves, groove), std::invalid_argument);
    remove_groove_file(grooves, "Another");
    remove_groove_file(grooves, "Never there");
    CHECK(grooves_in(grooves) == std::vector<Groove>{some_groove()});
}
