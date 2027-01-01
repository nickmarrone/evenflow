// SPDX-License-Identifier: AGPL-3.0-or-later

// The rows of tempo and time signature over the Timeline (TMP-9 to TMP-12), and what is held
// against them, by mouse and by keys.

#include "song.hpp"
#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace evenflow::test::ui;

namespace {

const Path ruler{"Timeline", "Ruler"};

Path tempo_at(const std::string& position)
{
    return {"Timeline", "Tempo changes", "tempo change:" + position};
}

Path signature_at(const std::string& position)
{
    return {"Timeline", "Time signature changes", "time signature change:" + position};
}

// Its song, with the rows open.
void open_rows(SongStage& song)
{
    AppWindow& app = song.app;
    app.click({"Timeline", "button:Tempo"});
    app.wait_for(tempo_at("1.1"));
}

} // namespace

TEST_CASE("Tempo changes are added, dragged, typed, ramped and deleted with the mouse",
          "[ui][TMP-9][TMP-12][sound]")
{
    SongStage song({.sound = true});
    AppWindow& app = song.app;
    open_rows(song);
    const std::string first = app.value(tempo_at("1.1"));
    const Path row{"Timeline", "Tempo changes"};
    app.double_click_at(row, song.at(row, 9.1, 13));
    app.wait_value(tempo_at("9.1"), first);
    app.double_click(tempo_at("9.1"));
    app.wait_for({"editor:Tempo from here"});
    app.type("90");
    app.press("return");
    app.wait_value(tempo_at("9.1"), "90.00");

    // From bar to bar, and freely with Alt.
    app.drag(tempo_at("9.1"), song.bars(2) + 2, 0);
    app.wait_for(tempo_at("11.1"));
    app.press("ctrl+z");
    app.wait_for(tempo_at("9.1"));

    app.right_click(tempo_at("1.1"));
    app.pick({"Ramp to the Next"});
    app.wait_value(tempo_at("1.1"), first + ", ramps to the next");
    app.right_click(tempo_at("9.1"));
    app.pick({"Type Tempo..."});
    app.type("5000");
    app.press("return");
    app.wait_until({"Status bar"}, "says why not", [&](const Part&) {
        return app.value(tempo_at("9.1")) == "90.00";
    });

    // Where the ruler is clicked.
    app.right_click_at(ruler, song.at(ruler, 5.1, 36));
    app.pick({"Add tempo change here"});
    app.wait_until(tempo_at("5.1"), "goes on with the ramp", [](const Part& part) {
        return part.value.find("ramps to the next") != std::string::npos;
    });
    app.right_click(tempo_at("5.1"));
    app.pick({"Delete Tempo Change"});
    app.wait_gone(tempo_at("5.1"));

    // The rows are remembered with the Project's view, and closed again.
    app.click({"Timeline", "button:Tempo"});
    app.wait_gone(tempo_at("9.1"));
}

TEST_CASE("Time signatures are added, moved, typed and deleted with the keys, and the ruler "
          "counts by them",
          "[ui][TMP-8][TMP-9][TMP-12][sound]")
{
    SongStage song({.sound = true});
    AppWindow& app = song.app;
    open_rows(song);
    app.click({"Timeline", "Add time signature"}); // there is one at the start
    app.click_at(ruler, song.at(ruler, 9, 36));
    app.wait_value({"Timeline", "ruler:Position"}, "9.1.1");
    app.click({"Timeline", "Add time signature"});
    app.wait_for(signature_at("9.1"));
    app.press("return");
    app.wait_for({"editor:Time signature from here"});
    app.type("3/4");
    app.press("return");
    app.wait_value(signature_at("9.1"), "3/4");
    // Four bars of 3/4 on, by the ruler.
    app.click_at(ruler, song.at(ruler, 13, 36));
    app.wait_value({"Timeline", "ruler:Position"}, "13.1.1");
    app.click(signature_at("9.1"));
    app.press("left");
    app.wait_for(signature_at("8.1"));
    app.press("right");
    app.press("right");
    app.wait_for(signature_at("10.1"));
    app.press("ctrl+left"); // to the first one, which stays
    app.press("delete");
    app.wait_value(signature_at("1.1"), "4/4");
    app.press("ctrl+right");
    app.press("delete");
    app.wait_gone(signature_at("10.1"));
    const Path signatures{"Timeline", "Time signature changes"};
    app.right_click_at(signatures, song.at(signatures, 13.1, 13));
    app.pick({"Add time signature here"});
    app.wait_value(signature_at("13.1"), "4/4");
    app.right_click(signature_at("13.1"));
    app.pick({"Type Time Signature..."});
    app.type("5/4");
    app.press("return");
    app.wait_value(signature_at("13.1"), "5/4");
    app.right_click(signature_at("13.1"));
    app.pick({"Delete Time Signature"});
    app.wait_gone(signature_at("13.1"));
}

TEST_CASE("A tempo typed against the Timeline is held until its release",
          "[ui][TMP-10][TMP-11][sound]")
{
    SongStage song({.sound = true});
    AppWindow& app = song.app;
    open_rows(song);
    const Path tempo{"Transport", "Tempo"};
    app.click_at(ruler, song.at(ruler, 9, 36));
    app.wait_value({"Timeline", "ruler:Position"}, "9.1.1");
    app.click({"Timeline", "Add tempo change"});
    app.wait_for(tempo_at("9.1"));
    app.press("return");
    app.type("90");
    app.press("return");
    app.wait_value(tempo_at("9.1"), "90.00");
    app.wait_until(tempo, "is the Timeline's", [](const Part& part) {
        return part.value.starts_with("90.00");
    });
    app.set(tempo, "150");
    app.wait_for({"Transport", "Release tempo"});
    CHECK(app.value(tempo_at("9.1")) == "90.00");
    app.click({"Transport", "Release tempo"});
    app.wait_gone({"Transport", "Release tempo"});
    app.wait_until(tempo, "is the Timeline's again", [](const Part& part) {
        return part.value.starts_with("90.00");
    });

    // The time signature by itself, and Release all.
    app.click({"Timeline", "Add time signature"});
    app.wait_for(signature_at("9.1"));
    app.set({"Transport", "Beats in a bar"}, "5");
    app.wait_for({"Transport", "Release time signature"});
    app.click({"Transport", "Release time signature"});
    app.wait_gone({"Transport", "Release time signature"});
    app.set(tempo, "150");
    app.wait_for({"Transport", "Release tempo"});
    app.click({"Release all"});
    app.wait_gone({"Transport", "Release tempo"});
}

TEST_CASE("The tempo is taken from a clip, by the menu", "[ui][TMP-13][sound]")
{
    SongStage song({.sound = true});
    AppWindow& app = song.app;
    open_rows(song);
    write_tone(app.home() / "Tone.wav", 48.0);
    app.drop_file(app.home() / "Tone.wav", {"Timeline", "clip:Stabs"});
    app.wait_for({"Timeline", "clip:Tone"});
    app.click({"Timeline", "clip:Tone"});
    app.pick_from_menu({"Edit", "Clips and Time", "Take the Tempo from This Clip"});
    app.wait_for(tempo_at("5.1"));
    app.pick_from_menu({"Edit", "Undo Take Tempo from Clip"});
    app.wait_gone(tempo_at("5.1"));
}
