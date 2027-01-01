// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/grid_layout.hpp>
#include <evenflow/app/window_frame.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace evenflow::app;

namespace {

// Strips with four rows that can go, and a lower area that needs 252.
constexpr FrameNeeds needs{.strips_least = 112, .strips_whole = 220, .lower_least = 252,
                           .lower_wanted = 344};

} // namespace

TEST_CASE("The areas of the window fill it from top to bottom", "[app][UI-50]")
{
    for (const auto& [width, height] : {std::pair{1280, 720}, {1440, 800}, {1920, 1080}, {2560, 1440}}) {
        CAPTURE(width, height);
        const Frame frame = frame_of(width, height, FrameChoices{}, needs);
        CHECK(frame.transport == FrameArea{0, 0, width, frame_transport_height});
        CHECK(frame.left.y == frame.transport.bottom());
        CHECK(frame.left.bottom() == frame.status.y);
        CHECK(frame.grid.x == frame.left.right());
        CHECK(frame.grid.right() == width);
        CHECK(frame.grid.y == frame.transport.bottom());
        CHECK(frame.strips.y == frame.grid.bottom());
        CHECK(frame.lower.y == frame.strips.bottom());
        CHECK(frame.lower.x == frame.left.right());
        CHECK(frame.lower.bottom() == frame.status.y);
        CHECK(frame.status == FrameArea{0, height - frame_status_height, width, frame_status_height});
    }
}

TEST_CASE("The left panel folds by itself in a narrow window", "[app][UI-53]")
{
    CHECK_FALSE(frame_of(1599, 1000, {}, needs).left_open);
    CHECK(frame_of(1600, 1000, {}, needs).left_open);
    // The user's word goes at any size.
    CHECK(frame_of(1280, 720, {.left_open = true}, needs).left_open);
    CHECK_FALSE(frame_of(2560, 1440, {.left_open = false}, needs).left_open);
    CHECK(frame_of(1280, 720, {.left_open = false}, needs).left.width == frame_left_folded);
    CHECK(frame_of(1280, 720, {.left_open = true}, needs).left.width == frame_left_open);
}

TEST_CASE("The browser has a width of its own, leaves the Grid room, and is closed in Perform",
          "[app][UI-165]")
{
    const FrameChoices open{.left_open = true, .browser = true};
    CHECK(frame_of(1280, 720, open, needs).left.width == frame_left_open);
    FrameChoices wide = open;
    wide.browser_width = 2000;
    CHECK(frame_of(2560, 1440, wide, needs).left.width == frame_left_most);
    for (const int width : {1280, 1440, 1920}) {
        CAPTURE(width);
        // The Scenes, four tracks, the Returns and Main.
        CHECK(frame_of(width, 720, wide, needs).grid.width >= 860);
    }
    wide.browser_width = 10;
    CHECK(frame_of(1440, 800, wide, needs).left.width == frame_left_least);
    // CV keeps its own.
    wide.browser = false;
    CHECK(frame_of(2560, 1440, wide, needs).left.width == frame_left_open);

    FrameChoices perform = open;
    perform.layout = WindowLayout::perform;
    CHECK_FALSE(frame_of(1440, 800, perform, needs).left_open);
    perform.browser_in_perform = true;
    CHECK(frame_of(1440, 800, perform, needs).left_open);

    FrameChoices kept = open;
    kept.browser_width = 300;
    CHECK(frame_choices_from_text(to_text(kept)) == kept);
}

TEST_CASE("The folded left panel is wider in Patch view, with room for the jacks", "[app][UI-94]")
{
    const Frame patched = frame_of(1440, 800, {.left_open = false, .patch_view = true}, needs);
    CHECK(patched.left.width == frame_left_folded_with_jacks);
    CHECK(patched.grid.x == frame_left_folded_with_jacks);
    CHECK(frame_of(1440, 800, {.left_open = true, .patch_view = true}, needs).left.width
          == frame_left_open);
}

TEST_CASE("In a lower window the strips shrink first, then the lower area, then the Grid",
          "[app][UI-53]")
{
    Frame before = frame_of(1440, 1300, {}, needs);
    CHECK(before.strips.height == needs.strips_whole);
    CHECK(before.lower.height == needs.lower_wanted);
    for (int height = 1299; height >= frame_least_height; --height) {
        CAPTURE(height);
        const Frame now = frame_of(1440, height, {}, needs);
        // No area grows as the window shrinks.
        CHECK(now.strips.height <= before.strips.height);
        CHECK(now.lower.height <= before.lower.height);
        CHECK(now.grid.height <= before.grid.height);
        if (now.lower.height < needs.lower_wanted) {
            CHECK(now.strips.height == needs.strips_least);
        }
        if (now.grid.height < frame_grid_wanted) {
            CHECK(now.lower.height == needs.lower_least);
        }
        before = now;
    }
    CHECK(before.grid.height >= frame_grid_least);
}

