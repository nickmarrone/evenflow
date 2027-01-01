// SPDX-License-Identifier: AGPL-3.0-or-later

// Not a test: works the app from a script of one step a line, to see what a view
// does before writing its test, or to take its picture. See
// docs/testing-the-window.md for the steps.
//
//   EVENFLOW_UI_SCRIPT=steps.txt build/debug/tests/evenflow_tests "[.explore]"

#include "app_window.hpp"
#include "material.hpp"
#include "song.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace evenflow::test::ui;

namespace {

std::string trimmed(std::string text)
{
    text.erase(0, text.find_first_not_of(' '));
    text.erase(text.find_last_not_of(' ') + 1);
    return text;
}

// "Mixer > Audio 1 volume"
Path path_of(const std::string& text)
{
    Path path;
    std::size_t from = 0;
    for (std::size_t at = 0; at != std::string::npos; from = at + 3) {
        at = text.find(" > ", from);
        path.push_back(trimmed(text.substr(from, at - from)));
    }
    return path;
}

// The text either side of `mark`.
std::pair<std::string, std::string> split(const std::string& text, const std::string& mark)
{
    const std::size_t at = text.find(mark);
    if (at == std::string::npos) {
        FAIL("no \"" << mark << "\" in: " << text);
    }
    return {trimmed(text.substr(0, at)), trimmed(text.substr(at + mark.size()))};
}

void work(AppWindow& app, const std::string& step)
{
    const std::size_t end = step.find(' ');
    const std::string verb = step.substr(0, end);
    const std::string rest = end == std::string::npos ? "" : trimmed(step.substr(end));
    if (verb == "parts") {
        std::cout << app.look().text(rest.empty() ? Path{} : path_of(rest)) << std::flush;
    } else if (verb == "picture") { // picture <file> [of <path>]
        if (rest.find(" of ") == std::string::npos) {
            app.save_picture(rest);
        } else {
            const auto [file, path] = split(rest, " of ");
            const Part part = app.part(path_of(path));
            app.save_picture(file);
            std::cout << "area: " << file << ' ' << part.x << ' ' << part.y << ' ' << part.width
                      << ' ' << part.height << std::endl;
        }
    } else if (verb == "titles") {
        for (const std::string& title : app.window_titles()) {
            std::cout << "window: " << title << '\n';
        }
    } else if (verb == "click") {
        app.click(path_of(rest));
    } else if (verb == "ctrl-click") {
        app.click(path_of(rest), "ctrl");
    } else if (verb == "shift-click") {
        app.click(path_of(rest), "shift");
    } else if (verb == "right-click") {
        app.right_click(path_of(rest));
    } else if (verb == "double-click") {
        app.double_click(path_of(rest));
    } else if (verb == "hover") {
        app.hover(path_of(rest));
    } else if (verb == "wait" && rest.find(" = ") != std::string::npos) {
        const auto [path, value] = split(rest, " = ");
        app.wait_value(path_of(path), value);
    } else if (verb == "wait") {
        app.wait_for(path_of(rest));
    } else if (verb == "press") {
        app.press(rest);
    } else if (verb == "type") {
        app.type(rest);
    } else if (verb == "menu") {
        app.pick_from_menu(path_of(rest));
    } else if (verb == "pick") {
        app.pick(path_of(rest));
    } else if (verb == "set") {
        const auto [path, text] = split(rest, " = ");
        app.set(path_of(path), text);
    } else if (verb == "enter") {
        const auto [path, text] = split(rest, " = ");
        app.enter(path_of(path), text);
    } else if (verb == "choose") {
        const auto [path, text] = split(rest, " = ");
        app.choose(path_of(path), text);
    } else if (verb == "drag") { // drag <path> to <path> [= <file>]
        const auto [from, there] = split(rest, " to ");
        if (there.find(" = ") == std::string::npos) {
            app.drag_to(path_of(from), path_of(there));
            return;
        }
        const auto [to, file] = split(there, " = ");
        app.drag_to(path_of(from), path_of(to), {}, [&app, picture = file] {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            app.save_picture(picture);
        });
    } else if (verb == "move") { // move <path> by <dx>,<dy>
        const auto [path, by] = split(rest, " by ");
        const auto [dx, dy] = split(by, ",");
        app.drag(path_of(path), std::stoi(dx), std::stoi(dy));
    } else if (verb == "at") { // at <path> by <x>,<y>
        const auto [path, by] = split(rest, " by ");
        const auto [x, y] = split(by, ",");
        app.click_at(path_of(path), {std::stoi(x), std::stoi(y)});
    } else if (verb == "double-at") { // double-at <path> by <x>,<y>
        const auto [path, by] = split(rest, " by ");
        const auto [x, y] = split(by, ",");
        app.double_click_at(path_of(path), {std::stoi(x), std::stoi(y)});
    } else if (verb == "scroll") {
        const auto [path, notches] = split(rest, " by ");
        app.scroll(path_of(path), std::stoi(notches));
    } else if (verb == "drop" && rest.find(" = ") != std::string::npos) { // drop <path> = <file>
        const auto [path, file] = split(rest, " = ");
        app.drop_file(std::filesystem::absolute(file), path_of(path));
    } else if (verb == "drop") { // drop <path>: a tone or, for a MIDI file, a bar of notes
        const std::filesystem::path file =
            app.home() / (rest.find("MIDI") == std::string::npos ? "tone.wav" : "notes.mid");
        if (file.extension() == ".wav") {
            write_tone(file, 4.0);
        } else {
            write_midi(file);
        }
        app.drop_file(file, path_of(rest));
    } else if (verb == "answer") { // answer <title of a file chooser> = <file in the home>
        const auto [title, file] = split(rest, " = ");
        app.answer_chooser(title, app.home() / file);
    } else if (verb == "resize") { // resize <window's title> to <width>,<height>
        const auto [title, size] = split(rest, " to ");
        const auto [width, height] = split(size, ",");
        app.move_window(title, {0, 0});
        app.resize_window(title, {std::stoi(width), std::stoi(height)});
    } else if (verb == "close") {
        app.close_window(rest);
    } else if (verb == "pause") {
        std::this_thread::sleep_for(std::chrono::milliseconds(std::stoi(rest)));
    } else {
        FAIL("no such step: " << step);
    }
}

} // namespace

TEST_CASE("A script works the window", "[.explore]")
{
    const char* file = std::getenv("EVENFLOW_UI_SCRIPT");
    REQUIRE(file != nullptr);
    std::ifstream script(file);
    REQUIRE(script.good());
    const char* const scale = std::getenv("EVENFLOW_UI_SCALE");
    AppWindow app({.sound = std::getenv("EVENFLOW_UI_SOUND") != nullptr,
                   .scale = scale != nullptr ? std::stoi(scale) : 1,
                   .test_plugins = std::getenv("EVENFLOW_UI_PLUGINS") != nullptr,
                   .plugin_editor = std::getenv("EVENFLOW_UI_EDITOR") != nullptr
                                        ? std::getenv("EVENFLOW_UI_EDITOR")
                                        : "",
                   .prepare = [](const AppWindow& window) {
                       if (std::getenv("EVENFLOW_UI_CV") != nullptr) {
                           offer_cv_outputs(window);
                       }
                       if (std::getenv("EVENFLOW_UI_SONG") != nullptr) {
                           write_song(window.home() / "Song");
                       }
                   }});
    for (std::string step; std::getline(script, step);) {
        if (!trimmed(step).empty() && step.front() != '#') {
            INFO(step);
            work(app, trimmed(step));
        }
    }
}
