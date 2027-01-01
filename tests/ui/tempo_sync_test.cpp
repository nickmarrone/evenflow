// SPDX-License-Identifier: AGPL-3.0-or-later

// The button and the window of Tempo sync (UI-167, SYNC-19 to 23), with a program beside the
// app in a network of their own.

#include "app_window.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <string>

using namespace evenflow::test::ui;

TEST_CASE("Tempo sync is switched on in its window, and says who is there",
          "[ui][sound][UI-167][SYNC-19][SYNC-21][SYNC-22][SYNC-23]")
{
    if (std::system("bwrap --dev-bind / / --unshare-net true > /dev/null 2>&1") != 0) {
        SKIP("bubblewrap (bwrap) is missing, or may not make a network of its own");
    }
    AppWindow app({.sound = true, .beside_peer = true});
    // What the song has for the tempo gives way to what the others set.
    app.pick_from_menu({"View", "Timeline"});
    app.click({"Timeline", "button:Tempo"});
    app.click_at({"Timeline", "Ruler"}, {200, 36}); // anywhere but at the start
    app.click({"Timeline", "Add tempo change"});
    app.press("return");
    app.type("90");
    app.press("return");
    app.wait_value({"Transport", "slider:Tempo"}, "90.00 BPM");
    const Path button{"Transport", "button:Tempo sync"};
    const auto in = [](const std::string& part) { return Path{"window:Tempo sync", part}; };
    app.click(button);
    app.wait_value(in("Who is there"),
                   "Shares the tempo and the beat with others on the network that speak Link");
    app.click(in("toggle:Tempo sync"));
    app.wait_value(in("Who is there"), "with 1 other");
    // The other was there first.
    app.wait_value({"Transport", "slider:Tempo"}, "97.00 BPM");
    app.wait_value(in("Tempo from the others"), "One of the others changed the tempo to 97.00");
    app.wait_for(in("button:Release the tempo"));
    app.click(in("toggle:Start and stop together"));
    app.choose(in("choice:Starts on every"), "8 beats");
    app.wait_value(in("choice:Starts on every"), "8 beats");
    app.keep_picture("tempo-sync");
    app.click(in("button:Release the tempo"));
    app.wait_gone(in("button:Release the tempo"));
    app.wait_value({"Transport", "slider:Tempo"}, "90.00 BPM");
    app.click(in("toggle:Tempo sync"));
    app.wait_value(in("Who is there"),
                   "Shares the tempo and the beat with others on the network that speak Link");
    app.wait_value(in("About Tempo sync"), "");
    app.wait_until(button, "is off", [](const Part& part) { return !part.on; });
}
