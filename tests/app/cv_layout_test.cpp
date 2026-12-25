// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/cv_layout.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstddef>
#include <cstdlib>
#include <vector>

using namespace evenflow::app;

namespace {

void check_on_it(const ModulePlan& plan, int height)
{
    std::vector<JackPoint> jacks = plan.inputs;
    jacks.insert(jacks.end(), plan.levels.begin(), plan.levels.end());
    jacks.insert(jacks.end(), plan.outputs.begin(), plan.outputs.end());
    for (const JackPoint& jack : plan.inputs) {
        CHECK(jack.y > module_head_height);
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

TEST_CASE("The strips that are drawn on have room for all of it too", "[app][TOOL-35][TOOL-41]")
{
    const int height = GENERATE(module_least_height, 260, 700);
    ModuleContent content{.outputs = 4, .settings = 5, .output_names = 40, .least = 500,
                          .picture = 560, .drawn_on = true};
    SECTION("a curve of segments") { content.inputs = 1; }
    SECTION("channels beside their lanes")
    {
        content.channels = GENERATE(as<std::size_t>{}, 1, 4, 16);
        content.settings = GENERATE(as<std::size_t>{}, 1, 5);
        content.outputs = 2;
    }
    SECTION("rows of gates")
    {
        content.inputs = 2;
        content.output_rows = GENERATE(as<std::size_t>{}, 1, 3, 8);
        content.outputs = 2 * content.output_rows + 1;
    }
    const ModulePlan plan = module_plan(content, height);
    INFO(content.channels << " channels, " << content.output_rows << " rows, " << height);
    check_on_it(plan, height);
    CHECK(plan.settings.size() == content.settings);
    CHECK(plan.outputs.size() == content.outputs + content.channels);
    CHECK(plan.picture.width >= 560);
    CHECK(plan.picture.height >= 60);
    CHECK(plan.picture.bottom() <= height);
    for (const FrameArea& setting : plan.settings) {
        CHECK((setting.y >= plan.picture.bottom() || setting.right() <= plan.picture.x));
    }
}

TEST_CASE("A strip has room for all its jacks and settings, open and folded", "[app][TOOL-41]")
{
    const int height = GENERATE(module_least_height, 260, 700);
    const ModuleContent content{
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
    const ModulePlan plan = module_plan(content, height);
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
    ModuleContent content{.outputs = 1, .settings = 1, .channels = 4};
    const ModulePlan open = module_plan(content, module_least_height);
    CHECK(open.inputs.size() == 4);
    CHECK(open.levels.size() == 4);
    CHECK(open.outputs.size() == 5);
    CHECK(open.outputs[1].y == open.inputs[0].y); // the mix is the first of them
    check_on_it(open, module_least_height);
    content.folded = true;
    const ModulePlan folded = module_plan(content, module_least_height);
    CHECK(folded.inputs.size() == 4);
    CHECK(folded.outputs.size() == 5);
    CHECK(folded.width == module_folded_width);
    check_on_it(folded, module_least_height);
    content.folded = false;
    content.channels = 16; // the most there are
    check_on_it(module_plan(content, module_least_height), module_least_height);
}

TEST_CASE("Rows of strips stand below each other, as many in sight as there is room for",
          "[app][TOOL-68]")
{
    const ModuleContent one{.folded = true, .inputs = 1, .outputs = 1};
    const std::vector<std::vector<ModuleContent>> rows{{one, one, one}, {one}, {one, one}};
    // One row fills a low tab, and the others are below it.
    RackPlan plan = rack_plan(rows, 230);
    CHECK(plan.row_height == 230);
    CHECK(plan.height == 3 * 230 + 2 * module_gap);
    CHECK(plan.width == 3 * module_folded_width + 2 * module_gap);
    CHECK(plan.rows[2][1].area
          == FrameArea{module_folded_width + module_gap, 2 * (230 + module_gap), module_folded_width,
                       230});
    // All of them where it is high.
    plan = rack_plan(rows, 700);
    CHECK(plan.height <= 700);
    CHECK(plan.row_height >= module_least_height);

    // Where a strip that is dragged goes.
    const int second = plan.row_height + module_gap + 5;
    CHECK(rack_place(plan, 10, 10) == RackPlace{0, 0});
    CHECK(rack_place(plan, module_folded_width, 10) == RackPlace{0, 1});
    CHECK(rack_place(plan, 5000, second) == RackPlace{1, 1});
    CHECK(rack_place(plan, 10, 5000) == RackPlace{3, 0}); // a new one
    CHECK(rack_plan({}, 230).height == 0);
}

TEST_CASE("The list of where a module goes stands at its right, and moves nothing",
          "[app][cv][TOOL-41]")
{
    ModuleContent content{.inputs = 1, .outputs = 2, .settings = 3, .input_names = 40,
                          .output_names = 40, .least = 200};
    const ModulePlan before = module_plan(content, 240);
    CHECK(before.goes_to.width == 0);
    content.goes_to = 400;
    const ModulePlan plan = module_plan(content, 240);
    CHECK(plan.outputs == before.outputs);
    CHECK(plan.inputs == before.inputs);
    CHECK(plan.goes_to.x == before.width);
    CHECK(plan.goes_to.width == 400);
    CHECK(plan.goes_to.right() <= plan.width);
    CHECK(plan.goes_to.bottom() <= 240);
}
