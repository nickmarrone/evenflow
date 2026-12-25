// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/cv_layout.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstddef>
#include <cstdlib>
#include <vector>

using namespace evenflow::app;

namespace {

void check_on_it(const StripPlan& plan, int height)
{
    std::vector<JackPoint> jacks = plan.inputs;
    jacks.insert(jacks.end(), plan.levels.begin(), plan.levels.end());
    jacks.insert(jacks.end(), plan.outputs.begin(), plan.outputs.end());
    for (const JackPoint& jack : plan.inputs) {
        CHECK(jack.y > strip_head_height);
    }
    for (std::size_t a = 0; a < jacks.size(); ++a) {
        INFO("jack " << a << " at " << jacks[a].x << ", " << jacks[a].y);
        CHECK(jacks[a].x >= 10);
        CHECK(jacks[a].x <= plan.width - 10);
        CHECK(jacks[a].y <= height - 10);
        for (std::size_t b = 0; b < a; ++b) { // none hides another
            CHECK((std::abs(jacks[a].x - jacks[b].x) >= 24 || std::abs(jacks[a].y - jacks[b].y) >= 24));
        }
    }
    for (const std::vector<FrameArea>* const areas : {&plan.settings, &plan.channels}) {
        for (const FrameArea& area : *areas) {
            CHECK(area.right() <= plan.width);
            CHECK(area.bottom() <= height);
        }
    }
}

} // namespace

TEST_CASE("A strip has room for all its jacks and settings, open and folded", "[app][TOOL-41]")
{
    const int height = GENERATE(strip_least_height, 260, 700);
    const StripContent content{
        .folded = GENERATE(false, true),
        .inputs = GENERATE(as<std::size_t>{}, 0, 2, 9),
        .outputs = GENERATE(as<std::size_t>{}, 1, 6, 68),
        .settings = GENERATE(as<std::size_t>{}, 0, 3, 24),
        .patched_settings = GENERATE(as<std::size_t>{}, 0, 3),
        .input_names = 30,
        .output_names = 60,
        .least = 220,
        .picture = GENERATE(0, 132),
    };
    if (content.settings < content.patched_settings) {
        return;
    }
    INFO(content.inputs << " in, " << content.outputs << " out, " << content.settings
                        << " settings, folded " << content.folded << ", " << height << " high");
    const StripPlan plan = strip_plan(content, height);
    CHECK(plan.outputs.size() == content.outputs);
    if (content.folded) {
        CHECK(plan.inputs.size() == content.inputs + content.patched_settings);
    } else {
        CHECK(plan.inputs.size() == content.inputs);
        CHECK(plan.settings.size() == content.settings);
        CHECK(plan.width >= content.least);
        for (const FrameArea& setting : plan.settings) {
            CHECK(setting.y >= plan.picture.bottom());
        }
    }
    check_on_it(plan, height);
}

TEST_CASE("A mixer has four inputs and five outputs on its strip, folded too",
          "[app][TOOL-41][TOOL-8][TOOL-37]")
{
    StripContent content{.outputs = 1, .settings = 1, .channels = 4};
    const StripPlan open = strip_plan(content, strip_least_height);
    CHECK(open.inputs.size() == 4);
    CHECK(open.levels.size() == 4);
    CHECK(open.outputs.size() == 5);
    CHECK(open.outputs[1].y == open.inputs[0].y); // the mix is the first of them
    check_on_it(open, strip_least_height);
    content.folded = true;
    const StripPlan folded = strip_plan(content, strip_least_height);
    CHECK(folded.inputs.size() == 4);
    CHECK(folded.outputs.size() == 5);
    CHECK(folded.width == strip_folded_width);
    check_on_it(folded, strip_least_height);
    content.folded = false;
    content.channels = 16; // the most there are
    check_on_it(strip_plan(content, strip_least_height), strip_least_height);
}

TEST_CASE("Rows of strips stand below each other, as many in sight as there is room for",
          "[app][TOOL-68]")
{
    const StripContent one{.folded = true, .inputs = 1, .outputs = 1};
    const std::vector<std::vector<StripContent>> rows{{one, one, one}, {one}, {one, one}};
    // One row fills a low tab, and the others are below it.
    RackPlan plan = rack_plan(rows, 230);
    CHECK(plan.row_height == 230);
    CHECK(plan.height == 3 * 230 + 2 * strip_gap);
    CHECK(plan.width == 3 * strip_folded_width + 2 * strip_gap);
    CHECK(plan.rows[2][1].area
          == FrameArea{strip_folded_width + strip_gap, 2 * (230 + strip_gap), strip_folded_width,
                       230});
    // All of them where it is high.
    plan = rack_plan(rows, 700);
    CHECK(plan.height <= 700);
    CHECK(plan.row_height >= strip_least_height);

    // Where a strip that is dragged goes.
    const int second = plan.row_height + strip_gap + 5;
    CHECK(rack_place(plan, 10, 10) == RackPlace{0, 0});
    CHECK(rack_place(plan, strip_folded_width, 10) == RackPlace{0, 1});
    CHECK(rack_place(plan, 5000, second) == RackPlace{1, 1});
    CHECK(rack_place(plan, 10, 5000) == RackPlace{3, 0}); // a new one
    CHECK(rack_plan({}, 230).height == 0);
}
