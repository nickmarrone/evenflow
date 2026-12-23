// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Lock (UI-110, UI-111) in the window. What it holds back is in tests/app/edit_lock_test.cpp.

#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::test::ui;

namespace {

void wait_held_back(AppWindow& app)
{
    app.wait_until({"Status bar", "Message"}, "says that Lock is on", [](const Part& part) {
        return part.value.find("Lock is on") != std::string::npos;
    });
}

} // namespace

TEST_CASE("Lock holds back edits, says so, and lets playing go on", "[ui][UI-110][UI-111]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    app.click({"Transport", "button:Lock"});
    app.wait_until({"Transport", "button:Lock"}, "is on", [](const Part& part) { return part.on; });

    app.click({"Grid", "Add Scene"});
    wait_held_back(app);
    CHECK_FALSE(app.shows({"Grid", "scene:9"}));
    app.press("delete");
    app.right_click({"Grid", "track:Audio 1"});
    app.pick({"Rename track..."});
    CHECK_FALSE(app.shows({"Grid", "editor:Name"}));
    CHECK(app.shows({"Grid", "track:Audio 1"}));

    app.set({"Mixer", "slider:Audio 1 volume"}, "-12");
    app.wait_value({"Mixer", "slider:Audio 1 volume"}, "-12.0 dB");
    app.press("ctrl+z");
    CHECK(app.value({"Mixer", "slider:Audio 1 volume"}) == "-12.0 dB");
    app.click({"Mixer", "button:Audio 1 mute"});
    wait_on(app, {"Mixer", "button:Audio 1 mute"});

    // Another look of the window does not change it; the menu does.
    app.press("ctrl+l");
    app.wait_gone({"Mixer"});
    CHECK(app.part({"Transport", "button:Lock"}).on);
    app.press("ctrl+l");
    app.pick_from_menu({"View", "Lock"});
    wait_off(app, {"Transport", "button:Lock"});
    app.click({"Grid", "Add Scene"});
    app.wait_for({"Grid", "scene:9"});
    app.press("ctrl+z");
    app.wait_gone({"Grid", "scene:9"});
}
