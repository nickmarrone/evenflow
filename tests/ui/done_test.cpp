// SPDX-License-Identifier: AGPL-3.0-or-later

// A step is done when the app has dealt with it and its views show what came of it. Nothing
// here waits for what it expects: each check looks once.

#include "app_window.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <stop_token>
#include <string>
#include <thread>

#include <signal.h>

using namespace evenflow::test::ui;
using namespace std::chrono_literals;

namespace {

// Lets the app run for only a part of the time, as a sanitizer on a busy machine does.
class SlowedDown {
public:
    explicit SlowedDown(AppWindow& app)
        : thread_([pid = app.process().pid()](const std::stop_token& stop) {
              while (!stop.stop_requested()) {
                  (void)::kill(pid, SIGSTOP);
                  std::this_thread::sleep_for(400ms);
                  (void)::kill(pid, SIGCONT);
                  std::this_thread::sleep_for(10ms);
              }
          })
    {
    }

private:
    std::jthread thread_; // ends with the app running
};

} // namespace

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

TEST_CASE("A click is a click however slow the app is", "[ui]")
{
    AppWindow app;
    const Path tempo{"Transport", "slider:Tempo"};
    const SlowedDown slowed(app);
    // A button that is down for long opens no field, and what is typed then goes elsewhere.
    for (const std::string value : {"97", "140", "63"}) {
        app.enter(tempo, value);
        app.wait_value(tempo, value + ".00 BPM");
    }
}
