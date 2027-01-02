// SPDX-License-Identifier: AGPL-3.0-or-later

// The main window: its parts, its menus and its shortcuts (UI-1, UI-2, UI-20).

#include "../support/processes.hpp"
#include "app_window.hpp"
#include "material.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::test::ui;

namespace {

const Path play{"Transport", "button:Play"};

std::vector<std::string> items_of_the_open_menu(const AppWindow& app)
{
    std::vector<std::string> items;
    for (const Part& item : app.look().find({"menu:", "menu item:"})) {
        items.push_back(item.name);
    }
    return items;
}

} // namespace

TEST_CASE("The window has its parts where the spec says", "[ui][UI-2][UI-50][UI-56][UI-57]")
{
    AppWindow app;
    const Part transport = app.part({"Transport"});
    const Part grid = app.part({"Grid"});
    const Part mixer = app.part({"Mixer"});
    const Part chain = app.part({"Chain", "Cards"});
    const Part left = app.part({"Left panel"});
    const Part lower = app.part({"Lower area"});
    const Part status = app.part({"Status bar"});
    CHECK(transport.y < grid.y);
    CHECK(grid.y < mixer.y);
    CHECK(mixer.y < chain.y);
    CHECK(lower.y < chain.y);
    CHECK(lower.y + lower.height == status.y);
    CHECK(left.x + left.width == grid.x);
    CHECK(left.x + left.width == lower.x);
    CHECK(left.y + left.height == status.y);
    for (const char* tab : {"Show the chain", "Show the clip", "Show the Scene",
                            "Show the CV"}) {
        INFO(tab);
        CHECK(app.shows({"Lower area", tab}));
    }

    // A mixer strip is under its Grid column.
    const Part column = app.part({"Grid", "track:Audio 1"});
    const Part name = app.part({"Mixer", "Audio 1 volume"});
    CHECK(name.centre().x > column.x);
    CHECK(name.centre().x < column.x + column.width);

    for (const char* control : {"menu bar:", "Play", "Stop", "Stop all sound", "Position",
                                "slider:Tempo", "Beats in a bar", "Beat length",
                                "Launch quantization", "button:Metronome", "Metronome volume",
                                "button:Next Actions"}) {
        INFO(control);
        CHECK(app.shows({"Transport", control}));
    }
    for (const char* figure : {"Problems", "Message", "Clock out", "Dropouts", "CPU load",
                               "Saved", "Audio", "Settings..."}) {
        INFO(figure);
        CHECK(app.shows({"Status bar", figure}));
    }
    CHECK(app.shows({"window:Untitled - Evenflow"}));
}

