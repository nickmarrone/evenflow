// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/problem.hpp>

#include <catch2/catch_test_macros.hpp>

#include <type_traits>

using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;
using evenflow::engine::Problem;
using evenflow::engine::ProblemKind;

static_assert(std::is_trivially_copyable_v<Problem>, "a Problem crosses threads as plain bytes");

TEST_CASE("A test problem requested of the engine arrives from the audio thread",
          "[engine][UI-22]")
{
    const AudioFormat format{.sample_rate = 48000.0, .max_block_frames = 128};
    Engine engine;
    (void)evenflow::engine::render_offline(engine, format, 1000);
    CHECK_FALSE(engine.pop_problem().has_value());

    engine.request_test_problem();
    (void)evenflow::engine::render_offline(engine, format, 1000);

    const auto problem = engine.pop_problem();
    REQUIRE(problem.has_value());
    CHECK(problem->kind == ProblemKind::test);
    // One request, one problem.
    CHECK_FALSE(engine.pop_problem().has_value());
    CHECK(engine.dropped_problems() == 0);
}

TEST_CASE("Problems the UI does not drain are dropped and counted, not waited for",
          "[engine][UI-22]")
{
    const AudioFormat format{.sample_rate = 48000.0, .max_block_frames = 128};
    Engine engine;
    for (int i = 0; i < 300; ++i) {
        engine.request_test_problem();
        (void)evenflow::engine::render_offline(engine, format, 128);
    }
    int popped = 0;
    while (engine.pop_problem().has_value()) {
        ++popped;
    }
    CHECK(popped == 256);
    CHECK(engine.dropped_problems() == 44);
}
