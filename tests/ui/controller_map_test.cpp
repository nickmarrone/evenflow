// SPDX-License-Identifier: AGPL-3.0-or-later

// Controllers are mapped in the window, with one that is a program of its own (UI-158).

#include "app_window.hpp"
#include "song.hpp"
#include "steps.hpp"

#include <evenflow/app/midi_port_settings.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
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

// A controller that stays joined to the app for the whole test. Where the app misses a period of
// the sound server, as it does on a machine with far too much to do, what was sent in it is
// lost. So a control is moved again until what it does is seen, as a hand would.
class Remote {
public:
    // While mapping, with nothing chosen: the app then shows what it was sent.
    explicit Remote(AppWindow& app) : app_(app), steps_(app.home() / "controller")
    {
        add({});
        app.start_beside(EVENFLOW_TEST_CONTROLLER, {"Evenflow:MIDI In", "@" + steps_.string()});
        // Once the last of them is shown none is still on its way.
        int tries = 0;
        repeat(
            [&] { add({"176,119," + std::to_string(++tries % 128)}); },
            std::chrono::milliseconds(200), "the controller is heard", [&] {
                return tries != 0
                       && app_.part({"Mappings", "Last moved"})
                              .value.ends_with("CC 119: " + std::to_string(tries % 128));
            });
    }

    void send_until(std::vector<std::string> messages, const std::string& what,
                    const std::function<bool()>& done) const
    {
        for (std::string& each : messages) {
            each += "\n50ms";
        }
        // Longer than the pause that ends a run of taps.
        repeat([&] { add(messages); }, std::chrono::milliseconds(3000), what, done);
    }
    void send_until_shown(std::vector<std::string> messages, const Path& path) const
    {
        send_until(std::move(messages), "what the controller does is shown",
                   [&] { return app_.shows(path); });
    }

private:
    void repeat(const std::function<void()>& send, std::chrono::milliseconds every,
                const std::string& what, const std::function<bool()>& done) const
    {
        auto sent = std::chrono::steady_clock::now();
        send();
        app_.wait_until(what, [&] {
            if (done()) {
                return true;
            }
            if (const auto now = std::chrono::steady_clock::now(); now - sent > every) {
                sent = now;
                send();
            }
            return false;
        });
    }
    void add(const std::vector<std::string>& steps) const
    {
        std::ofstream file(steps_, std::ios::app);
        for (const std::string& step : steps) {
            file << step << '\n';
        }
        REQUIRE(file.flush());
    }

