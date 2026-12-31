// SPDX-License-Identifier: AGPL-3.0-or-later

// Controllers are mapped in the window, with one that is a program of its own (UI-158).

#include "app_window.hpp"
#include "song.hpp"
#include "steps.hpp"

#include <evenflow/app/midi_port_settings.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::test::ui;

namespace {

void with_remote(const AppWindow& window)
{
    evenflow::app::MidiPortSettings ports;
    REQUIRE(ports.set_choice(evenflow::app::PortDirection::input, "MIDI In",
                             {.track = true, .remote = true}));
    REQUIRE(evenflow::app::save_midi_port_settings(
        evenflow::app::midi_port_settings_file(window.settings()), ports));
    write_song(window.home() / "Song");
}

// Lets the controller send this.
void send(AppWindow& app, std::vector<std::string> messages)
{
    std::vector<std::string> all{"Evenflow:MIDI In", "300ms"};
    for (std::string& each : messages) {
        all.push_back(std::move(each));
        all.emplace_back("50ms");
    }
    app.start_beside(EVENFLOW_TEST_CONTROLLER, std::move(all));
}

std::filesystem::path pictures()
{
    const auto folder = std::filesystem::path(EVENFLOW_UI_FAILURES).parent_path() / "ui-pictures";
    std::filesystem::create_directories(folder);
    return folder;
}

} // namespace

TEST_CASE("A knob and a pad are mapped, a range is changed and a mapping removed",
          "[ui][MAP-3][MAP-8][MAP-11][UI-158][UI-159][sound]")
{
    AppWindow app{{.sound = true, .prepare = with_remote}};
    open_song(app);
    app.press("ctrl+t");
    app.wait_for({"Grid", "slot:Bass, 1"});
    const Path button{"Transport", "Map controllers"};
    CHECK_FALSE(app.shows({"Mixer", "Map Bass volume"}));
    app.click(button);
    app.wait_until(button, "is on", [](const Part& part) { return part.on; });
    app.wait_for({"Mappings", "Nothing mapped"});
    app.wait_for({"Transport", "Map Play"});

    // A knob.
    app.click({"Mixer", "Map Bass volume"});
    app.wait_until({"Mappings", "What to do now"}, "asks for the control",
                   [](const Part& part) { return part.value.starts_with("Move the control"); });
    send(app, {"176,21,10", "176,21,12"});
    const std::string knob = "CC 21 to Bass: Volume";
    app.wait_for({"Mappings", knob + " from"});
    app.wait_until({"Mappings", "Last moved"}, "says so",
                   [](const Part& part) { return part.value.ends_with("CC 21: 12"); });
    // It is lower than the volume, and the fader shows where.
    app.wait_until({"Mappings", knob + " now"}, "waits",
                   [](const Part& part) { return part.value == "Waits, turn it up"; });
    app.wait_for({"Mixer", "marker:Bass volume controller"});

    // A pad.
    app.click({"Grid", "slot:Keys, 2  Verse"});
    send(app, {"144,36,100", "128,36,0"});
    app.wait_for({"Grid", "marker:Pad of Keys, 2  Verse"});
    CHECK(app.shows({"Mappings", "Done"})); // the clip does not take its place
    app.save_picture(pictures() / "map-controllers.png");

    app.enter({"Mappings", knob + " to"}, "-6");
    app.wait_value({"Mappings", knob + " to"}, "-6.0 dB");
    app.choose({"Mappings", knob + " mode"}, "Jump");
    app.wait_value({"Mappings", knob + " mode"}, "Jump");
    app.wait_gone({"Mixer", "marker:Bass volume controller"});
    app.choose({"Mappings", knob + " mode"}, "Steps 1 / 127");
    app.wait_value({"Mappings", knob + " step"}, "1.0%");
    app.enter({"Mappings", knob + " step"}, "2");
    app.wait_value({"Mappings", knob + " step"}, "2.0%");
    app.click({"Mappings", "Remove " + knob});
    app.wait_gone({"Mappings", knob + " step"});
    app.press("ctrl+z");
    app.wait_for({"Mappings", knob + " step"});

    app.click({"Lower area", "Show the chain"});
    app.wait_gone({"Mappings"});
    app.click({"Lower area", "Show the mappings"});
    app.click({"Mappings", "Done"});
    app.wait_until(button, "is off", [](const Part& part) { return !part.on; });
    app.wait_gone({"Mixer", "Map Bass volume"});
    app.wait_gone({"Mappings"});
    // The pad launches.
    send(app, {"144,36,100", "128,36,0"});
    app.wait_until({"Grid", "slot:Keys, 2  Verse"}, "does what a pad does",
                   [](const Part& part) { return part.on || part.selected; });
}

