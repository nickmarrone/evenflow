// SPDX-License-Identifier: AGPL-3.0-or-later

// The browser in the left panel, worked in the real window (BRW-1, BRW-6, BRW-7, UI-165).

#include "app_window.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/groove_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::test::ui;
namespace fs = std::filesystem;

namespace {

void write_sounds(const AppWindow& window)
{
    const fs::path folder = window.home() / "Samples";
    float pitch = 0.02F; // each has its own, for stars and tags go by what is in a file
    for (const auto* const name : {"Loops/Amber break.wav", "Loops/Basalt break.wav", "Kick.wav"}) {
        const fs::path file = folder / name;
        fs::create_directories(file.parent_path());
        std::vector<float> wave(96'000);
        for (std::size_t n = 0; n < wave.size(); ++n) {
            wave[n] = 0.5F * std::sin(static_cast<float>(n) * pitch)
                      * (1.0F - static_cast<float>(n % 12'000) / 12'000.0F);
        }
        evenflow::engine::write_audio_file(file, evenflow::engine::AudioData(48'000, {wave}));
        pitch += 0.01F;
    }
}

const Path field{"Browser", "Search the browser"};
const Path chosen{"Browser", "label:Chosen in the browser"};

void add_samples(AppWindow& app)
{
    app.click({"Browser", "+ Folder"});
    app.answer_chooser("Add a folder with sounds to the browser", app.home() / "Samples");
    app.wait_value({"Browser", "How many are found"}, "3 things");
}

} // namespace

TEST_CASE("A loop is found in the browser and put into a Slot without the mouse",
          "[ui][BRW-1][BRW-6][UI-165]")
{
    AppWindow app({.prepare = write_sounds});
    app.click({"Grid", "track:Audio 1"});
    app.press("down");
    app.press("down");
    app.press("ctrl+alt+b");
    app.wait_for(field);
    add_samples(app);
    app.click(field);
    app.type("loops basalt");
    app.wait_value(chosen, "Basalt break");
    app.wait_for({"Browser", "button:Sounds"});
    CHECK(app.shows({"Browser", "list:Found in the browser"}));
    CHECK(app.shows({"Browser", "label:Where the browser looks"}));
    app.keep_picture("browser");
    app.press("return");
    app.wait_for({"Grid", "slot:Audio 1, 2"});
    app.wait_until({"Grid", "slot:Audio 1, 2"}, "has the loop", [](const Part& part) {
        return part.value.find("Basalt break") != std::string::npos;
    });
    app.press("escape"); // the search goes first
    app.wait_value({"Browser", "How many are found"}, "3 things");
    app.press("ctrl+alt+b");
    app.wait_gone(field);
    app.pick_from_menu({"View", "Browser"});
    app.wait_for(field);
}

TEST_CASE("Sounds are swapped with the arrows, and have a star and tags", "[ui][BRW-5][BRW-7]")
{
    AppWindow app({.prepare = write_sounds});
    const Path slot{"Grid", "slot:Audio 1, 1"};
    const auto has = [&](const std::string& name) {
        app.wait_until(slot, "has " + name, [&](const Part& part) {
            return part.value.find(name) != std::string::npos;
        });
    };
    app.click({"Grid", "track:Audio 1"});
    app.press("down");
    app.press("ctrl+alt+b");
    app.wait_for(field);
    add_samples(app);
    app.wait_value(chosen, "Amber break");
    app.click({"Browser", "button:Put it in"});
    has("Amber break");
    app.click({"Browser", "Swap with the arrows"});
    app.press("down");
    has("Basalt break");
    app.press("down");
    has("Kick");
    app.press("return"); // it stays
    app.pick_from_menu({"Edit", "Undo Import File"});
    has("Amber break");

    app.click({"Browser", "button:Tags..."});
    app.wait_for({"Browser", "editor:Tags"});
    app.enter({"Browser", "editor:Tags"}, "slow, warm");
    app.wait_until({"Browser", "label:About it"}, "has its tags", [](const Part& part) {
        return part.value.find("slow, warm") != std::string::npos;
    });
    app.click(field);
    app.press("shift+f10");
    app.pick({"Favourite"});
    app.type("favourite");
    app.wait_value({"Browser", "How many are found"}, "1 found");
    app.click({"Browser", "Clear the search"});
    app.wait_value({"Browser", "How many are found"}, "3 things");
    app.click({"Browser", "Folders of the browser"});
    app.pick({(app.home() / "Samples").string(), "Take it out of the browser"});
    app.wait_value({"Browser", "How many are found"}, "0 things");
    app.click({"Browser", "Folders of the browser"});
    app.wait_for({"No folder yet"});
    app.press("escape");
}

TEST_CASE("Devices are dragged from the browser, which can be made wider", "[ui][BRW-6][UI-165]")
{
    AppWindow app;
    app.click({"Grid", "track:Audio 1"});
    app.press("ctrl+alt+b");
    for (const auto& [section, does] : {std::pair{"Presets", "Load"}, std::pair{"Grooves", "Apply"},
                                        std::pair{"This Project", "Go to it"}}) {
        app.click({"Browser", std::string("button:") + section});
        app.wait_for({"Browser", std::string("button:") + does});
    }
    app.click({"Browser", "button:Devices"});
    app.click(field);
    app.type("utility");
    app.wait_value(chosen, "Utility");
    const Path row{"Browser", "Found in the browser", "list item:Utility, Effect"};
    app.drag_to(row, {"Mixer", "button:Audio 1 solo"}, {}, [&app] {
        app.wait_for({"Dragged from the browser"});
        app.keep_picture("browser-refused");
    });
    app.wait_gone({"Dragged from the browser"});
    app.drag_to(row, {"Grid", "track:Audio 1"});
    app.wait_value({"Chain", "component:Effect 1", "Caption"}, "Utility");
    app.click({"Browser", "button:Load"});
    app.wait_value({"Chain", "component:Effect 2", "Caption"}, "Utility");

    const int width = app.part({"component:Browser"}).width;
    app.drag({"Width of the browser"}, 60, 0);
    app.wait_until({"component:Browser"}, "is wider", [&](const Part& part) { return part.width > width; });
    app.click({"Left panel", "button:CV"});
    app.wait_gone(field);
    app.click({"Left panel", "button:Fold left panel"});
    app.click({"Left panel", "button:Open the browser"});
    app.wait_for(field);
    app.click({"Transport", "button:Perform"});
    app.wait_gone(field);
    app.press("ctrl+alt+b");
    app.wait_for(field);
}

TEST_CASE("A groove of one's own is removed in the browser", "[ui][GRV-8]")
{
    // As the app keeps them: a small Project with the groove in it.
    AppWindow app({.prepare = [](const AppWindow& window) {
        evenflow::engine::write_groove_file(
            window.home() / ".config" / "Evenflow" / "Grooves",
            {.name = "Lazy", .steps = {{}, {.move = 3'000}, {}, {.move = 3'000}}});
    }});
    app.press("ctrl+alt+b");
    app.click({"Browser", "button:Grooves"});
    app.click(field);
    app.type("lazy");
    app.wait_value(chosen, "Lazy");
    app.right_click({"Browser", "Found in the browser", "list item:Lazy, Yours"});
    app.pick({"Remove..."});
    app.click({"dialog:Remove \"Lazy\"?", "button:Remove"});
    app.wait_value({"Browser", "How many are found"}, "0 found");
}

TEST_CASE("A sound is heard as it is chosen in the browser", "[ui][sound][BRW-8]")
{
    AppWindow app({.sound = true, .prepare = write_sounds});
    app.press("ctrl+alt+b");
    app.wait_for(field);
    add_samples(app);
    const Path main_level{"Mixer", "Main level", "meter:Peak"};
    const auto loud = [](const Part& part) { return part.value != "silent"; };
    app.wait_value(main_level, "silent");
    app.click(field);
    app.press("down");
    app.wait_until(main_level, "has the sound", loud);
    app.click({"Browser", "button:Preview"}); // off
    app.wait_value(main_level, "silent");
    app.wait_until({"Browser", "button:In time"}, "is off too",
                   [](const Part& part) { return !part.enabled; });
    app.click({"Browser", "button:Preview"});
    app.wait_until(main_level, "has it again", loud);
    app.click({"Browser", "button:In time"});
    app.wait_until({"Browser", "button:In time"}, "is on",
                   [](const Part& part) { return part.on; });
    app.set({"Browser", "slider:Preview volume"}, "0");
    app.wait_value(main_level, "silent");
}
