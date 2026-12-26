// SPDX-License-Identifier: AGPL-3.0-or-later

// Keyframes: channels whose levels move together, from keyframe to keyframe.

#include "cv_patches.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/keyframes.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

Keyframes with(std::size_t channels, std::vector<Keyframes::Keyframe> keyframes,
               KeyframeMove move = KeyframeMove::straight, double bend = 0.0)
{
    Keyframes tool;
    tool.channels.assign(channels, {.move = move, .bend = bend});
    tool.keyframes = std::move(keyframes);
    return tool;
}

std::vector<double> frames_of(CvGraph& graph, std::size_t of, std::size_t output,
                              std::size_t frames)
{
    std::vector<double> all(frames);
    constexpr std::array<std::size_t, 3> blocks{64, 1, 100};
    std::size_t at = 0;
    for (std::size_t n = 0; at < frames; ++n) {
        const std::size_t block = std::min(blocks[n % blocks.size()], frames - at);
        graph.run(block, static_cast<std::int64_t>(at));
        graph.read(of, output, std::span{all}.subspan(at, block));
        at += block;
    }
    return all;
}

} // namespace

TEST_CASE("Without keyframes the channels put out their inputs times their levels, and Mix the sum",
          "[engine][cv][TOOL-21]")
{
    Keyframes tool;
    CHECK(tool.channels.size() == 4);
    CHECK(tool.output_count() == 6);
    CHECK(tool.output_name(0) == "Out 1");
    tool.channels.at(0).name = "Drums";
    CHECK(tool.output_name(0) == "Drums");
    tool.channels.at(0).name.clear();
    CHECK(tool.output_name(tool.mix()) == "Mix");
    CHECK(tool.output_name(tool.gate()) == "Gate");
    tool.channels.resize(2);
    tool.channels[0].level = 0.5;
    tool.channels[1].level = 0.25;
    Built built;
    built.add<Saw>({}, 1000, 0.004);
    built.add_tool(tool);
    built.join(0, 1);
    built.patch.cables.back().input = Keyframes::channel; // the first of its settings
    const auto graph = built.graph(1000);
    graph->run(1000, 0);
    for (const std::size_t frame : {0U, 100U, 999U}) {
        const double in = 0.004 * static_cast<double>(frame);
        CHECK_THAT(graph->at(1, 0, frame), WithinAbs(0.5 * in, 1e-9));
        CHECK_THAT(graph->at(1, 1, frame), WithinAbs(2.5, 1e-9)); // nothing is patched there
        CHECK_THAT(graph->at(1, tool.mix(), frame), WithinAbs(0.5 * in + 2.5, 1e-9));
        CHECK(graph->at(1, tool.gate(), frame) == 0.0);
    }
}

TEST_CASE("Sixteen channels move over keyframes without a jump, but where step is chosen",
          "[engine][cv][TOOL-21][TOOL-22][TOOL-23]")
{
    Keyframes tool = with(Keyframes::max_channels, {});
    std::vector<double> places{0.1, 0.25, 0.3, 0.75, 0.9};
    for (std::size_t k = 0; k < places.size(); ++k) {
        Keyframes::Keyframe keyframe{.position = places[k]};
        for (std::size_t n = 0; n < keyframe.levels.size(); ++n) {
            keyframe.levels[n] = static_cast<double>((k * 7 + n * 5) % 11) / 10.0;
        }
        tool.keyframes.push_back(keyframe);
    }
    for (std::size_t n = 0; n < tool.channels.size(); ++n) {
        tool.channels[n].move = static_cast<KeyframeMove>(n % 4);
        tool.channels[n].bend = n % 8 < 4 ? 0.8 : -0.8;
    }
    // Position goes from one end to the other in 4,000 frames, and back at once.
    Built built;
    built.add<Saw>({}, 4000, 10.0 / 4000.0);
    built.add_tool(tool);
    built.join(0, 1);
    built.patch.cables.back().per_volt = 0.1;
    const auto graph = built.graph(1000);
    std::array<std::vector<double>, Keyframes::max_channels> out;
    for (std::size_t at = 0; at < 4000; at += 1000) {
        graph->run(1000, static_cast<std::int64_t>(at));
        for (std::size_t n = 0; n < out.size(); ++n) {
            out[n].resize(at + 1000);
            graph->read(1, n, std::span{out[n]}.subspan(at, 1000));
        }
    }
    for (std::size_t n = 0; n < out.size(); ++n) {
        const KeyframeMove move = tool.channels[n].move;
        std::size_t jumps = 0;
        for (std::size_t frame = 0; frame < 4000; ++frame) {
            const double where = static_cast<double>(frame) / 4000.0;
            INFO(n << ' ' << frame);
            // Straight between points 16 frames apart, which a steep bend is not.
            REQUIRE_THAT(out[n][frame], WithinAbs(10.0 * tool.levels_at(where)[n], 0.1));
            jumps += frame > 0 && std::abs(out[n][frame] - out[n][frame - 1]) > 0.5 ? 1U : 0U;
        }
        CHECK((move == KeyframeMove::step ? jumps == 4 : jumps == 0));
    }
}

