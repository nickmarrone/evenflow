// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_notes.hpp>
#include <evenflow/engine/cv_trigger.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

// Holds each voltage from its frame on.
class Staircase final : public CvModule {
public:
    struct Step {
        std::int64_t frame;
        double volts;
    };
    explicit Staircase(std::vector<Step> steps) : steps_(std::move(steps)) {}

    [[nodiscard]] CvPorts ports() const noexcept override
    {
        static constexpr std::array<CvRange, 1> out{cv_bipolar};
        return {.outputs = out};
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        double now = 0.0;
        for (const Step& step : steps_) {
            if (step.frame <= stretch.frame()) {
                now = step.volts;
            } else {
                stretch.cut(step.frame - stretch.frame());
                break;
            }
        }
        stretch.out(0, now);
    }

private:
    std::vector<Step> steps_;
};

struct Played {
    std::int64_t frame;
    int note;
    int velocity; // 0 where it ends

    friend bool operator==(const Played&, const Played&) = default;
};

std::vector<Played> played(const CvNotes& notes)
{
    std::vector<Played> all;
    for (const CvNotes::Event& event : notes.events()) {
        all.push_back({event.frame, static_cast<int>(std::lround(event.pitch)), event.velocity});
    }
    return all;
}

} // namespace

TEST_CASE("A gate and a pitch make notes on their frames", "[engine][cv][TOOL-51]")
{
    Built built;
    // Note 60 is 0 V, and a semitone 1/12 V.
    built.add<Staircase>({}, std::vector<Staircase::Step>{{0, 0.0}, {500, 7.0 / 12.0}, {900, 1.0}});
    CvTrigger& gate = built.add<CvTrigger>({0.0, 0.0});
    CvNotes& notes = built.add<CvNotes>({0.0, 0.0, 0.0}, true, false);
    built.join(0, 2);
    built.patch.cables.back().input = CvNotes::pitch;
    built.join(1, 2);
    built.patch.cables.back().input = CvNotes::gate;
    const auto graph = built.graph(1200);
    gate.press(101, 1.0);
    gate.let_go(303);
    gate.press(403, 1.0);
    gate.press(703, 1.0); // struck again
    gate.let_go(705);
    gate.let_go(801);
    graph->run(1200, 0);
    CHECK(played(notes)
          == std::vector<Played>{{101, 60, 100}, {303, 60, 0},
                                 {403, 60, 100}, {500, 60, 0}, {500, 67, 100}, // another semitone
                                 {703, 67, 0}, {703, 67, 100}, {801, 67, 0}});
    // And no more than that.
    notes.made().drop(notes.made().written());
    CHECK(notes.events().empty());
}

TEST_CASE("Without a gate each new semitone starts a note", "[engine][cv][TOOL-51]")
{
    Built built;
    built.add<Staircase>({}, std::vector<Staircase::Step>{
                                 {0, 0.0}, {200, 0.01}, {300, 2.0 / 12.0}, {900, -1.0}});
    CvNotes& notes = built.add<CvNotes>({0.0, 0.0, 0.0}, false, false);
    built.join(0, 1);
    built.patch.cables.back().input = CvNotes::pitch;
    const auto graph = built.graph(1000);
    graph->run(1000, 0);
    CHECK(played(notes)
          == std::vector<Played>{
              {0, 60, 100}, {300, 60, 0}, {300, 62, 100}, {900, 62, 0}, {900, 48, 100}});
}

TEST_CASE("A pitch that slides starts a note at each semitone it gets to, and one that wavers "
          "at the edge does not chatter",
          "[engine][cv][TOOL-51]")
{
    SECTION("slides")
    {
        // Two octaves a second: a semitone in 2,000 frames.
        Built built;
        built.add<Saw>({}, 100'000, 2.0 / 48000.0);
        CvNotes& notes = built.add<CvNotes>({0.0, 0.0, 0.0}, false, false);
        built.join(0, 1);
        built.patch.cables.back().input = CvNotes::pitch;
        const auto graph = built.graph(8000);
        graph->run(8000, 0);
        std::vector<int> starts;
        for (const Played& each : played(notes)) {
            if (each.velocity > 0) {
                starts.push_back(each.note);
            }
        }
        CHECK(starts == std::vector<int>{60, 61, 62, 63, 64});
    }
    SECTION("wavers")
    {
        Built built;
        std::vector<Staircase::Step> steps;
        for (int n = 0; n < 20; ++n) {
            steps.push_back({n * 40, (0.5 + (n % 2 == 0 ? -0.02 : 0.02)) / 12.0});
        }
        built.add<Staircase>({}, steps);
        CvNotes& notes = built.add<CvNotes>({0.0, 0.0, 0.0}, false, false);
        built.join(0, 1);
        built.patch.cables.back().input = CvNotes::pitch;
        const auto graph = built.graph(1000);
        graph->run(1000, 0);
        CHECK(played(notes) == std::vector<Played>{{0, 60, 100}});
    }
}

TEST_CASE("The velocity is that at the start, from 1 to 127, and the pitch keeps what is "
          "between two semitones",
          "[engine][cv][TOOL-51][TOOL-53]")
{
    Built built;
    built.add<Staircase>({}, std::vector<Staircase::Step>{{0, 0.3 / 12.0}});
    built.add<Staircase>({}, std::vector<Staircase::Step>{{0, 10.0}, {200, 0.0}, {400, 5.0}});
    CvTrigger& gate = built.add<CvTrigger>({0.0, 0.0});
    CvNotes& notes = built.add<CvNotes>({0.0, 0.0, 0.0}, true, true);
    for (std::size_t from = 0; from < 3; ++from) {
        built.join(from, 3);
        built.patch.cables.back().input = from == 0   ? CvNotes::pitch
                                          : from == 1 ? CvNotes::velocity
                                                      : CvNotes::gate;
    }
    const auto graph = built.graph(1000);
    for (const std::int64_t at : {100, 300, 500}) {
        gate.press(at, 1.0);
        gate.let_go(at + 50);
    }
    graph->run(1000, 0);
    const auto made = notes.events();
    REQUIRE(made.size() == 6);
    CHECK_THAT(made[0].pitch, WithinAbs(60.3, 1e-9));
    CHECK_THAT(made[1].pitch, WithinAbs(60.3, 1e-9)); // its end says the same
    CHECK(made[0].velocity == 127);
    CHECK(made[2].velocity == 1);
    CHECK(made[4].velocity == 64);
}
