// SPDX-License-Identifier: AGPL-3.0-or-later

// The Gate sequencer (TOOL-55 to TOOL-58), and the gates of the step sequencer (TOOL-59).

#include "cv_patches.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/cv_note_events.hpp>
#include <evenflow/engine/cv_step_sequencer.hpp>
#include <evenflow/engine/gate_sequencer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;
using Step = GateSequencer::Step;

namespace {

// At 120 BPM a 1/16 note is 6,000 frames.
constexpr std::int64_t sixteenth = 6000;
constexpr Tick ticks_a_step = ticks_per_quarter_note / 4;
constexpr double tempo = static_cast<double>(ticks_a_step) / static_cast<double>(sixteenth);

struct Stretch {
    std::int64_t from = 0;
    std::int64_t to = 0;
    friend bool operator==(const Stretch&, const Stretch&) = default;
    friend std::ostream& operator<<(std::ostream& out, const Stretch& each)
    {
        return out << each.from << '-' << each.to;
    }
};
using Stretches = std::vector<Stretch>;

// Plays a module in the song, and says when its gates are on.
struct Player {
    std::unique_ptr<CvGraph> graph;
    std::size_t of = 0;
    std::int64_t at = 0;

    // Frames `from` to `to` of the song, in blocks of many sizes.
    std::vector<double> play(std::int64_t from, std::int64_t to, std::size_t output)
    {
        std::vector<double> all;
        constexpr std::array<std::int64_t, 3> blocks{512, 1, 300};
        std::size_t n = 0;
        for (std::int64_t frame = from; frame < to;) {
            const auto count = std::min(blocks[n++ % blocks.size()], to - frame);
            const double ticks = static_cast<double>(frame) * tempo;
            ModulationTime time;
            time.playing = true;
            time.tick = static_cast<Tick>(ticks);
            time.into_tick = ticks - std::floor(ticks);
            time.ticks_per_frame = tempo;
            time.seconds_per_frame = 1.0 / 48'000.0;
            graph->run(static_cast<std::size_t>(count), at, time);
            all.resize(all.size() + static_cast<std::size_t>(count));
            graph->read(of, output, std::span{all}.last(static_cast<std::size_t>(count)));
            frame += count;
            at += count;
        }
        return all;
    }
};

// A gate that falls for no time and is struck again counts as two.
Stretches gates_in(const std::vector<double>& volts)
{
    Stretches all;
    for (std::size_t n = 0; n < volts.size(); ++n) {
        const bool on = volts[n] > 1.0;
        const bool was = n > 0 && volts[n - 1] > 1.0;
        const auto frame = static_cast<std::int64_t>(n);
        if (on && !was) {
            all.push_back({.from = frame, .to = frame});
        }
        if (on) {
            all.back().to = frame + 1;
        }
    }
    return all;
}

Player of(const GateSequencer& tool)
{
    Built built;
    built.add_tool(tool);
    return {.graph = built.graph(512)};
}
Stretches heard(const GateSequencer& tool, std::int64_t frames, std::size_t output = 0)
{
    return gates_in(of(tool).play(0, frames, output));
}

GateSequencer one_row(std::vector<Step> steps)
{
    GateSequencer tool;
    tool.rows[0].steps = std::move(steps);
    return tool;
}

} // namespace

