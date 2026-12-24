// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_step_sequencer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::array<std::size_t, 1> blocks{256};
constexpr std::uint64_t seed = 9;

StepSequencer five()
{
    StepSequencer sequencer{.count = 5, .synced = false, .rate_hz = 37.3};
    sequencer.steps[0] = 0.1;
    sequencer.steps[1] = -1.0;
    sequencer.steps[2] = 1.0;
    sequencer.steps[3] = 0.6;
    sequencer.steps[4] = -0.3;
    return sequencer;
}

std::unique_ptr<CvGraph> graph_of(const StepSequencer& sequencer,
                                  std::vector<std::int64_t> resets = {})
{
    Built built;
    built.add<CvStepSequencer>(CvStepSequencer::settings_of(sequencer), sequencer, seed,
                               cv_bipolar);
    built.add<Gates>({}, std::move(resets), 10);
    built.join(1, 0);
    built.patch.cables.back().input = CvStepSequencer::reset;
    return built.graph(256);
}

void check_steps(const std::vector<double>& out, const StepSequencer& sequencer,
                 double steps_per_frame, std::size_t first = 0)
{
    for (std::size_t n = first; n < out.size(); ++n) {
        const double at = static_cast<double>(n - first) * steps_per_frame + 2.0e-9;
        const double step = std::floor(at);
        INFO("frame " << n);
        REQUIRE_THAT(out[n], WithinAbs(5.0 * step_output(sequencer, static_cast<std::uint64_t>(step),
                                                        at - step, seed),
                                       1e-6));
    }
}

} // namespace

TEST_CASE("Each step of a step sequencer begins on its frame, with its glide and its chance",
          "[engine][cv][SEQ-1][SEQ-2][SEQ-4][SEQ-5][SEQ-6][TOOL-39]")
{
    StepSequencer sequencer = five();
    sequencer.direction = GENERATE(StepDirection::forward, StepDirection::backward,
                                   StepDirection::there_and_back, StepDirection::random_order);
    sequencer.glide = GENERATE(0.0, 0.4, 1.0);
    sequencer.randomness = GENERATE(0.0, 0.5);
    check_steps(heard(*graph_of(sequencer), 0, 24000, blocks), sequencer, 37.3 / 48000.0);
}

TEST_CASE("A synced step sequencer is where the song is", "[engine][cv][SEQ-3]")
{
    StepSequencer sequencer = five();
    sequencer.synced = true;
    const double pace = 3.5 / static_cast<double>(sequencer.length.ticks(1));
    const auto graph = graph_of(sequencer);
    check_steps(heard(*graph, 0, 48000, blocks, 0, {.playing = true}), sequencer, pace);
    // Stopped, it stays at its step.
    const std::vector<double> still = heard(*graph, 0, 1000, blocks, 48000, {.frame = 48000});
    CHECK(still.front() == still.back());
}

TEST_CASE("A gate starts a free step sequencer from its first step",
          "[engine][cv][SEQ-3][TOOL-47]")
{
    const StepSequencer sequencer = five();
    check_steps(heard(*graph_of(sequencer, {7001}), 0, 24000, blocks), sequencer, 37.3 / 48000.0,
                7001);
}

TEST_CASE("A step sequencer is the same in blocks of any size", "[engine][cv][TOOL-39]")
{
    StepSequencer sequencer = five();
    sequencer.glide = 0.3;
    constexpr std::array<std::size_t, 4> other{17, 1, 200, 64};
    CHECK(heard(*graph_of(sequencer, {333}), 0, 9000, blocks)
          == heard(*graph_of(sequencer, {333}), 0, 9000, other));
}