TEST_CASE("Each channel gets to the next keyframe in its own way", "[engine][TOOL-23]")
{
    const std::vector<Keyframes::Keyframe> two{{.position = 0.2, .levels = {0.2}},
                                               {.position = 0.6, .levels = {1.0}}};
    const auto at = [&](KeyframeMove move, double where, double bend = 0.0) {
        return with(1, two, move, bend).levels_at(where)[0];
    };
    for (const KeyframeMove move : {KeyframeMove::step, KeyframeMove::straight,
                                    KeyframeMove::smooth, KeyframeMove::bend}) {
        CHECK_THAT(at(move, 0.0), WithinAbs(0.2, 1e-12));
        CHECK_THAT(at(move, 0.2), WithinAbs(0.2, 1e-12));
        CHECK_THAT(at(move, 0.6), WithinAbs(1.0, 1e-12));
        CHECK_THAT(at(move, 1.0), WithinAbs(1.0, 1e-12));
    }
    CHECK_THAT(at(KeyframeMove::step, 0.599), WithinAbs(0.2, 1e-12));
    CHECK_THAT(at(KeyframeMove::straight, 0.3), WithinAbs(0.4, 1e-12));
    CHECK_THAT(at(KeyframeMove::smooth, 0.3), WithinAbs(0.2 + 0.8 * 0.15625, 1e-12));
    CHECK_THAT(at(KeyframeMove::bend, 0.4, 1.0), WithinAbs(0.2 + 0.8 * 0.9, 1e-12));
    CHECK_THAT(at(KeyframeMove::bend, 0.4, -1.0), WithinAbs(0.2 + 0.8 * 0.1, 1e-12));
}

TEST_CASE("The gate is on for 5 ms whenever Position passes a keyframe, either way",
          "[engine][cv][TOOL-25]")
{
    const Keyframes tool = with(1, {{.position = 0.25}, {.position = 0.5}, {.position = 0.52}});
    // Up from 0 to 1 in 4,000 frames, and back at once.
    Built built;
    built.add<Saw>({}, 4000, 10.0 / 4000.0);
    built.add_tool(tool);
    built.join(0, 1);
    built.patch.cables.back().per_volt = 0.1;
    const auto graph = built.graph(1000);
    const std::vector<double> gate = frames_of(*graph, 1, tool.gate(), 4400);
    for (std::size_t n = 0; n < gate.size(); ++n) {
        // At 1,000; at 2,000 and, before that is over, at 2,080; and all of them as it falls
        // back to 0, which is one gate.
        const bool on = (n >= 1000 && n < 1240) || (n >= 2000 && n < 2320)
                        || (n >= 4000 && n < 4240);
        INFO(n);
        REQUIRE(gate[n] == (on ? cv_gate_volts : 0.0));
    }
}

