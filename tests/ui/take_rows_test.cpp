// SPDX-License-Identifier: AGPL-3.0-or-later

// The take rows of the Timeline (UI-147, UI-148, TAKE-5, TAKE-7, TAKE-8, TAKE-10), by mouse
// and by keys.

#include "../engine/wav_writer.hpp"
#include "app_window.hpp"
#include "song.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace evenflow::test::ui;

namespace {

std::filesystem::path pictures()
{
    const auto folder = std::filesystem::path(EVENFLOW_UI_FAILURES).parent_path() / "ui-pictures";
    std::filesystem::create_directories(folder);
    return folder;
}

// "Voice" with three takes of four bars and one that was broken off, the third of them in
// use; and "Bass", which has none.
AppWindow::Options takes_of_a_voice()
{
    return {.sound = true, .prepare = [](const AppWindow& window) {
                using namespace evenflow::engine;
                const auto folder = window.home() / "Song";
                std::filesystem::create_directories(folder);
                Project project(folder, 1);
                const TrackId voice = project.add_audio_track("Voice");
                project.add_midi_track("Bass");
                project.set_track_colour(voice, Colour{210, 140, 70});
                std::vector<ClipId> takes;
                for (int n = 1; n <= 4; ++n) {
                    std::vector<float> sound(48'000 * (n == 4 ? 3 : 8));
                    for (std::size_t at = 0; at < sound.size(); ++at) {
                        const double beat = static_cast<double>(at % 24'000) / 24'000.0;
                        sound[at] = static_cast<float>(
                            (0.15 + 0.15 * n) * std::exp(-static_cast<double>(n) * beat)
                            * std::sin(static_cast<double>(at) * 0.02 * n));
                    }
                    const auto wav = window.home() / ("Voice " + std::to_string(n) + ".wav");
                    evenflow::test::write_file(wav, evenflow::test::float_wav_file(48'000, {sound}));
                    TimelineClip take = project.read_audio_clip(wav, true, MediaStorage::copy);
                    take.broken_off = n == 4;
                    takes.push_back(project.add_takes(voice, {take}).front());
                }
                (void)project.use_take(takes[2], 0, 4 * song_bar);
                save_project(project);
            }};
}

Path take(const std::string& row)
{
    return {"Timeline", "Takes: Voice, " + row, "take:" + row};
}

Path strip(const std::string& row)
{
    return {"Timeline", "Takes: Voice, " + row};
}

void wait_used(AppWindow& app, const std::string& row, const std::string& how)
{
    app.wait_until(take(row), "is used like that: " + how, [&](const Part& part) {
        return part.value.find(how) != std::string::npos;
    });
}

// The offset of a bar's start from the left of a strip.
int bar_at(const AppWindow& app, int bar)
{
    const Part all = app.part(take("Take 1")); // four bars, from the first
    return static_cast<int>(std::lround(bar * (all.width + 1) / 4.0));
}

} // namespace

TEST_CASE("Parts are chosen from three takes with the mouse",
          "[ui][TAKE-5][TAKE-8][UI-147][UI-148][sound]")
{
    AppWindow app(takes_of_a_voice());
    open_song(app);
    CHECK_FALSE(app.shows({"Timeline", "Takes: Bass"}));
    app.click({"Timeline", "button:Takes: Voice"});
    wait_used(app, "Take 3", "used 1.1.1 to 5.1.1");
    wait_used(app, "Take 4", "broken off");
    wait_used(app, "Take 1", "not used");

    // The second bar of the first, and a double-click on what is selected.
    app.drag_at(strip("Take 1"), {bar_at(app, 1) + 2, 12}, {bar_at(app, 2) - 2, 12});
    app.wait_value({"Timeline", strip("Take 1").back(), "time selection:Part of a take"},
                   "2.1.1 to 3.1.1");
    wait_used(app, "Take 1", "not used");
    app.double_click_at(strip("Take 1"), {(bar_at(app, 1) + bar_at(app, 2)) / 2, 12});
    wait_used(app, "Take 1", "used 2.1.1 to 3.1.1");
    wait_used(app, "Take 3", "used 1.1.1 to 2.1.1, used 3.1.1 to 5.1.1");

    // With the tool at once, and with the button of a row what is selected in it.
    app.click({"Timeline", "Use by dragging"});
    wait_on(app, {"Timeline", "Use by dragging"});
    app.drag_at(strip("Take 2"), {bar_at(app, 3) + 2, 12}, {bar_at(app, 4) - 2, 12});
    wait_used(app, "Take 2", "used 4.1.1 to 5.1.1");
    app.click({"Timeline", "Use by dragging"});
    wait_off(app, {"Timeline", "Use by dragging"});
    app.save_picture(pictures() / "takes.png");
    app.press("ctrl+z");
    wait_used(app, "Take 2", "not used");
    app.click_at(strip("Take 2"), {bar_at(app, 1), 12});
    app.click({"Timeline", "Use: Voice, Take 2"});
    wait_used(app, "Take 2", "used 1.1.1 to 5.1.1");

    // One row is listened to, and no more than one.
    const Path listen{"Timeline", "button:Listen: Voice, Take 1"};
    app.click(listen);
    app.wait_until(listen, "is on", is_on);
    wait_used(app, "Take 1", "listened to");
    app.click({"Timeline", "button:Listen: Voice, Take 3"});
    app.wait_until(listen, "is off", is_off);
    app.save_picture(pictures() / "takes-listen.png");
    app.click({"Timeline", "button:Listen: Voice, Take 3"});

    // All of them are made higher together, and are closed again.
    const int height = app.part(strip("Take 1")).height;
    const Part head = app.part({"Timeline", "Voice, Take 2"});
    app.drag_at({"Timeline", "Voice, Take 2"}, {40, head.height - 1}, {40, head.height + 19});
    app.wait_until(strip("Take 1"), "is higher",
                   [&](const Part& part) { return part.height == height + 20; });
    app.click({"Timeline", "button:Takes: Voice"});
    app.wait_gone(strip("Take 1"));
}

TEST_CASE("Takes are chosen, named, copied and deleted with the keys and their menu",
          "[ui][TAKE-5][TAKE-7][TAKE-10][UI-147][UI-148][UI-156][sound]")
{
    AppWindow app(takes_of_a_voice());
    open_song(app);
    app.click({"Timeline", "Voice"});
    app.press("ctrl+shift+t");
    app.tab_to(strip("Take 4"));
    app.press("down");
    app.press("down"); // to the second
    app.press("escape");
    app.press("shift+right");
    app.press("return");
    app.wait_until(take("Take 2"), "is used in part", [](const Part& part) {
        return part.value.find(", used 1.1.1 to ") != std::string::npos
               && part.value.find("used 1.1.1 to 5.1.1") == std::string::npos;
    });
    app.press("ctrl+down"); // the take below in its place
    app.wait_until(take("Take 1"), "is used", [](const Part& part) {
        return part.value.find("used 1.1.1 to ") != std::string::npos;
    });
    wait_used(app, "Take 2", "not used");
    app.press("ctrl+up");
    wait_used(app, "Take 1", "not used");

    // Its menu: a name, a colour, and a copy, which goes to a track.
    app.press("shift+f10");
    app.pick({"Rename Take..."});
    app.enter({"Timeline", "Name of the take"}, "Soft");
    app.wait_for(take("Take 2, Soft"));
    app.right_click(take("Take 2, Soft"));
    app.pick({"Colour", "Green"});
    app.right_click(take("Take 2, Soft"));
    app.pick({"Copy Take"});
    app.wait_until("the copy can be pasted", [&] { return !app.shows({"menu item:Copy Take"}); });

    // Delete takes the take away and leaves the track as it was.
    app.click(take("Take 1"));
    app.press("delete");
    app.wait_gone(take("Take 4"));
    app.wait_for({"Timeline", "Voice"});
    app.pick_from_menu({"Edit", "Takes", "Delete Unused Takes"});
    app.wait_gone(take("Take 3"));
    app.press("ctrl+z");
    app.wait_for(take("Take 3"));

    // The menu of a take does as much. Rows without names of their own are counted anew.
    app.right_click(take("Take 3"));
    app.pick({"Use Take"});
    wait_used(app, "Take 3", "used 1.1.1 to 2.1.1");
    app.right_click(take("Take 3"));
    app.pick({"Colour", "Default"});
    app.right_click(take("Take 3"));
    app.pick({"Delete Unused Takes"});
    app.wait_gone(take("Take 1, Soft"));
    app.wait_gone(take("Take 3"));
    app.right_click(take("Take 2"));
    app.pick({"Delete Take"});
    app.wait_gone(take("Take 2"));
    app.press("ctrl+z");
    app.wait_for(take("Take 2"));
    app.press("ctrl+shift+t");
    app.wait_gone(take("Take 2"));
}

TEST_CASE("The next take is put in place of a clip while the loop range goes round",
          "[ui][TAKE-7][scenario-46][sound]")
{
    AppWindow app(takes_of_a_voice());
    open_song(app);
    app.click({"Timeline", "button:Takes: Voice"});
    app.click({"Timeline", "clip:Voice 3"});
    app.press("ctrl+alt+l");
    app.click({"Transport", "button:Play"});
    app.pick_from_menu({"Edit", "Takes", "Next Take"});
    wait_used(app, "Take 2", "used 1.1.1 to 5.1.1");
    app.press("ctrl+down");
    wait_used(app, "Take 1", "used 1.1.1 to 5.1.1");
    app.press("ctrl+down");
    app.wait_until({"Status bar", "Message"}, "says that there is none", [](const Part& part) {
        return part.value == "There is no take below.";
    });
    app.pick_from_menu({"Edit", "Takes", "Previous Take"});
    wait_used(app, "Take 2", "used 1.1.1 to 5.1.1");
    app.click({"Transport", "button:Stop"});
}

TEST_CASE("A take is found by its name, and take rows are closed in Perform",
          "[ui][UI-153][UI-155][sound]")
{
    AppWindow app{takes_of_a_voice()};
    open_song(app);
    const Path rows{"Timeline", "button:Takes: Voice"};
    CHECK_FALSE(app.shows(strip("Take 2")));
    app.press("ctrl+f");
    const Path field{"Find", "editor:Name"};
    app.wait_until(field, "has the keyboard", [](const Part& part) { return part.focused; });
    app.type("Voice 2");
    app.wait_for({"Find", "Voice 2, Take, Voice, bar 1"});
    app.click({"Find", "Voice 2, Take, Voice, bar 1"});
    app.wait_gone(field);
    app.wait_for(strip("Take 2"));
    app.wait_until(take("Take 2"), "is selected",
                   [](const Part& part) { return part.selected; });

    app.click({"Transport", "button:Perform"});
    app.wait_gone(strip("Take 2"));
    CHECK_FALSE(app.shows(rows));
    CHECK(app.shows({"Timeline", "button:Voice arm"}));
    app.click({"Transport", "button:Build"});
    app.wait_for(strip("Take 2"));
}