TEST_CASE("The lower area shows what is selected", "[ui][UI-4][UI-80]")
{
    AppWindow app;
    app.click({"Grid", "+ Track"});
    app.pick({"Add MIDI Track"});
    app.wait_for({"Grid", "track:MIDI 1"});
    app.click({"Grid", "track:MIDI 1"});
    app.wait_value({"Chain", "Track"}, "MIDI 1");
    CHECK_FALSE(app.shows({"component:Clip"}));

    app.click({"Grid", "slot:MIDI 1, 1"});
    app.wait_value({"component:Clip", "editor:Name"}, "MIDI clip");
    CHECK_FALSE(app.shows({"Chain"}));
    // Room for some notes beside the Grid, and for more than an octave without it.
    const Path notes{"component:Clip", "notes:Notes"};
    CHECK(app.part(notes).height >= 8 * 10);
    app.click({"Fill the window"});
    app.wait_until(notes, "is taller", [](const Part& part) { return part.height >= 13 * 10; });
    app.click({"Fill the window"});
    app.wait_for({"Grid"});

    // By hand, and back by selecting the same clip again.
    app.click({"Show the chain"});
    app.wait_value({"Chain", "Track"}, "MIDI 1");
    CHECK(app.part({"Show the chain"}).on);
    CHECK_FALSE(app.shows({"component:CV"}));
    app.click({"Grid", "slot:MIDI 1, 1"});
    app.wait_for({"component:Clip", "editor:Name"});
    CHECK(app.part({"Show the clip"}).on);
    app.click({"Show the chain"});
    app.click({"Show the clip"});
    app.wait_for({"component:Clip", "editor:Name"});
    app.click({"Grid", "track:Audio 1"});
    app.wait_value({"Chain", "Track"}, "Audio 1");

    app.click({"Grid", "scene:2"});
    // A Scene leaves the tab as it is.
    app.wait_value({"Chain", "Hint"}, "Select a track, or Main, to see its chain.");
    CHECK(app.part({"Show the chain"}).on);
    app.click({"Show the Scene"});
    app.wait_value({"component:Scene", "Scene shown"}, "Scene 2");
    CHECK_FALSE(app.shows({"Chain"}));

    // A Source shows its tab, also when it was selected already.
    add_source(app, "LFO", "Project LFO 1");
    app.wait_value({"component:CV", "LFO name"}, "Project LFO 1");
    app.click({"Open left panel"});
    app.click({"Show the chain"});
    app.click(listed("Project LFO 1"));
    app.wait_value({"component:CV", "LFO name"}, "Project LFO 1");
    CHECK(app.part({"Show the CV"}).on);
    CHECK_FALSE(app.shows({"Chain"}));
}

TEST_CASE("At every allowed size each area can be used", "[ui][UI-53]")
{
    AppWindow app;
    const std::string title = "Untitled - Evenflow";
    // The least size, a 13-inch MacBook's, and a wide one.
    for (const auto& [asked, left] : {std::pair{Point{1280, 720}, 40}, {{1440, 800}, 40},
                                      {{1700, 1000}, 244}}) {
        INFO(asked.x << " x " << asked.y);
        app.resize_window(title, asked);
        const int width = asked.x;
        app.wait_until({"Transport"}, "is as wide as the window",
                       [width](const Part& part) { return part.width == width; });
        const Part transport = app.part({"Transport"});
        CHECK(app.part({"Left panel"}).width == left);
        for (const char* control : {"Play", "Stop", "Stop all sound", "button:Next Actions"}) {
            INFO(control);
            const Part button = app.part({"Transport", control});
            CHECK(button.x + button.width <= transport.x + transport.width);
        }
        CHECK(app.part({"Grid"}).height >= 180);
        CHECK(app.part({"Mixer"}).height >= 112);
        CHECK(app.part({"Lower area"}).height >= 252);
        const Part status = app.part({"Status bar"});
        const Part window = app.part({"window:" + title});
        CHECK(status.y + status.height == window.y + window.height);
    }
}

TEST_CASE("One tab of the lower area is lit, the one that shows", "[ui][UI-80]")
{
    AppWindow app;
    const std::vector<std::string> tabs{"Show the chain", "Show the clip", "Show the Scene",
                                        "Show the CV"};
    for (const std::string& chosen : {tabs[3], tabs[0], tabs[2], tabs[1], tabs[3]}) {
        INFO(chosen);
        app.click({chosen});
        wait_on(app, {chosen});
        for (const std::string& tab : tabs) {
            INFO(tab);
            CHECK(app.part({tab}).on == (tab == chosen));
        }
    }
}

