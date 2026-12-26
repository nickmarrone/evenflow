// SPDX-License-Identifier: AGPL-3.0-or-later

// The common parts of the window (app/src/look_and_feel.hpp, control_cell.hpp,
// device_card.hpp), on a sheet that has every state of them. How they look is
// compared with docs/design/states-5-every-state.png by eye (TEST-10): the picture
// of the sheet is kept in the build's folder ui-pictures.

#include "app_window.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <vector>

using namespace evenflow::test::ui;
namespace fs = std::filesystem;

namespace {

const std::string sheet = "Every state";

} // namespace

TEST_CASE("Every part says its name, role, value and state", "[ui][UI-60][UI-61][TEST-10]")
{
    AppWindow app({.parts_sheet = true});
    app.wait_for({sheet});
    // All of it stands still, so one look is enough.
    const Look look = app.look();
    const auto only = [&look](const Path& path) {
        const auto found = look.find(path);
        REQUIRE(found.size() == 1);
        return found.front();
    };
    const auto part = [&only](const std::string& name) { return only({sheet, name}); };

    CHECK(part("button:Button, Off").value == "Listen");
    CHECK_FALSE(part("button:Button, Off").on);
    CHECK(part("button:Button, On").on);
    CHECK_FALSE(part("button:Button, Not in use now").enabled);
    CHECK_FALSE(part("toggle:Switch, Off").on);
    CHECK(part("toggle:Switch, On").on);
    CHECK_FALSE(part("toggle:Switch, Not in use now").enabled);
    CHECK(part("button:Tab, Chosen").on);
    CHECK_FALSE(part("button:Tab, Behind").on);
    CHECK(part("choice:Field, Chosen").value == "Phones");
    CHECK(part("choice:Field, The output is not there").value == "Phones (missing)");
    CHECK(part("editor:Field, Typed in").value == "Phones");

    CHECK(only({sheet, "Meter, Silent", "meter:Peak"}).value == "silent");
    CHECK(only({sheet, "Meter, Plays", "meter:Peak"}).value == "-6.0 dB");

    const std::vector<std::string> cells{"Nothing moves it", "An Offset", "A Range",
                                         "Three mappings", "Keyboard focus"};
    for (const std::string& cell : cells) {
        INFO(cell);
        const Path inside{sheet, "Control, " + cell, "slider:Feedback"};
        CHECK(only(inside).value == "42%");
        CHECK(only({sheet, "Control, " + cell, "Feedback value"}).value == "42%");
    }
    CHECK(!look.find({sheet, "Control, Taken over by hand, the Range waits", "Release Feedback"}).empty());
    CHECK(look.find({sheet, "Control, A Range", "Release Feedback"}).empty());
    CHECK(!look.find({sheet, "Control, CV waits to be mapped", "Map Feedback"}).empty());

    const std::vector<std::pair<std::string, std::string>> cards{
        {"On", "On"},         {"Off", "Off"},         {"Selected", "On"},
        {"Frozen", "Frozen"}, {"Loads", "Loading"},   {"Crashed", "Crashed"},
        {"Not installed", "Missing"}, {"Open", "On"}, {"Open, crashed", "Crashed"}};
    for (const auto& [card, state] : cards) {
        INFO(card);
        CHECK(only({sheet, "group:Device, " + card}).value == state);
        CHECK(only({sheet, "group:Device, " + card, "Delay on"}).on == (state != "Off"));
        const std::string fold = card.starts_with("Open") ? "Fold Delay" : "Open Delay";
        CHECK(!look.find({sheet, "group:Device, " + card, "button:" + fold}).empty());
    }

    const fs::path pictures = fs::path(EVENFLOW_UI_FAILURES).parent_path() / "ui-pictures";
    fs::create_directories(pictures);
    app.save_picture(pictures / "every-state.png");
}

TEST_CASE("A part of the sheet is worked as the control it is", "[ui][UI-21][UI-60]")
{
    AppWindow app({.parts_sheet = true});
    app.wait_for({sheet});
    app.click({sheet, "Button, Off"});
    app.wait_until({sheet, "Button, Off"}, "is on", [](const Part& part) { return part.on; });

    const Path cell{sheet, "Control, Nothing moves it"};
    const auto in = [&cell](const std::string& part) {
        Path path = cell;
        path.push_back(part);
        return path;
    };
    app.double_click(in("Feedback value"));
    app.press("ctrl+a");
    app.type("75");
    app.press("return");
    app.wait_value(in("slider:Feedback"), "75%");
    app.drag(in("slider:Feedback"), 30, 0);
    app.wait_until(in("Feedback value"), "follows the slider",
                   [](const Part& part) { return part.value != "75%"; });
}

TEST_CASE("The control with the keyboard focus has a yellow line around it", "[ui][UI-63][TEST-10]")
{
    AppWindow app({.parts_sheet = true});
    app.wait_for({sheet});
    const Path field{sheet, "Field, Typed in"};
    const Part before = app.part(field);
    const Point line{before.x - 4, before.y + before.height / 2};
    const Point gap{before.x - 2, before.y + before.height / 2};
    CHECK(app.colour_at(line) == "12302a"); // the ground
    app.click(field);
    app.wait_until("the line is there", [&] { return app.colour_at(line) == "f4e04d"; });
    CHECK(app.colour_at(gap) == "0b211b"); // the dark gap, over the ground
    // It goes with the focus.
    app.click({sheet, "Control, Nothing moves it", "Feedback value"});
    app.wait_until("the line is gone", [&] { return app.colour_at(line) == "12302a"; });
}
