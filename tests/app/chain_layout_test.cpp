// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/chain_layout.hpp>

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace evenflow::app;

namespace {

// The height for the cards when the window is 1440 x 800, and the width beside the panel.
constexpr int laptop_height = card_least_height;
constexpr int laptop_width = 1386;

bool apart(const FrameArea& a, const FrameArea& b)
{
    return a.right() <= b.x || b.right() <= a.x || a.bottom() <= b.y || b.bottom() <= a.y;
}

// Everything on a card is within it, and no two things share a point.
void check_plan(const CardPlan& plan, int height)
{
    std::vector<FrameArea> all;
    for (const FrameArea& one : {plan.buttons, plan.picture}) {
        if (one.width > 0) {
            all.push_back(one);
        }
    }
    all.insert(all.end(), plan.settings.begin(), plan.settings.end());
    for (const FoldPlan& fold : plan.folds) {
        all.push_back(fold.area);
    }
    for (std::size_t n = 0; n < all.size(); ++n) {
        CAPTURE(n);
        CHECK(all[n].x >= 0);
        CHECK(all[n].y >= card_head_height);
        CHECK(all[n].right() <= plan.width);
        CHECK(all[n].bottom() <= height);
        for (std::size_t m = 0; m < n; ++m) {
            CHECK(apart(all[n], all[m]));
        }
    }
}

} // namespace

TEST_CASE("Every setting of an open card has a place, at any height", "[app][UI-81]")
{
    for (const std::size_t settings : {1U, 5U, 12U, 15U, 16U, 42U}) {
        for (int height = card_least_height; height <= 900; height += 50) {
            CAPTURE(settings, height);
            const CardContent content{.settings = settings, .buttons = 104, .least = 300,
                                      .picture = 290, .folds = {{.folded = false, .settings = 9}, {.folded = true, .settings = 4}}};
            const CardPlan plan = card_plan(content, height);
            CHECK(plan.settings.size() == settings);
            CHECK(plan.folds.size() == 2);
            CHECK(plan.folds[0].settings.size() == 9);
            CHECK(plan.folds[1].settings.empty());
            for (const FrameArea& one : plan.folds[0].settings) {
                CHECK(one.x >= plan.folds[0].area.x);
                CHECK(one.right() <= plan.folds[0].area.right());
                CHECK(one.bottom() <= plan.folds[0].area.bottom());
            }
            check_plan(plan, height);
        }
    }
    // Five below each other at the least height.
    const CardPlan plan = card_plan({.settings = 6}, card_least_height);
    CHECK(plan.settings[4].x == plan.settings[0].x);
    CHECK(plan.settings[5].x > plan.settings[0].x);
    CHECK(plan.settings[5].y == plan.settings[0].y);
}

TEST_CASE("A card has its picture when it is tall enough", "[app][UI-81]")
{
    const CardContent filter{.settings = 15, .picture = 290};
    CHECK(card_plan(filter, card_least_height).picture.width == 0);
    const CardPlan tall = card_plan(filter, 480);
    CHECK(tall.picture.width >= 290);
    CHECK(tall.picture.height == card_picture_height);
    CHECK(tall.settings.front().y >= tall.picture.bottom());

    // One that is worked by its picture always has it.
    // A low one keeps four rows under it, and is at their side where they have no room.
    const CardContent pattern{
        .settings = 11, .picture = 396, .picture_always = true, .picture_height = 92};
    const CardPlan over = card_plan(pattern, 290);
    CHECK(over.picture.height == 92);
    CHECK(over.settings.front().y > over.picture.y + 92);
    CHECK(over.width < 520);
    check_plan(over, 290);
    CHECK(card_plan(pattern, card_least_height).picture.width == 396);
    check_plan(card_plan(pattern, card_least_height), card_least_height);

    const CardContent equaliser{.settings = 7, .picture = 400, .picture_always = true};
    CHECK(card_plan(equaliser, card_least_height).picture.width == 400);
    check_plan(card_plan(equaliser, card_least_height), card_least_height);
}

TEST_CASE("Eight folded cards fit beside each other on a laptop", "[app][UI-81]")
{
    const std::vector<CardContent> eight(8, CardContent{.folded = true, .settings = 15});
    const ChainPlan plan = chain_plan(eight, laptop_width, laptop_height);
    CHECK(plan.width <= laptop_width);
    for (std::size_t n = 1; n < plan.cards.size(); ++n) {
        CHECK(plan.cards[n].x >= plan.cards[n - 1].right());
        CHECK(plan.cards[n].y == 0);
    }
    // And with two of them open, as drawn.
    auto two_open = eight;
    two_open[5].folded = two_open[6].folded = false;
    CHECK(chain_plan(two_open, laptop_width, laptop_height).width <= laptop_width);
}

TEST_CASE("The cards take another row when they are too wide and there is height for it",
          "[app][UI-81]")
{
    const std::vector<CardContent> cards(6, CardContent{.settings = 15, .picture = 290});
    const int height = 2 * card_least_height + card_gap;
    const ChainPlan low = chain_plan(cards, laptop_width, height - 1);
    for (const FrameArea& card : low.cards) {
        CHECK(card.y == 0);
        CHECK(card.height == height - 1);
    }
    const ChainPlan two = chain_plan(std::vector<CardContent>(5, cards[0]), 1540, height);
    CHECK(two.width <= 1540);
    CHECK(two.cards.front().y == 0);
    CHECK(two.cards.back().y == card_least_height + card_gap);
    for (std::size_t n = 0; n < two.cards.size(); ++n) {
        CHECK(two.cards[n].bottom() <= height);
        for (std::size_t m = 0; m < n; ++m) {
            CHECK(apart(two.cards[n], two.cards[m]));
        }
    }
    // Where not even two rows are enough, there is one, which scrolls.
    const ChainPlan many =
        chain_plan(std::vector<CardContent>(12, cards[0]), laptop_width, height);
    CHECK(many.width > laptop_width);
    CHECK(many.cards.back().y == 0);
}

TEST_CASE("The strip of the chain has a mark for each Device and frames those in sight",
          "[app][UI-82]")
{
    std::vector<FrameArea> cards;
    for (int n = 0; n < 6; ++n) {
        cards.push_back({n * 500, 0, 494, laptop_height});
    }
    const ChainStrip strip = chain_strip(cards, 600, 1600, 1000, 26);
    CHECK(strip.marks.size() == 6);
    CHECK(strip.frame.x == strip.marks[1].x);
    CHECK(strip.frame.right() == strip.marks[3].right());
    CHECK(mark_at(strip, strip.marks[4].x + 3) == 4U);
    CHECK_FALSE(mark_at(strip, strip.marks[5].right()));
    // With little room the marks get narrower.
    CHECK(chain_strip(cards, 0, 400, 240, 26).marks.back().right() <= 240);
    CHECK(chain_strip({}, 0, 400, 240, 26).marks.empty());
}
