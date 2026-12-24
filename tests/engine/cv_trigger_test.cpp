// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_envelope.hpp>
#include <evenflow/engine/cv_trigger.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

TEST_CASE("A trigger's gate is on while anything holds it, and each press strikes it",
          "[engine][cv][TOOL-3][TOOL-47][MOD-22]")
{
    Envelope strikes;
    strikes.attack_s = 0.01;
    strikes.decay_s = 0.0;
    strikes.release_s = 0.01;
    strikes.sustain = 1.0;
    strikes.velocity = 1.0;
    strikes.from_zero = true;
    strikes.release_curve = 0.0;
    Built built;
    CvTrigger& trigger = built.add<CvTrigger>({});
    built.add<CvEnvelope>(CvEnvelope::settings_of(strikes), cv_unipolar);
    built.join(0, 1);
    built.patch.cables.back().input = CvEnvelope::gate;
    built.join(0, 1);
    built.patch.cables.back().output = CvTrigger::velocity;
    built.patch.cables.back().input = CvEnvelope::velocity;
    built.patch.modules[1].settings[CvEnvelope::velocity] = 0.0;
    const auto graph = built.graph(4000);
    trigger.press(100, 1.0);
    trigger.press(1000, 0.5);
    trigger.let_go(1500);
    trigger.let_go(2000);
    // One that ends and another that starts on the same frame.
    trigger.press(2600, 1.0);
    trigger.let_go(3300);
    trigger.press(3300, 1.0);
    graph->run(4000, 0);
    std::array<double, 4000> gate{};
    std::array<double, 4000> out{};
    graph->read(0, CvTrigger::gate, gate);
    graph->read(1, 0, out);
    CHECK(gate[99] == 0.0);
    CHECK(gate[100] == 10.0);
    CHECK(gate[1999] == 10.0);
    CHECK(gate[2000] == 0.0);
    CHECK_THAT(out[580], WithinAbs(10.0, 1e-6));
    CHECK_THAT(out[1000], WithinAbs(0.0, 1e-6)); // from 0 again
    CHECK_THAT(out[1240], WithinAbs(2.5, 1e-6));
    CHECK_THAT(out[1999], WithinAbs(5.0, 1e-6));
    CHECK_THAT(out[2240], WithinAbs(2.5, 1e-6));
    CHECK_THAT(out[3299], WithinAbs(10.0, 1e-6));
    CHECK_THAT(out[3300], WithinAbs(0.0, 1e-6));
    CHECK_THAT(out[3999], WithinAbs(10.0, 1e-6));
}

TEST_CASE("A press that is let go on its own frame still strikes", "[engine][cv][TOOL-3][TOOL-47]")
{
    const Envelope envelope{.attack_s = 0.01, .hold_s = 1.0, .mode = EnvelopeMode::once};
    Built built;
    CvTrigger& trigger = built.add<CvTrigger>({});
    built.add<CvEnvelope>(CvEnvelope::settings_of(envelope), cv_unipolar);
    built.join(0, 1);
    built.patch.cables.back().input = CvEnvelope::gate;
    const auto graph = built.graph(1000);
    trigger.press(100, 1.0);
    trigger.let_go(100);
    graph->run(1000, 0);
    CHECK(graph->at(0, CvTrigger::gate, 100) == 0.0);
    CHECK_THAT(graph->at(1, 0, 100), WithinAbs(0.0, 1e-9));
    CHECK_THAT(graph->at(1, 0, 340), WithinAbs(5.0, 1e-6));
    CHECK_THAT(graph->at(1, 0, 900), WithinAbs(10.0, 1e-6));
}
