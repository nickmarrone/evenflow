// SPDX-License-Identifier: AGPL-3.0-or-later

// The window Tuning (SCL-3, SCL-6), worked in the real window.

#include "app_window.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using namespace evenflow::test::ui;
namespace fs = std::filesystem;

namespace {

void write_tunings(const AppWindow& window)
{
    fs::create_directories(window.home());
    std::ofstream(window.home() / "fives.scl") << "Five steps\n5\n240.\n480.\n720.\n960.\n2/1\n";
    std::ofstream(window.home() / "wrong.scl") << "Wrong\n2\nx\n2/1\n";
}

} // namespace

TEST_CASE("The Project and a track are tuned in the window Tuning", "[ui][SCL-3][SCL-6][BRW-1][DEV-10]")
{
    AppWindow app({.prepare = write_tunings});
    add_midi_track(app);
    choose_instrument(app, "Hardware Instrument");
    app.pick_from_menu({"File", "Tuning..."});
    const Path project{"window:Tuning", "component:The Project"};
    const Path track{"window:Tuning", "component:MIDI 1"};
    const auto in = [](Path row, const std::string& part) {
        row.push_back(part);
        return row;
    };
    const Path about{"window:Tuning", "About the tunings"};

    app.click(in(project, "button:Load..."));
    app.answer_chooser("Load a tuning", app.home() / "wrong.scl");
    app.wait_value(about, "wrong.scl was not loaded: Line 3: a pitch is to be in cents, as "
                          "701.955, or a ratio, as 3/2.");
    app.click(in(track, "button:Load..."));
    app.answer_chooser("Load a tuning", app.home() / "fives.scl");
    app.wait_value(in(track, "choice:Tuning of the track"), "fives");
    app.wait_value(about, "");
    // The hardware takes none, until it has them by pitch bend.
    const Path warning = in(track, "Not in the tuning");
    const Path by_bend = in(track, "toggle:By pitch bend");
    app.wait_value(warning, "The Hardware Instrument on MIDI 1 takes no tunings.");
    app.keep_picture("tuning");
    app.click(by_bend);
    app.wait_until(by_bend, "is on", [](const Part& part) { return part.on; });
    app.wait_until("nothing is said of it", [&] { return !app.shows(warning); });
    app.enter(in(track, "Bend range"), "12");
    app.wait_value(in(track, "Bend range"), "\xC2\xB1" "12 st");
    app.choose(in(project, "choice:Tuning of the Project"), "fives");
    app.wait_value(in(project, "choice:Tuning of the Project"), "fives");
    app.choose(in(track, "choice:Tuning of the track"), "The Project's");
    app.wait_value(in(track, "choice:Tuning of the track"), "The Project's");
    app.choose(in(project, "choice:Tuning of the Project"), "Equal");
    const Path own{"window:Tuning", "Your tunings..."};
    app.click(own);
    app.pick({"fives", "Rename..."});
    app.wait_for({"dialog:Rename Tuning", "Tuning name"});
    app.enter({"dialog:Rename Tuning", "Tuning name"}, "Slendro");
    app.wait_gone({"dialog:Rename Tuning"});
    app.choose(in(project, "choice:Tuning of the Project"), "Slendro");
    app.wait_value(in(project, "choice:Tuning of the Project"), "Slendro");
    app.enter({"window:Tuning", "Reference of the tunings"}, "432");
    app.wait_value({"window:Tuning", "Reference of the tunings"}, "432.0 Hz");
    app.click(own);
    app.pick({"Slendro", "Move to Trash"});
    // Or it is said that the system has no trash for the test's folder.
    const auto file = app.settings() / "Tunings" / "Slendro.scl";
    app.wait_until("it is gone, or why not is said", [&] {
        return !std::filesystem::exists(file)
               || app.look().text().find("could not be moved to the trash") != std::string::npos;
    });
}