TEST_CASE("The areas of the window are folded, dragged and remembered", "[ui][UI-54][UI-55]")
{
    AppWindow app;
    const int least = app.part({"Lower area"}).height;
    app.click({"Open left panel"});
    app.wait_for({"Fold left panel"});
    CHECK(app.part({"Left panel"}).width == 244);
    CHECK(app.part({"Grid"}).x - app.part({"Transport"}).x == 244);

    app.drag({"Height of the lower area"}, 0, -60);
    app.wait_until({"Lower area"}, "is taller",
                   [least](const Part& part) { return part.height > least + 30; });
    const int dragged = app.part({"Lower area"}).height;

    // The button and the key fill the window, and bring the Grid back.
    app.click({"Fill the window"});
    app.wait_gone({"Mixer"});
    CHECK_FALSE(app.shows({"Grid"}));
    CHECK(app.shows({"Transport", "Stop"}));
    CHECK(app.shows({"Transport", "Stop all sound"}));
    app.press("ctrl+l");
    app.wait_for({"Grid"});
    CHECK(app.part({"Lower area"}).height == dragged);

    app.click({"Mixer", "Show all rows"});
    app.click({"Mixer", "Hide outputs"});
    app.click({"Transport", "Patch view"});
    app.click({"Transport", "Cables of all CV"});
    app.set({"Transport", "Cable opacity"}, "35");
    app.press("ctrl+q");
    app.restart_after_quit();
    app.wait_for({"Grid"});
    CHECK(app.part({"Left panel"}).width == 244);
    CHECK(app.part({"Lower area"}).height == dragged);
    CHECK(app.part({"Mixer", "Show all rows"}).on);
    CHECK_FALSE(app.shows({"Mixer", "Hide outputs"}));
    CHECK(app.part({"Transport", "Patch view"}).on);
    CHECK(app.part({"Transport", "Cables of all CV"}).on);
    CHECK(app.value({"Transport", "Cable opacity"}) == "35%");
}

TEST_CASE("A Scene sets the tempo and the time signature as it starts",
          "[ui][UI-36][GRID-45][GRID-46][sound]")
{
    AppWindow app{{.sound = true}};
    const Path sets_tempo{"component:Scene", "toggle:Sets the tempo"};
    const Path tempo{"component:Scene", "slider:Scene tempo"};
    const Path sets_signature{"component:Scene", "toggle:Sets the time signature"};
    const Path beats{"component:Scene", "slider:Scene beats in a bar"};
    const Path length{"component:Scene", "choice:Scene beat length"};
    app.click({"Grid", "scene:2"});
    show_scene(app);
    app.wait_for(sets_tempo);
    app.wait_until({"Lower area", "Scene shown"}, "is the second", [](const Part& part) {
        return part.value.find('2') != std::string::npos;
    });
    CHECK_FALSE(app.part(tempo).enabled);
    CHECK_FALSE(app.part(beats).enabled);
    app.click(sets_tempo);
    app.wait_value({"Grid", "scene:2"}, "120 BPM");
    app.set(tempo, "90");
    app.wait_value({"Grid", "scene:2"}, "90 BPM");
    app.click(sets_signature);
    app.wait_value({"Grid", "scene:2"}, "90 BPM, 4/4");
    app.set(beats, "6");
    app.choose(length, "8");
    app.wait_value({"Grid", "scene:2"}, "90 BPM, 6/8");

    app.click({"Grid", "scene:2"}); // Return in the box would open it
    app.press("return");
    app.wait_value({"Transport", "slider:Tempo"}, "90.00 BPM");
    app.wait_value({"Transport", "slider:Beats in a bar"}, "6");
    // The step undone is the last edit, not the launch.
    app.press("ctrl+z");
    app.wait_value({"Grid", "scene:2"}, "90 BPM, 6/4");
    CHECK(app.value({"Transport", "slider:Tempo"}) == "90.00 BPM");
    app.click(sets_tempo);
    app.wait_value({"Grid", "scene:2"}, "6/4");
    app.click(sets_signature);
    app.wait_value({"Grid", "scene:2"}, "");
}

