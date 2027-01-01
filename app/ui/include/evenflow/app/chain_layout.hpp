// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/window_frame.hpp>

#include <cstddef>
#include <optional>
#include <vector>

namespace evenflow::app {

// Where the cards of a chain stand, and what is on them (UI-81, UI-82). In points.
inline constexpr int card_folded_width = 40;
inline constexpr int card_head_height = 32;
inline constexpr int card_cell_width = 142;
inline constexpr int card_cell_height = 34;
inline constexpr int card_gap = 6;         // between two cards
inline constexpr int card_margin = 12;     // around what is on a card, and between columns
inline constexpr int card_least_height = 214; // the head and five settings
inline constexpr int card_picture_height = 128;

// A part that folds out at the right of a card, such as a sidechain, with settings of its own.
struct CardFold {
    bool folded = false;
    std::size_t settings = 0;
    friend bool operator==(const CardFold&, const CardFold&) = default;
};
inline constexpr int card_fold_width = 34; // of one that is folded

// What a card has to show.
struct CardContent {
    bool folded = false;
    std::size_t settings = 0;
    int buttons = 0;        // the width of what stands left of the settings; 0 for nothing
    int least = 0;          // the width its head needs
    int picture = 0;        // the least width of its picture; 0 for none
    bool picture_always = false; // it works by its picture, which stands left of the settings
    // Of a low one, which stands over the settings where four rows of them have room under it.
    int picture_height = card_picture_height;
    std::vector<CardFold> folds{}; // from left to right
    friend bool operator==(const CardContent&, const CardContent&) = default;
};

struct FoldPlan {
    FrameArea area;
    std::vector<FrameArea> settings; // none while it is folded
};

// Where things are on it, from the card's own corner. All the settings always have a
// place: a card gets wider, and nothing on it scrolls.
struct CardPlan {
    int width = card_folded_width;
    FrameArea buttons;
    FrameArea picture; // empty while there is no room for it
    std::vector<FrameArea> settings; // in columns, from top to bottom
    std::vector<FoldPlan> folds;
};
[[nodiscard]] CardPlan card_plan(const CardContent& content, int height);

// The cards beside each other, and in more rows where the area is tall enough for them:
// `width` is that of the area, which they may exceed only when there is one row.
struct ChainPlan {
    std::vector<FrameArea> cards;
    std::vector<CardPlan> plans;
    int width = 0;
};
[[nodiscard]] ChainPlan chain_plan(const std::vector<CardContent>& cards, int width, int height);

// The strip of the whole chain (UI-82): a mark for each Device, and a frame around what is
// in sight of them. `cards` are where they stand in all, `from` and `to` what is in sight.
struct ChainStrip {
    std::vector<FrameArea> marks;
    FrameArea frame;
};
[[nodiscard]] ChainStrip chain_strip(const std::vector<FrameArea>& cards, int from, int to,
                                     int width, int height);
// The mark at this place.
[[nodiscard]] std::optional<std::size_t> mark_at(const ChainStrip& strip, int x);

} // namespace evenflow::app
