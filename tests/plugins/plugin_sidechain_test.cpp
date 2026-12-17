// SPDX-License-Identifier: AGPL-3.0-or-later

// Sidechains of plugins (SIDE-1 to SIDE-6, TEST-8): from the Sandbox, and through the
// Engine, on the same sample as the sound they act on. How the Project holds one is in
// tests/engine/sidechain_test.cpp.

#include "playback_support.hpp"

#include <evenflow/engine/sandbox.hpp>

#include "common/plugin_spec.hpp"
#include "host/plugin_paths.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::test_clip;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t block = 512;
constexpr std::size_t latency = 256; // what the test plugins with a latency report

} // namespace

TEST_CASE("A Sandbox gives a plugin its sidechain, where it has an input for one",
          "[engine][SIDE-1][PLG-24][RT-1][test_plugins][TEST-5][TEST-8]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    CAPTURE(format == tp::Format::clap);
    Sandbox sandbox(SandboxOptions{.executable = EVENFLOW_SANDBOX});
    const auto load = [&](tp::Kind kind) {
        return sandbox.load(
            format == tp::Format::clap ? PluginFormat::clap : PluginFormat::vst3,
            tp::plugin_bundle(format, tp::spec_for(kind).slug), tp::plugin_id(format, kind),
            48000.0, block);
    };
    const SandboxSlot effect = load(tp::Kind::recorder_effect);
    const SandboxSlot slot = load(tp::Kind::sidechain);
    CHECK_FALSE(sandbox.takes_sidechain(effect));
    REQUIRE(sandbox.takes_sidechain(slot));
    REQUIRE(sandbox.latency(slot) == latency);

    const std::vector<std::vector<float>> sound = test_clip(2 * block);
    // Plays two blocks from silence, the sound in the first, and gives what comes out.
    const auto play = [&](bool given) {
        std::vector<std::vector<float>> out(2);
        for (std::size_t from = 0; from < 2 * block; from += block) {
            REQUIRE(sandbox.begin_block(block));
            sandbox.add_to_block(slot, false, from == 0);
            for (std::size_t c = 0; c < 2; ++c) {
                std::copy_n(sound[c].begin(), block, sandbox.input(slot, c));
            }
            if (given) {
                const std::array<float*, 2> side = sandbox.give_sidechain(slot);
                std::copy_n(sound[0].begin() + block, block, side[0]);
                std::copy_n(sound[1].begin() + block, block, side[1]);
            }
            sandbox.submit();
            REQUIRE(sandbox.wait(10s));
            for (std::size_t c = 0; c < 2; ++c) {
                out[c].insert(out[c].end(), sandbox.output(slot, c),
                              sandbox.output(slot, c) + block);
            }
        }
        return out;
    };
    // What it makes of the sound, with `side` of the sidechain taken away from it.
    const auto is = [&](const std::vector<std::vector<float>>& out, float side) {
        for (std::size_t c = 0; c < 2; ++c) {
            for (std::size_t n = 0; n < block; ++n) {
                if (out[c][n + latency] != sound[c][n] - side * sound[c][n + block]) {
                    return false;
                }
            }
        }
        return true;
    };
    // A CLAP plugin takes it whenever it comes. One of VST3 has to be told that there is
    // one, and until then hears none.
    CHECK(is(play(true), format == tp::Format::clap ? 1.0f : 0.0f));
    sandbox.activate(slot, 48000.0, block, true);
    CHECK(is(play(true), 1.0f));
    CHECK(is(play(false), 0.0f));
    sandbox.activate(slot, 48000.0, block);
    CHECK(is(play(false), 0.0f));
    const SandboxSlot told = sandbox.load(
        format == tp::Format::clap ? PluginFormat::clap : PluginFormat::vst3,
        tp::plugin_bundle(format, "sidechain"), tp::plugin_id(format, tp::Kind::sidechain),
        48000.0, block, true);
    CHECK(sandbox.takes_sidechain(told));
}