TEST_CASE("The menus hold every command", "[ui][UI-20]")
{
    AppWindow app;
    app.click({"menu item:File"});
    app.wait_for({"menu:", "menu item:Quit"});
    CHECK(items_of_the_open_menu(app)
          == std::vector<std::string>{"New", "Open...", "Open Recent", "Template", "Save", "Save As...",
                                      "Collect Files Into Project",
                                      "Remove Unused Files...", "Export...",
                                      "Tuning...", "Tempo sync...", "CV of This Project Stops At", "Settings...",
                                      "Export Report...", "Quit"});
    app.press("escape");
    app.wait_gone({"menu:"});
    app.click({"menu item:Edit"});
    app.wait_for({"menu:", "menu item:Delete"});
    CHECK_FALSE(app.part({"menu:", "menu item:Undo"}).enabled);
    CHECK_FALSE(app.part({"menu:", "menu item:Redo"}).enabled);
    CHECK_FALSE(app.part({"menu:", "menu item:Delete"}).enabled);
    CHECK_FALSE(app.part({"menu:", "menu item:Duplicate"}).enabled);
    CHECK(app.shows({"menu:", "menu item:Launching"}));
    CHECK(app.shows({"menu:", "menu item:Stop All Sound"}));
    CHECK(app.shows({"menu:", "menu item:Add Audio Track"}));
    app.press("escape");
    app.wait_gone({"menu:"});
    app.click({"menu item:View"});
    app.wait_for({"menu:", "menu item:Show Plugin Windows"});
    CHECK_FALSE(app.part({"menu:", "menu item:Show Plugin Windows"}).enabled);
    app.press("escape");
}

TEST_CASE("The app under test asks the computer for no real-time priority", "[ui][TEST-7][sound]")
{
    // The module that does so crashed the app now and then (tests/support/private_pipewire.cpp).
    AppWindow app{{.sound = true}};
    std::ifstream loaded("/proc/" + std::to_string(app.process().pid()) + "/maps");
    const std::string libraries{std::istreambuf_iterator<char>(loaded), {}};
    CHECK(libraries.find("libpipewire-module-client-node") != std::string::npos);
    CHECK(libraries.find("libpipewire-module-rt") == std::string::npos);
}

TEST_CASE("Space plays and stops whatever was clicked last", "[ui][UI-20][TR-2][sound]")
{
    AppWindow app{{.sound = true}};
    const auto playing = [&](bool wanted) {
        app.wait_until(play, wanted ? "is on" : "is off",
                       [wanted](const Part& part) { return part.on == wanted; });
    };
    app.press("space");
    playing(true);
    app.press("space");
    playing(false);

    app.click({"Mixer", "Audio 1 mute"});
    app.press("space");
    playing(true);
    app.press("space");
    playing(false);

    // After a number was typed, too.
    app.set({"Transport", "slider:Tempo"}, "90");
    app.wait_value({"Transport", "slider:Tempo"}, "90.00 BPM");
    app.press("space");
    playing(true);
    app.pick_from_menu({"Edit", "Play / Stop"});
    playing(false);

    app.press("ctrl+comma");
    app.wait_for({"window:Settings"});
    app.press("space");
    playing(true);
    app.press("space");
    playing(false);
}

TEST_CASE("Undo and Redo work from the keys and the menu", "[ui][UI-20][PRJ-30]")
{
    AppWindow app;
    const Path tempo{"Transport", "slider:Tempo"};
    app.set(tempo, "90");
    app.wait_value(tempo, "90.00 BPM");
    app.press("ctrl+z");
    app.wait_value(tempo, "120.00 BPM");
    app.press("ctrl+shift+z");
    app.wait_value(tempo, "90.00 BPM");
    app.press("ctrl+z");
    app.wait_value(tempo, "120.00 BPM");
    app.press("ctrl+y");
    app.wait_value(tempo, "90.00 BPM");

    app.click({"menu item:Edit"});
    app.wait_for({"menu:", "menu item:Undo Change Tempo"});
    app.pick({"Undo Change Tempo"});
    app.wait_value(tempo, "120.00 BPM");
    app.pick_from_menu({"Edit", "Redo Change Tempo"});
    app.wait_value(tempo, "90.00 BPM");
}

