// SPDX-License-Identifier: AGPL-3.0-or-later

// The places of the Timeline (TLN-14 to TLN-17): their flags on the ruler, by mouse and by keys,
// the commands that go to them, Find, and files for each of them.

#include "song.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

using namespace evenflow::test::ui;

namespace {

constexpr int bar_width = 24; // as the Timeline opens

const Path ruler{"Timeline", "Ruler"};
const Path position{"Timeline", "ruler:Position"};
const Path name_field{"Timeline", "editor:Place name"};

AppWindow::Options with_song()
{
    return {.sound = true, .prepare = [](const AppWindow& app) { write_song(app.home() / "Song"); }};
}

Path place(const std::string& name)
{
    return {"Timeline", "Places", "place:" + name};
}

// By the menu of the ruler.
void add_at_bar(AppWindow& app, int bar, const std::string& name)
{
    app.right_click_at(ruler, {bar_width * (bar - 1) + 2, 36});
    app.pick({"Add place here"});
    app.wait_until({"Timeline", "Places"}, "has it",
                   [](const Part& part) { return !part.value.empty(); });
    app.press("ctrl+z"); // it is a step
    app.press("ctrl+shift+z");
    app.right_click_at(ruler, {bar_width * (bar - 1) + 6, 36});
    app.pick({"Rename Place..."});
    app.wait_for(name_field);
    app.type(name);
    app.press("return");
    app.wait_for(place(name));
}

} // namespace

TEST_CASE("Places are added, named, moved, coloured and deleted with the mouse",
          "[ui][TLN-14][TLN-16][TLN-17][sound]")
{
    AppWindow app(with_song());
    open_song(app);
    add_at_bar(app, 5, "Verse");
    app.wait_value(place("Verse"), "5.1");
    add_at_bar(app, 13, "Drop");

    // A click goes there, a drag moves, freely with Alt.
    app.click(place("Drop"));
    app.wait_value(position, "13.1.1");
    app.drag(place("Drop"), 2 * bar_width, 0);
    app.wait_value(place("Drop"), "15.1");
    app.wait_value(position, "13.1.1"); // it was a drag, no click
    app.press("ctrl+z");
    app.wait_value(place("Drop"), "13.1");

    app.right_click(place("Drop"));
    app.pick({"Stop Here"});
    app.wait_value(place("Drop"), "13.1, stops here");
    app.right_click(place("Verse"));
    app.pick({"Colour", "Blue"});
    app.wait_until(place("Verse"), "has its colour",
                   [](const Part& part) { return !part.colour.empty(); });
    app.right_click(place("Verse"));
    app.pick({"Loop to the Next Place"});
    app.wait_value({"Timeline", "loop:Loop range"}, "5.1.1 to 13.1.1");
    app.keep_picture("timeline-places");

    app.right_click(place("Drop"));
    app.pick({"Go There"});
    app.wait_value(position, "13.1.1");
    app.right_click(place("Drop"));
    app.pick({"Delete Place"});
    app.wait_gone(place("Drop"));
}

TEST_CASE("Places are added and gone to with the keys, also while it plays",
          "[ui][TLN-14][TLN-15][TLN-16][sound]")
{
    AppWindow app(with_song());
    open_song(app);
    app.press("ctrl+alt+p");
    app.wait_for(place("Place 1"));
    app.click_at(ruler, {bar_width * 8, 36});
    app.wait_value(position, "9.1.1");
    app.press("ctrl+alt+p");
    app.wait_for(place("Place 2"));
    app.press("ctrl+alt+page up");
    app.wait_value(position, "1.1.1");
    app.press("ctrl+alt+page down");
    app.wait_value(position, "9.1.1");
    app.pick_from_menu({"Edit", "Timeline", "Places", "Go to Place 1"});
    app.wait_value(position, "1.1.1");

    // While it plays one waits for the boundary, and is let go of.
    const auto waits = [](const Part& part) { return part.pending; };
    const auto waits_no_more = [](const Part& part) { return !part.pending; };
    app.choose({"Transport", "Launch quantization"}, "8 bars");
    app.click({"Transport", "button:Play"});
    app.click(place("Place 2"));
    app.wait_until(place("Place 2"), "waits", waits);
    app.keep_picture("timeline-place-waits");
    app.click(place("Place 2"));
    app.wait_until(place("Place 2"), "waits no more", waits_no_more);
    app.press("ctrl+alt+page down");
    app.wait_until(place("Place 2"), "waits", waits);
    app.right_click(place("Place 2"));
    app.pick({"Do Not Go There"});
    app.wait_until(place("Place 2"), "waits no more", waits_no_more);
    app.click(place("Place 2"));
    app.wait_until(place("Place 2"), "waits", waits);
    app.press("ctrl+shift+period");
    app.wait_until(place("Place 2"), "waits no more", waits_no_more);
    app.click({"Transport", "button:Stop"});

    // With the keys on the flags themselves.
    app.click(place("Place 2"));
    app.wait_value(position, "9.1.1");
    app.press("right");
    app.wait_value(place("Place 2"), "10.1");
    app.press("return");
    app.wait_value(position, "10.1.1");
    app.press("f2");
    app.wait_for(name_field);
    app.type("End");
    app.press("return");
    app.wait_for(place("End"));
    app.press("ctrl+left");
    app.wait_until(place("Place 1"), "is selected", [](const Part& part) { return part.selected; });
    app.press("delete");
    app.wait_gone(place("Place 1"));

    // By its name, from the Grid as well.
    app.press("home");
    app.wait_value(position, "1.1.1");
    app.press("ctrl+t");
    app.press("ctrl+f");
    app.wait_until({"Find", "editor:Name"}, "has the keyboard",
                   [](const Part& part) { return part.focused; });
    app.type("end");
    app.wait_for({"Find", "End, Place, bar 10"});
    app.press("return");
    app.wait_until(place("End"), "is selected", [](const Part& part) { return part.selected; });
}

