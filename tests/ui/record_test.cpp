// SPDX-License-Identifier: AGPL-3.0-or-later

// Record in the transport bar (REC-1, UI-130).

#include "song.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace evenflow::test::ui;

TEST_CASE("What is launched while Record is on is on the Timeline afterwards",
          "[ui][REC-1][UI-130][sound]")
{
    AppWindow app({.sound = true,
                   .prepare = [](const AppWindow& of) { write_song(of.home() / "Song"); }});
    open_song(app);
    const Path record{"Transport", "button:Record"};
    app.click(record);
    app.wait_until(record, "waits", [](const Part& part) { return part.tip.starts_with("Waits"); });
    app.click({"Transport", "button:Play"});
    app.wait_until(record, "records",
                   [](const Part& part) { return part.tip.starts_with("Records what the Grid plays;"); });
    app.choose({"Transport", "Launch quantization"}, "None");
    app.press("ctrl+t"); // to the Grid
    app.click_at({"Grid", "slot:Keys, 1"}, {10, 15}); // its left edge launches
    app.wait_until({"All back to Timeline"}, "is there", [](const Part&) { return true; });
    app.click({"Transport", "button:Stop"});
    app.wait_until({"Status bar", "Message"}, "says what was recorded", [](const Part& part) {
        return part.value.starts_with("Recorded into the Timeline: Keys, ");
    });
    app.press("ctrl+t");
    app.pick_from_menu({"Edit", "Undo Record"});
    app.pick_from_menu({"Edit", "Redo Record"});
    app.click({"Status bar", "All back to Timeline"});
    app.wait_gone({"Status bar", "All back to Timeline"});
}