TEST_CASE("The history list jumps to any step", "[ui][PRJ-32]")
{
    AppWindow app;
    const Path tempo{"Transport", "slider:Tempo"};
    app.set(tempo, "90");
    app.wait_value(tempo, "90.00 BPM");
    app.click({"Mixer", "Audio 1 mute"});
    app.wait_until({"Mixer", "Audio 1 mute"}, "is on", [](const Part& part) { return part.on; });
    app.pick_from_menu({"Edit", "History..."});
    app.wait_for({"window:History"});
    INFO(app.look().text({"window:History"}));
    CHECK(app.shows({"window:History", "Steps"}));
    app.click({"window:History", "Change Tempo"});
    app.wait_for({"window:History", "Change Tempo, current"});
    app.wait_until({"Mixer", "Audio 1 mute"}, "is off",
                   [](const Part& part) { return !part.on; });
    CHECK(app.value(tempo) == "90.00 BPM");

    // The window's keys are the main window's, and closing it only hides it.
    app.press("ctrl+z");
    app.wait_value(tempo, "120.00 BPM");
    app.close_window("History");
    app.wait_gone({"window:History"});
    app.pick_from_menu({"Edit", "History..."});
    app.wait_for({"window:History", "Change Tempo, undone"});
}

TEST_CASE("A click in the main window leaves the other windows above it", "[ui][UI-1]")
{
    AppWindow app;
    app.press("ctrl+comma");
    app.wait_for({"window:Settings"});
    app.move_window("Settings", {100, 300}); // beside the Transport and most of the Grid
    app.click({"Mixer", "Audio 1 mute"});
    app.wait_until({"Mixer", "Audio 1 mute"}, "is on", [](const Part& part) { return part.on; });
    CHECK(app.window_titles()
          == std::vector<std::string>{"Untitled - Evenflow", "Settings"}); // the topmost last
}

TEST_CASE("The window can be made smaller and larger", "[ui][UI-1]")
{
    AppWindow app;
    app.resize_window("Untitled - Evenflow", {1280, 720});
    app.wait_until({"window:Untitled - Evenflow"}, "is smaller",
                   [](const Part& part) { return part.width == 1280; });
    for (const char* view : {"Transport", "Grid", "Mixer"}) {
        INFO(view);
        CHECK(app.part({view}).height >= 40);
    }
    CHECK(app.part({"Chain", "Cards"}).height >= 40);
}

TEST_CASE("The window scales with the display", "[ui][UI-23]")
{
    const auto size_of = [](AppWindow& app, const Path& path) {
        const Part part = app.part(path);
        return Point{part.width, part.height};
    };
    const Path window{"window:Untitled - Evenflow"};
    const Path mute{"Mixer", "Audio 1 mute"};
    Point window_size;
    Point mute_size;
    {
        AppWindow app;
        window_size = size_of(app, window);
        mute_size = size_of(app, mute);
    }
    AppWindow app({.scale = 2});
    CHECK(size_of(app, window) == Point{2 * window_size.x, 2 * window_size.y});
    CHECK(size_of(app, mute) == Point{2 * mute_size.x, 2 * mute_size.y});

    // The mouse finds things where they show, in menus and other windows too.
    app.click(mute);
    app.wait_until(mute, "is on", is_on);
    const Path tempo{"Transport", "slider:Tempo"};
    app.set(tempo, "90");
    app.wait_value(tempo, "90.00 BPM");
    app.pick_from_menu({"Edit", "Undo Change Tempo"});
    app.wait_value(tempo, "120.00 BPM");
    app.pick_from_menu({"File", "Settings..."});
    app.wait_for({"window:Settings"});
    CHECK(app.part({"window:Settings", "button:Apply"}).height >= 2 * 20);
}