TEST_CASE("Controllers are mapped without the mouse", "[ui][MAP-3][MAP-9][UI-64][UI-158][sound]")
{
    AppWindow app{{.sound = true, .prepare = with_remote}};
    open_song(app);
    app.press("ctrl+t");
    app.wait_for({"Grid", "slot:Bass, 1"});
    app.click({"Grid", "slot:Bass, 1"});
    app.press("ctrl+shift+m");
    app.wait_for({"Mappings", "Nothing mapped"});
    app.press("return"); // what is selected
    app.wait_until({"Mappings", "What to do now"}, "asks for the pad",
                   [](const Part& part) { return part.value.starts_with("Move the control"); });
    send(app, {"144,40,100", "128,40,0"});
    app.wait_for({"Grid", "marker:Pad of Bass, 1"});
    CHECK_FALSE(app.part({"Grid", "slot:Bass, 1"}).on);

    app.tab_to({"Mixer", "Map Bass volume"});
    app.press("return");
    send(app, {"176,30,64"});
    const std::string knob = "CC 30 to Bass: Volume";
    app.wait_for({"Mappings", knob + " from"});
    CHECK(app.part({"Mappings", knob + " moves"}).value == "Bass: Volume");
    app.tab_to({"Mappings", "Remove " + knob});
    app.press("return");
    app.wait_gone({"Mappings", knob + " from"});

    // A command, which the computer keeps.
    app.tab_to({"Mappings", "Map a command..."});
    app.press("return");
    app.pick({"Stop All Sound"});
    send(app, {"176,50,127", "176,50,0"});
    app.wait_value({"Mappings", "CC 50 to Stop All Sound kept in"}, "Computer");
    app.press("escape");
    app.wait_gone({"Mappings"});
}

TEST_CASE("A block of pads is mapped by its corners, and Lock holds mapping back",
          "[ui][GRID-80][MAP-12][UI-158][UI-168][sound]")
{
    AppWindow app{{.sound = true, .prepare = with_remote}};
    open_song(app);
    app.press("ctrl+t");
    app.wait_for({"Grid", "slot:Bass, 1"});
    app.pick_from_menu({"View", "Map Controllers"});
    app.click({"Mappings", "Map a block of pads"});
    app.click({"Grid", "slot:Bass, 1"});
    app.click({"Grid", "slot:Keys, 2  Verse"});
    send(app, {"144,36,100", "128,36,0", "144,39,100", "128,39,0"});
    app.wait_value({"Grid", "marker:Pad of Keys, 2  Verse"}, "4");
    app.wait_value({"Grid", "marker:Pad of Bass, 1"}, "1");

    app.click({"Mappings", "Done"});
    app.wait_gone({"Mappings"});
    app.click({"Transport", "Lock"});
    app.click({"Transport", "Map controllers"});
    app.wait_until({"Status bar", "Message"}, "says why",
                   [](const Part& part) { return part.value.find("Lock") != std::string::npos; });
    CHECK_FALSE(app.part({"Transport", "Map controllers"}).on);
}