TEST_CASE("Each step of a Gate sequencer that is on has a gate as long as it is set to",
          "[engine][cv][TOOL-55][TOOL-56][TOOL-57]")
{
    GateSequencer tool = one_row({{.on = true},
                                  {},
                                  {.on = true, .length = 0.25},
                                  {.on = true, .length = 0.9, .tied = true},
                                  {.on = true, .length = 0.1},
                                  {}});
    const Stretches once{{0, 3000}, {12'000, 13'500}, {18'000, 24'600}};
    CHECK(heard(tool, 36'000) == once);

    SECTION("all are made longer or shorter, but not into the next that is on")
    {
        tool.length = 2.0;
        CHECK(heard(tool, 36'000)
              == Stretches{{0, 6000}, {12'000, 15'000}, {18'000, 25'200}});
        tool.rows[0].steps = {{.on = true, .length = 1.0}, {.on = true, .length = 1.0}, {}};
        // The second is struck again, on its frame, and reaches over the one that is off.
        CHECK(heard(tool, 18'000) == Stretches{{0, 18'000}});
        tool.length = 0.5;
        CHECK(heard(tool, 18'000) == Stretches{{0, 3000}, {6000, 9000}});
    }
    SECTION("nothing is left of them but a trigger")
    {
        tool.length = 0.0;
        tool.trigger_s = 0.01;
        CHECK(heard(tool, 18'000) == Stretches{{0, 480}, {12'000, 12'480}});
    }
    SECTION("one that is tied to a step that is off ends there")
    {
        tool.rows[0].steps = {{.on = true, .length = 0.2, .tied = true}, {}};
        CHECK(heard(tool, 12'000) == Stretches{{0, 6000}});
    }
    SECTION("repeats are spread over the step")
    {
        tool.rows[0].steps = {{.on = true, .repeats = 4}, {.on = true, .length = 1.0,
                                                           .tied = true, .repeats = 2}, {}};
        CHECK(heard(tool, 18'000)
              == Stretches{{0, 750}, {1500, 2250}, {3000, 3750}, {4500, 5250}, {6000, 12'000}});
    }
    SECTION("the length of a step, and the order")
    {
        tool.step = {.bars = 0, .note = 8};
        CHECK(heard(tool, 30'000) == Stretches{{0, 6000}, {24'000, 27'000}});
        tool.step = {.bars = 0, .note = 16};
        tool.direction = StepDirection::backward;
        CHECK(heard(tool, 13'000) == Stretches{{6000, 6600}, {12'000, 13'000}});
    }
}

TEST_CASE("A Gate sequencer strikes again what is still on", "[engine][cv][TOOL-56]")
{
    GateSequencer tool = one_row({{.on = true, .length = 1.0}});
    Built built;
    built.add_tool(tool);
    const CvNoteLog& log =
        dynamic_cast<const CvMakesNotes&>(*built.patch.modules.back().module).made();
    Player player{.graph = built.graph(512)};
    (void)player.play(0, 6 * sixteenth, 0);
    const auto notes = [&log] {
        std::vector<std::pair<std::int64_t, int>> all;
        for (const CvNoteEvent& each : log.after(0)) {
            all.emplace_back(each.frame, each.velocity);
            CHECK(each.pitch == 36.0);
        }
        return all;
    };
    CHECK(notes()
          == std::vector<std::pair<std::int64_t, int>>{{0, 100},
                                                       {6000, 0}, {6000, 100},
                                                       {12'000, 0}, {12'000, 100},
                                                       {18'000, 0}, {18'000, 100},
                                                       {24'000, 0}, {24'000, 100},
                                                       {30'000, 0}, {30'000, 100}});
}

TEST_CASE("Rows of a Gate sequencer have lengths, outputs and pitches of their own",
          "[engine][cv][TOOL-55][TOOL-58]")
{
    GateSequencer tool;
    CHECK(tool.rows.size() == 1);
    CHECK(tool.rows[0].steps.size() == 16);
    CHECK(tool.output_name(0) == "Gate");
    tool.rows = {{.pitch = 36, .steps = {{.on = true, .velocity = 127}, {}}},
                 {.pitch = 38, .steps = {{.on = true, .velocity = 64}, {}, {}}}};
    CHECK(tool.output_count() == 4);
    CHECK(tool.output_name(2) == "Gate 2");
    CHECK(tool.output_name(3) == "Velocity 2");
    tool.rows[1].name = "Hats";
    CHECK(tool.output_name(0) == "Gate 1");
    CHECK(tool.output_name(2) == "Hats gate");
    CHECK(tool.output_name(3) == "Hats velocity");
    CHECK(heard(tool, 30'000, 0) == Stretches{{0, 3000}, {12'000, 15'000}, {24'000, 27'000}});
    CHECK(heard(tool, 30'000, 2) == Stretches{{0, 3000}, {18'000, 21'000}});
    CHECK_THAT(of(tool).play(0, 5000, 1).back(), WithinAbs(10.0, 1e-9)); // it stays
    CHECK_THAT(of(tool).play(0, 5000, 3).back(), WithinAbs(5.0, 1e-9));

    CHECK_NOTHROW(check_settings(tool));
    tool.rows.resize(9);
    CHECK_THROWS_AS(check_settings(tool), std::invalid_argument);
    tool = one_row(std::vector<Step>(65));
    CHECK_THROWS_AS(check_settings(tool), std::invalid_argument);
}

TEST_CASE("A Gate sequencer tells which step each row is at", "[engine][cv][TOOL-55]")
{
    GateSequencer tool;
    tool.rows = {{.steps = {{.on = true}, {}}}, {.steps = {{}, {}, {.on = true}}}};
    Built built;
    built.add_tool(tool);
    const auto& places =
        dynamic_cast<const GateSequencerPlaces&>(*built.patch.modules.back().module);
    CHECK_FALSE(places.of(0));
    Player player{.graph = built.graph(512)};
    (void)player.play(0, 2 * sixteenth + 100, 0);
    CHECK(places.of(0) == std::optional<std::size_t>(0));
    CHECK(places.of(1) == std::optional<std::size_t>(2));
    CHECK_FALSE(places.of(8));
}

TEST_CASE("The chances of a Gate sequencer are the same each time", "[engine][cv][TOOL-55][TOOL-7]")
{
    GateSequencer tool = one_row({{.on = true, .chance = 0.5}});
    const Stretches first = heard(tool, 200 * sixteenth);
    CHECK(first.size() > 70);
    CHECK(first.size() < 130);
    CHECK(heard(tool, 200 * sixteenth) == first);
    tool.sequence = 1;
    CHECK(heard(tool, 200 * sixteenth) != first);
    tool.rows[0].steps[0].chance = 0.0;
    CHECK(heard(tool, 50 * sixteenth).empty());
}

TEST_CASE("A Gate sequencer goes on with each gate at its clock, and back to its first step",
          "[engine][cv][TOOL-57]")
{
    const GateSequencer tool = one_row({{.on = true}, {}, {.on = true}, {}});
    const auto by = [&tool](std::vector<std::int64_t> ticks, std::vector<std::int64_t> resets) {
        Built built;
        built.add<Gates>({}, std::move(ticks), 50);
        built.add<Gates>({}, std::move(resets), 50);
        built.add_tool(tool);
        built.join(0, 2);
        built.patch.cables.back().input = GateSequencer::clocks;
        built.join(1, 2);
        built.patch.cables.back().input = GateSequencer::resets;
        return Player{.graph = built.graph(512), .of = 2};
    };
    // A step is as long as the time between the last two; the first as it is set to.
    CHECK(gates_in(by({100, 1100, 2100, 3100, 5100}, {1'000'000}).play(0, 12'000, 0))
          == Stretches{{100, 1100}, {2100, 2600}, {5100, 6100}});
    CHECK(gates_in(by({0, 1000, 2000, 3000}, {2500}).play(0, 6000, 0)).size() == 3);
}

TEST_CASE("A Gate sequencer is where the song is, and lets go when that stops",
          "[engine][cv][TOOL-57]")
{
    const GateSequencer tool = one_row({{.on = true}, {}, {.on = true, .length = 1.0}, {}});
    Player player = of(tool);
    // It starts in the midst of the third step, whose gate has begun before.
    CHECK(gates_in(player.play(13'000, 30'000, 0)) == Stretches{{11'000, 14'000}});
    // A jump into the first step, at its beginning, and out of it again.
    CHECK(gates_in(player.play(24'000, 25'000, 0)) == Stretches{{0, 1000}});
    CHECK(gates_in(player.play(6000, 13'000, 0)) == Stretches{{6000, 7000}});
    player.graph->run(100, player.at);
    CHECK(player.graph->at(0, 0, 0) == 0.0);

    // Round a loop of one step it is struck each time.
    Player loop = of(one_row({{.on = true, .length = 0.5}}));
    for (int n = 0; n < 3; ++n) {
        CHECK(gates_in(loop.play(0, 6000, 0)) == Stretches{{0, 3000}});
    }
}

TEST_CASE("A Gate sequencer is saved and opened", "[engine][TOOL-55][PRJ-3]")
{
    const TempFolder folder;
    Project project(folder.path());
    GateSequencer tool = one_row({{.on = true, .length = 0.3, .tied = true, .chance = 0.25,
                                   .repeats = 3, .velocity = 7},
                                  {}});
    tool.rows.push_back({.pitch = 41});
    tool.step = {.bars = 1};
    const ModulatorId id = project.add_tool(tool);
    CHECK(sends_notes(project.modulator(id).kind));
    const Project opened = read_project_document(project_document(project), folder.path());
    CHECK(opened.modulator(id) == project.modulator(id));
}

TEST_CASE("The step sequencer has a gate for each step, as long as it says, and whole semitones",
          "[engine][cv][TOOL-59][SEQ-1]")
{
    StepSequencer sequencer;
    sequencer.count = 4;
    sequencer.steps[0] = 0.0;
    sequencer.steps[1] = 0.21;
    sequencer.steps[2] = -0.4;
    sequencer.gates[0] = 0.5;
    sequencer.gates[1] = 1.0;
    sequencer.gates[2] = 0.25;
    sequencer.gates[3] = 0.0; // a rest
    const auto player = [&sequencer] {
        Built built;
        built.add<CvStepSequencer>(CvStepSequencer::settings_of(sequencer), sequencer, 1,
                                   cv_bipolar);
        return Player{.graph = built.graph(512)};
    };
    const std::size_t gate = StepSequencer::gate_output;
    CHECK(gates_in(player().play(0, 30'000, gate))
          == Stretches{{0, 3000}, {6000, 13'500}, {24'000, 27'000}});
    sequencer.gate_length = 0.0;
    CHECK(gates_in(player().play(0, 24'000, gate))
          == Stretches{{0, 240}, {6000, 6240}, {12'000, 12'240}});

    CHECK_THAT(player().play(0, 7000, 0).back(), WithinAbs(1.05, 1e-9));
    sequencer.semitones = true;
    CHECK_THAT(player().play(0, 7000, 0).back(), WithinAbs(13.0 / 12.0, 1e-9));
    sequencer.randomness = 1.0;
    for (const double volts : player().play(0, 24'000, 0)) {
        REQUIRE_THAT(volts * 12.0, WithinAbs(std::round(volts * 12.0), 1e-9));
    }

    const TempFolder folder;
    Project project(folder.path());
    const ModulatorId id = project.add_step_sequencer();
    Modulator changed = project.modulator(id);
    changed.kind = sequencer;
    project.set_modulator(changed);
    CHECK(output_count(changed.kind) == 2);
    CHECK(changed.range(1) == cv_unipolar);
    CHECK(module_output_name(changed.kind, 0).empty());
    CHECK(module_output_name(changed.kind, 1) == "Gate");
    const Project opened = read_project_document(project_document(project), folder.path());
    CHECK(opened.modulator(id) == project.modulator(id));
}