TEST_CASE("A level that is turned changes the keyframe it is on, and is a try elsewhere",
          "[engine][TOOL-24]")
{
    Keyframes tool = with(2, {});
    tool.turn(0, 0.3);
    CHECK_FALSE(tool.trying); // there is nothing to try it beside
    REQUIRE(tool.add());
    CHECK_FALSE(tool.add()); // there is one
    tool.move_to(1.0);
    tool.turn(0, 0.9);
    CHECK(tool.trying);
    CHECK(tool.keyframes.size() == 1);
    CHECK(tool.levels_at(tool.position)[0] == 0.9);
    REQUIRE(tool.add());
    CHECK_FALSE(tool.trying);
    REQUIRE(tool.keyframes.size() == 2);

    tool.move_to(0.5);
    CHECK_THAT(tool.levels_at(0.5)[0], WithinAbs(0.6, 1e-12));
    tool.turn(1, 1.0); // the other channel stays where it is heard
    CHECK(tool.trying);
    CHECK_THAT(tool.levels_at(0.5)[0], WithinAbs(0.6, 1e-12));
    CHECK(tool.levels_at(0.5)[1] == 1.0);
    tool.move_to(0.6); // it was only a try
    CHECK_FALSE(tool.trying);
    CHECK(tool.levels_at(0.6)[1] == 0.0);

    tool.move_to(1.0);
    tool.turn(0, 0.5);
    CHECK_FALSE(tool.trying);
    CHECK(tool.keyframes[1].levels[0] == 0.5);

    // Dragged past the other, copied and removed.
    REQUIRE(tool.move(0, 0.4));
    CHECK_FALSE(tool.move(0, 1.0));
    CHECK(tool.keyframes[0].position == 0.4);
    REQUIRE(tool.copy(1, 0.2));
    REQUIRE(tool.keyframes.size() == 3);
    CHECK(tool.keyframes[0].position == 0.2);
    CHECK(tool.keyframes[0].levels[0] == 0.5);
    REQUIRE(tool.move(0, 0.7));
    CHECK(tool.keyframes[1].position == 0.7);
    tool.remove(1);
    CHECK(tool.keyframes.size() == 2);

    while (tool.keyframes.size() < Keyframes::max_keyframes) {
        REQUIRE(tool.copy(0, 0.01 * static_cast<double>(tool.keyframes.size()) + 0.005));
    }
    tool.move_to(0.999);
    CHECK_FALSE(tool.add());
    CHECK_FALSE(tool.copy(0, 0.999));
}

TEST_CASE("A try is what is heard, and so is the level of a new channel", "[engine][cv][TOOL-24]")
{
    Keyframes tool = with(1, {{.position = 0.0, .levels = {0.2}}, {.position = 1.0, .levels = {0.4}}});
    tool.move_to(0.5);
    const auto heard = [](const Keyframes& of, std::size_t output) {
        Built built;
        built.add_tool(of);
        const auto graph = built.graph();
        graph->run(64, 0);
        return graph->at(0, output, 63);
    };
    CHECK_THAT(heard(tool, 0), WithinAbs(3.0, 1e-9));
    tool.turn(0, 0.7);
    CHECK_THAT(heard(tool, 0), WithinAbs(7.0, 1e-9));
    tool.move_to(0.5);
    tool.channels.emplace_back();
    CHECK_THAT(heard(tool, 1), WithinAbs(0.0, 1e-9));
    tool.turn(1, 0.8);
    REQUIRE(tool.add());
    CHECK_THAT(heard(tool, 1), WithinAbs(8.0, 1e-9));
}

TEST_CASE("Keyframes are saved and opened, and only in their order",
          "[engine][TOOL-22][TOOL-24][PRJ-3]")
{
    const TempFolder folder;
    Project project(folder.path());
    Keyframes tool = with(3, {{.position = 0.25, .levels = {0.1, 0.2, 0.3}}, {.position = 0.5}},
                          KeyframeMove::bend, -0.5);
    tool.trying = true;
    const ModulatorId id = project.add_module(tool);
    const Project opened = read_project_document(project_document(project), folder.path());
    CHECK(opened.modulator(id) == project.modulator(id));

    std::swap(tool.keyframes[0], tool.keyframes[1]);
    CHECK_THROWS_AS(project.add_module(tool), std::invalid_argument);
    tool.keyframes[1].position = tool.keyframes[0].position;
    CHECK_THROWS_AS(project.add_module(tool), std::invalid_argument);
    tool.keyframes.assign(Keyframes::max_keyframes + 1, {});
    CHECK_THROWS_AS(project.add_module(tool), std::invalid_argument);
}