TEST_CASE("Perform gives the Grid room for its large Scenes, and is remembered",
          "[app][UI-51][UI-52][UI-100]")
{
    constexpr FrameNeeds strips{.strips_least = 112, .strips_whole = 134, .lower_least = 120,
                                .lower_wanted = 130};
    const FrameChoices perform{.layout = WindowLayout::perform};
    const Frame frame = frame_of(1440, 800, perform, strips);
    // Eight Scenes on a laptop, with one row of controls under them.
    CHECK(frame.grid.height >= grid_layout::perform_sizes.slots_y()
                                   + grid_layout::content_height(8, grid_layout::perform_sizes.slot_height));
    CHECK(frame.left.width == frame_left_folded_in_perform);
    CHECK(frame.lower.bottom() == frame.status.y);

    CHECK(FrameChoices{}.layout == WindowLayout::build); // the first time
    CHECK(frame_choices_from_text(to_text(perform)) == perform);
    CHECK(frame_choices_from_text(to_text(FrameChoices{}) + "layout\tsideways\n")
          == FrameChoices{});
}

TEST_CASE("The lower area takes the height it is dragged to, within the window",
          "[app][UI-54][UI-103]")
{
    CHECK(frame_of(1440, 1000, {.lower_height = 400}, needs).lower.height == 400);
    // Never so tall that the Grid is lost, nor too short for its cards.
    const Frame tall = frame_of(1440, 800, {.lower_height = 5000}, needs);
    CHECK(tall.grid.height == frame_grid_least);
    CHECK(tall.strips.height == needs.strips_least);
    CHECK(frame_of(1440, 800, {.lower_height = 10}, needs).lower.height == needs.lower_least);
    // Perform, whose tabs need less, has a height of its own.
    const FrameChoices both{.layout = WindowLayout::perform, .lower_height = 400,
                            .lower_height_in_perform = 300};
    CHECK(frame_of(1440, 1000, both, needs).lower.height == 300);
}

TEST_CASE("The lower area can fill the window under the transport", "[app][UI-54]")
{
    const Frame frame = frame_of(1440, 800, {.lower_height = 300, .lower_fills = true}, needs);
    CHECK(frame.lower.y == frame.transport.bottom());
    CHECK(frame.lower.bottom() == frame.status.y);
    CHECK(frame.grid.height == 0);
    CHECK(frame.strips.height == 0);
    CHECK(frame.transport.height == frame_transport_height);
}

TEST_CASE("The strips can be given room for all their rows", "[app][UI-76]")
{
    CHECK(frame_of(1440, 800, {}, needs).strips.height == needs.strips_least);
    const Frame shown = frame_of(1440, 800, {.strips_whole = true}, needs);
    CHECK(shown.strips.height == needs.strips_whole);
    CHECK(shown.grid.height >= frame_grid_least);
    CHECK(shown.lower.height >= needs.lower_least);
    // What there is, where that is not enough.
    const Frame low = frame_of(1280, frame_least_height, {.strips_whole = true}, needs);
    CHECK(low.strips.height >= needs.strips_least);
    CHECK(low.grid.height >= frame_grid_least);
    CHECK(low.lower.height >= needs.lower_least);
}

TEST_CASE("The sizes of the window are kept as text", "[app][UI-55]")
{
    const FrameChoices choices{.timeline = true, .left_open = false, .lower_height = 412,
                               .lower_height_in_perform = 230, .lower_fills = true,
                               .strips_whole = true, .patch_view = true,
                               .all_cables = true, .cable_opacity = 35,
                               .hidden_rows = {"delays", "sends"}};
    CHECK(frame_choices_from_text(to_text(choices)) == choices);
    CHECK(frame_choices_from_text(to_text(FrameChoices{})) == FrameChoices{});
    // A line of a newer version loses nothing else.
    CHECK(frame_choices_from_text(to_text(choices) + "newer\t40\n") == choices);
    // An opacity that cannot be is left as it starts.
    for (const char* const wrong : {"-1", "101", "much"}) {
        CAPTURE(wrong);
        CHECK(frame_choices_from_text(to_text(FrameChoices{}) + "cable_opacity\t" + wrong + "\n")
              == FrameChoices{});
    }
    CHECK_FALSE(frame_choices_from_text("something else").has_value());
}