    AppWindow& app_;
    std::filesystem::path steps_;
};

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
    const Remote remote{app};
    app.wait_for({"Transport", "Map Play"});

    // A knob.
    app.click({"Mixer", "Map Bass volume"});
    app.wait_until({"Mappings", "What to do now"}, "asks for the control",
                   [](const Part& part) { return part.value.starts_with("Move the control"); });
    const std::string knob = "CC 21 to Bass: Volume";
    remote.send_until_shown({"176,21,10"}, {"Mappings", knob + " from"});
    // It is lower than the volume, and the fader shows where.
    remote.send_until({"176,21,12"}, "the knob waits", [&] {
        return app.part({"Mappings", knob + " now"}).value == "Waits, turn it up";
    });
    CHECK(app.part({"Mappings", "Last moved"}).value.ends_with("CC 21: 12"));
    app.wait_for({"Mixer", "marker:Bass volume controller"});

    // A pad.
    app.click({"Grid", "slot:Keys, 2  Verse"});
    remote.send_until_shown({"144,36,100", "128,36,0"}, {"Grid", "marker:Pad of Keys, 2  Verse"});
    CHECK(app.shows({"Mappings", "Done"})); // the clip does not take its place
    app.keep_picture("map-controllers");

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
    remote.send_until({"144,36,100", "128,36,0"}, "the Slot does what a pad does", [&] {
        const Part slot = app.part({"Grid", "slot:Keys, 2  Verse"});
        return slot.on || slot.selected;
    });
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
    const Remote remote{app};
    app.press("return"); // what is selected
    app.wait_until({"Mappings", "What to do now"}, "asks for the pad",
                   [](const Part& part) { return part.value.starts_with("Move the control"); });
    remote.send_until_shown({"144,40,100", "128,40,0"}, {"Grid", "marker:Pad of Bass, 1"});
    CHECK_FALSE(app.part({"Grid", "slot:Bass, 1"}).on);

    app.tab_to({"Mixer", "Map Bass volume"});
    app.press("return");
    const std::string knob = "CC 30 to Bass: Volume";
    remote.send_until_shown({"176,30,64"}, {"Mappings", knob + " from"});
    CHECK(app.part({"Mappings", knob + " moves"}).value == "Bass: Volume");
    app.tab_to({"Mappings", "Remove " + knob});
    app.press("return");
    app.wait_gone({"Mappings", knob + " from"});

    // A command, which the computer keeps.
    app.tab_to({"Mappings", "Map a command..."});
    app.press("return");
    app.pick({"Stop All Sound"});
    remote.send_until_shown({"176,50,127", "176,50,0"},
                            {"Mappings", "CC 50 to Stop All Sound kept in"});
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
    app.wait_for({"Mappings", "Nothing mapped"});
    const Remote remote{app};
    app.click({"Mappings", "Map a block of pads"});
    app.click({"Grid", "slot:Bass, 1"});
    app.click({"Grid", "slot:Keys, 2  Verse"});
    remote.send_until({"144,36,100", "128,36,0"}, "the last pad is asked for", [&] {
        return app.part({"Mappings", "What to do now"}).value == "Press the pad for the last Slot.";
    });
    remote.send_until_shown({"144,39,100", "128,39,0"}, {"Grid", "marker:Pad of Keys, 2  Verse"});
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

TEST_CASE("A button solos a track and taps the tempo, and its notes can play as well",
          "[ui][MAP-2][MAP-15][MAP-16][UI-158][sound]")
{
    AppWindow app{{.sound = true, .prepare = with_remote}};
    open_song(app);
    app.press("ctrl+t");
    app.wait_for({"Grid", "slot:Bass, 1"});
    app.press("ctrl+shift+m");
    app.wait_for({"Mappings", "Nothing mapped"});
    const Remote remote{app};
    app.click({"Mappings", "Map a switch..."});
    app.pick({"Bass", "Solo"});
    const std::string solo = "Note E2 to Bass: Solo";
    remote.send_until_shown({"144,40,100", "128,40,0"}, {"Mappings", solo + " mode"});
    const Path plays{"Mappings", solo + " also plays"};
    CHECK_FALSE(app.part(plays).on);
    app.click(plays);
    app.wait_until(plays, "is on", [](const Part& part) { return part.on; });
    app.keep_picture("map-switch");
    app.click({"Mappings", "Map a command..."});
    app.pick({"Tap Tempo"});
    remote.send_until_shown({"144,41,100", "128,41,0"},
                            {"Mappings", "Note F2 to Tap Tempo kept in"});
    app.wait_value({"Mappings", "Note F2 to Tap Tempo kept in"}, "Computer");
    app.press("escape");
    app.wait_gone({"Mappings"});

    remote.send_until({"144,40,100", "128,40,0"}, "the track is soloed",
                      [&] { return app.part({"Mixer", "Bass solo"}).on; });
    const Path tempo{"Transport", "Tempo"};
    const std::string before = app.part(tempo).value;
    remote.send_until({"144,41,100", "128,41,0", "300ms", "144,41,100", "128,41,0"},
                      "the tempo was tapped", [&] { return app.part(tempo).value != before; });

    // By the keys, and as one step with each run of taps.
    app.press("ctrl+z");
    app.wait_value(tempo, before);
    app.press("ctrl+alt+space");
    app.press("ctrl+alt+space");
    app.wait_until(tempo, "was tapped",
                   [&](const Part& part) { return part.value != before; });
}