TEST_CASE("Each stretch between places is exported into files of its own",
          "[ui][TLN-16][EXP-3][sound]")
{
    AppWindow app(with_song());
    open_song(app);
    add_at_bar(app, 3, "Verse");
    add_at_bar(app, 7, "Drop");
    app.pick_from_menu({"File", "Export..."});
    const auto in_window = [](const std::string& part) { return Path{"window:Export", part}; };
    const Path apart = in_window("toggle:Files for each place");
    app.wait_for(apart);
    const auto out = app.home() / "Out";
    std::filesystem::create_directories(out);
    app.click(in_window("button:Choose the folder"));
    app.answer_chooser("Choose the folder for the files", out);
    app.click(apart);
    wait_on(app, apart);
    app.keep_picture("export-places");
    app.wait_until(in_window("button:Export"), "can be pressed",
                   [](const Part& part) { return part.enabled; });
    app.click(in_window("button:Export"));
    app.wait_until(in_window("label:Files to come"), "all is written", [](const Part& part) {
        return part.value.find("written") != std::string::npos;
    });
    CHECK(std::filesystem::exists(out / "Song 1 Start Main.wav"));
    CHECK(std::filesystem::exists(out / "Song 2 Verse Main.wav"));
    CHECK(std::filesystem::exists(out / "Song 3 Drop Main.wav"));
}

TEST_CASE("Beside the Grid places are listed under the next change, and gone to from there",
          "[ui][UI-166][TEST-30][sound]")
{
    AppWindow app(with_song());
    open_song(app);
    app.resize_window("Song - Evenflow", {1440, 900});
    add_at_bar(app, 3, "Intro");
    add_at_bar(app, 7, "Verse");
    add_at_bar(app, 13, "Drop");
    app.press("ctrl+t");
    const auto listed = [](const std::string& name) {
        return Path{"Grid", "Next", "Go to", "place:" + name};
    };
    app.wait_for(listed("Drop"));
    CHECK(app.part(listed("Intro")).value.empty());
    app.click(listed("Verse"));
    app.wait_value(listed("Verse"), "here");
    app.keep_picture("places-beside-the-grid");

    // While it plays one waits, in the Grid as on the ruler, and a second click lets go of it.
    app.choose({"Transport", "Launch quantization"}, "8 bars");
    app.click({"Transport", "button:Play"});
    app.click(listed("Drop"));
    app.wait_value(listed("Drop"), "waits");
    app.click({"Transport", "button:Perform"});
    app.wait_value(listed("Drop"), "waits");
    app.keep_picture("places-in-perform");
    app.click(listed("Drop"));
    app.wait_value(listed("Drop"), "");
    app.click({"Transport", "button:Stop"});
    app.click({"Transport", "button:Build"});

    // With Lock on too, and with the keys.
    app.click({"Transport", "button:Lock"});
    app.click(listed("Intro"));
    app.wait_value(listed("Intro"), "here");
    app.click({"Grid", "track:Pad"});
    const Path list{"Grid", "Next", "component:Go to"};
    app.tab_to(list); // onto the one where it is
    app.wait_until(list, "says which one", [](const Part& part) {
        return part.value.find("Intro") != std::string::npos;
    });
    app.press("right");
    app.press("return");
    app.wait_value(listed("Verse"), "here");
}
