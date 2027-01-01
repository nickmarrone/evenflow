// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/chain_layout.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int widest_mark = 84;

// How many settings stand below each other in this height.
std::size_t rows_in(int height)
{
    return static_cast<std::size_t>(std::max(1, height / card_cell_height));
}

int columns_of(std::size_t settings, std::size_t rows)
{
    return static_cast<int>((settings + rows - 1) / rows);
}

} // namespace

CardPlan card_plan(const CardContent& content, int height)
{
    CardPlan plan;
    if (content.folded) {
        return plan;
    }
    const int top = card_head_height + card_margin / 2;
    const int bottom = height - card_margin / 2;
    const int inside = std::max(0, bottom - top);
    int x = card_margin;
    if (content.buttons > 0) {
        plan.buttons = {x, top, content.buttons, inside};
        x += content.buttons + card_margin;
    }
    // Over the settings, when they still have at least the rows of the least height.
    const bool low = content.picture_height < card_picture_height;
    const int under = inside - content.picture_height - card_margin;
    const bool over = content.picture > 0 && (low || !content.picture_always)
                      && under >= (low ? 4 * card_cell_height
                                       : card_least_height - card_head_height - card_margin);
    if (content.picture > 0 && content.picture_always && !over) {
        plan.picture = {x, top, content.picture, inside};
        x += content.picture + card_margin;
    }
    std::size_t rows = rows_in(over ? under : inside);
    int columns = columns_of(content.settings, rows);
    const auto across = [](int count) { return count * (card_cell_width + card_margin); };
    if (over) { // which may need more columns to be as wide as it has to be
        while (across(columns) - card_margin < content.picture) {
            ++columns;
        }
    }
    // The settings use the width that the head needs in any case.
    bool wider = false;
    if (content.settings > 0) {
        while (x + across(columns + 1) <= content.least
               && columns < static_cast<int>(content.settings)) {
            ++columns;
            wider = true;
        }
    }
    if (wider) {
        rows = std::max<std::size_t>(1, (content.settings + static_cast<std::size_t>(columns) - 1)
                                            / static_cast<std::size_t>(columns));
    }
    if (over) {
        plan.picture = {x, top, across(columns) - card_margin, content.picture_height};
    }
    const int settings_top = over ? top + content.picture_height + card_margin : top;
    for (std::size_t n = 0; n < content.settings; ++n) {
        plan.settings.push_back(
            {x + static_cast<int>(n / rows) * (card_cell_width + card_margin),
             settings_top + static_cast<int>(n % rows) * card_cell_height, card_cell_width,
             card_cell_height});
    }
    x += columns * (card_cell_width + card_margin);
    int folds = 0;
    const int fold_top = card_head_height + 2;
    const int fold_height = std::max(0, height - fold_top - card_gap);
    for (const CardFold& fold : content.folds) {
        FoldPlan one;
        one.area = {0, fold_top, card_fold_width, fold_height};
        if (!fold.folded) { // laid out as a card is
            CardPlan inside_it = card_plan({.settings = fold.settings}, fold_height);
            one.area.width = inside_it.width;
            one.settings = std::move(inside_it.settings);
        }
        folds += one.area.width + card_gap;
        plan.folds.push_back(std::move(one));
    }
    // The parts that fold out stand at the right end, under the head.
    plan.width = std::max(x + folds, content.least);
    int fold_x = plan.width - folds;
    for (FoldPlan& fold : plan.folds) {
        fold.area.x = fold_x;
        for (FrameArea& setting : fold.settings) {
            setting.x += fold_x;
            setting.y += fold_top;
        }
        fold_x += fold.area.width + card_gap;
    }
    return plan;
}

ChainPlan chain_plan(const std::vector<CardContent>& cards, int width, int height)
{
    const int most = std::max(1, (height + card_gap) / (card_least_height + card_gap));
    // As few rows as hold all the cards: fewer rows are taller ones, which have the pictures.
    for (int rows = 1; rows <= most; ++rows) {
        ChainPlan plan;
        const int row_height = (height - (rows - 1) * card_gap) / rows;
        int row = 0;
        int x = 0;
        for (const CardContent& card : cards) {
            CardPlan one = card_plan(card, row_height);
            if (rows > 1 && x > 0 && x + one.width > width) {
                ++row;
                x = 0;
            }
            plan.cards.push_back({x, row * (row_height + card_gap), one.width, row_height});
            plan.width = std::max(plan.width, x + one.width);
            x += one.width + card_gap;
            plan.plans.push_back(std::move(one));
        }
        if (plan.width <= width && row < rows) {
            return plan;
        }
    }
    // Not even then: one row, which scrolls.
    ChainPlan plan;
    for (const CardContent& card : cards) {
        CardPlan one = card_plan(card, height);
        const int x = plan.cards.empty() ? 0 : plan.width + card_gap;
        plan.cards.push_back({x, 0, one.width, height});
        plan.width = x + one.width;
        plan.plans.push_back(std::move(one));
    }
    return plan;
}

ChainStrip chain_strip(const std::vector<FrameArea>& cards, int from, int to, int width,
                       int height)
{
    ChainStrip strip;
    if (cards.empty() || width <= 0) {
        return strip;
    }
    const int each = std::min(widest_mark, width / static_cast<int>(cards.size()));
    int first = -1;
    int last = -1;
    for (std::size_t n = 0; n < cards.size(); ++n) {
        const int place = static_cast<int>(n);
        strip.marks.push_back({place * each, 0, each, height});
        if (cards[n].right() > from && cards[n].x < to) {
            first = first < 0 ? place : first;
            last = place;
        }
    }
    if (first >= 0) {
        strip.frame = {first * each, 0, (last - first + 1) * each, height};
    }
    return strip;
}

std::optional<std::size_t> mark_at(const ChainStrip& strip, int x)
{
    for (std::size_t n = 0; n < strip.marks.size(); ++n) {
        if (x >= strip.marks[n].x && x < strip.marks[n].right()) {
            return n;
        }
    }
    return std::nullopt;
}

} // namespace evenflow::app
