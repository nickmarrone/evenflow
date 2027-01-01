// SPDX-License-Identifier: AGPL-3.0-or-later

// A step is done when the app has dealt with it and its views show what came of it. Nothing
// here waits for what it expects: each check looks once.

#include "app_window.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>

using namespace evenflow::test::ui;

TEST_CASE("What a step changes shows at the next look", "[ui]")
{
    AppWindow app;
    const Path mute{"Mixer", "Audio 1 mute"};
    for (int n = 0; n < 10; ++n) {
        app.click(mute);
        REQUIRE(app.look().find(mute).size() == 1);
        CHECK(app.look().find(mute).front().on == (n % 2 == 0));
    }

    const Path tempo{"Transport", "slider:Tempo"};
    for (const char* const value : {"97", "140", "63"}) {
        app.enter(tempo, value);
        const auto found = app.look().find(tempo);
        REQUIRE(found.size() == 1);
        CAPTURE(found.front().value, value);
        CHECK(found.front().value.find(value) != std::string::npos);
    }
}

TEST_CASE("A step waits for an app that is held up, and for the keys to come back", "[ui]")
{
    AppWindow app;
    const Path slot{"Grid", "slot:Audio 1, 1"};
    for (int n = 0; n < 5; ++n) {
        app.hold_up(std::chrono::milliseconds(150));
        app.right_click(slot);
        CHECK_FALSE(app.look().find({"menu:"}).empty());
        app.press("escape");
        CHECK(app.look().find({"menu:"}).empty());
        bool keys_nowhere = false;
        const Look seen = app.look();
        for (const Part& part : seen.parts()) {
            keys_nowhere = keys_nowhere || part.keys_nowhere;
        }
        CHECK_FALSE(keys_nowhere);
    }
}