TEST_CASE("Without a screen to open a window on, the app says so and ends", "[ui][UI-1]")
{
    namespace support = evenflow::test::support;
    const support::TempFolder folder("no-screen");
    std::vector<std::string> environment = support::clean_environment();
    std::erase_if(environment, [](const std::string& entry) {
        return entry.starts_with("XAUTHORITY=") || entry.starts_with("XDG_CONFIG_HOME=")
               || entry.starts_with("TMPDIR=");
    });
    environment.push_back("HOME=" + folder.path().string());
    environment.push_back("TMPDIR=" + folder.path().string());
    environment.push_back("DISPLAY=:9999"); // where no X server is
    support::ChildProcess app(support::ChildProcess::Spec{
        .program = EVENFLOW_APP,
        .args = {},
        .working_folder = folder.path(),
        .environment = environment,
        .log = folder.path() / "app.log",
        .hold_stdin = false});
    REQUIRE(app.wait_for_exit(std::chrono::seconds(30)));
    INFO(app.log_tail());
    CHECK(app.exit_code() == 1);
    const std::string said = app.log_tail();
    CHECK(said.find("no screen") != std::string::npos);
    CHECK(said.find("DISPLAY is \":9999\"") != std::string::npos);
    CHECK(said.find("XAUTHORITY is not set") != std::string::npos);
    CHECK(said.find("Assertion failure") == std::string::npos);
    // It ended before it looked for plugins or kept any setting.
    CHECK_FALSE(std::filesystem::exists(folder.path() / ".config" / "Evenflow"));
}

TEST_CASE("The window answers within a frame while the engine plays, in both layouts and Patch view",
          "[ui][UI-23][TEST-12][serial]")
{
#ifdef NDEBUG
    constexpr std::chrono::milliseconds frame{50};
#else
    constexpr std::chrono::milliseconds frame{1000}; // a debug build only has to keep up
#endif
    AppWindow app({.sound = true});
    const auto file = app.home() / "tone.wav";
    write_tone(file, 8.0);
    constexpr int tracks = 6;
    for (int n = 1; n <= tracks; ++n) {
        const std::string track = "Audio " + std::to_string(n);
        if (n > 1) {
            app.click({"Grid", "+ Track"});
            app.pick({"Add Audio Track"});
            app.wait_for({"Grid", "track:" + track});
        }
        import_file(app, file, track + ", 1");
    }
    app.set({"Transport", "slider:Tempo"}, "97"); // so that every clip is stretched
    launch(app, {"Grid", "scene:1"});
    app.wait_until({"Grid", "slot:Audio 6, 1"}, "plays", is_on);

    app.click({"Grid", "track:Audio 6"});
    add_source(app, "LFO", "LFO 1");
    app.click({"component:CV", "button:Map LFO 1"});
    app.click({"Mixer", "Map Audio 6 volume"});
    app.wait_for({"component:CV", "Destination 1"});

    // The app describes its window between two frames, so what a description
    // takes to come is what a click would wait.
    const auto measure = [&](const char* what) {
        INFO(what);
        std::vector<std::chrono::steady_clock::duration> waits;
        for (int n = 0; n < 100; ++n) {
            const auto asked = std::chrono::steady_clock::now();
            REQUIRE_FALSE(app.look_now().parts().empty());
            waits.push_back(std::chrono::steady_clock::now() - asked);
            std::this_thread::sleep_for(std::chrono::milliseconds(7));
        }
        std::ranges::sort(waits);
        const auto in_ms = [](auto wait) {
            return std::chrono::duration<double, std::milli>(wait).count();
        };
        INFO("median " << in_ms(waits[50]) << " ms, longest " << in_ms(waits.back()) << " ms");
        CHECK(waits[94] < frame);
    };
    measure("Build");
    app.click({"Transport", "Patch view"});
    app.wait_for({"cable:L1 to Audio 6: Volume"});
    measure("Build with Patch view");
    app.click({"Transport", "button:Perform"});
    wait_on(app, {"Transport", "button:Perform"});
    measure("Perform with Patch view");
    app.click({"Transport", "Patch view"});
    app.wait_gone({"cable:L1 to Audio 6: Volume"});
    measure("Perform");
}
