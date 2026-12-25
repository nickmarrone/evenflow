// SPDX-License-Identifier: AGPL-3.0-or-later

// The Scope between the Project and the engine (TOOL-61, TOOL-62, TOOL-65).

#include "../engine/wav_writer.hpp"

#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/scope_watch.hpp>
#include <evenflow/engine/attenuverter.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::TempFolder;
using Catch::Matchers::WithinAbs;

namespace {

struct Rig {
    Rig()
    {
        engine.update(project);
        device.start();
    }
    ~Rig() { device.stop(); }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;
    Rig(Rig&&) = delete;
    Rig& operator=(Rig&&) = delete;

    void run(std::size_t frames = 9'600)
    {
        device.step(frames);
        scope.tick();
    }
    // What the newest of a trace is.
    [[nodiscard]] std::optional<double> volts(std::size_t trace) const
    {
        const auto found = scope.picture().volts_at(trace, 1.0);
        return found ? std::optional(std::round(*found * 100.0) / 100.0) : std::nullopt;
    }
    [[nodiscard]] ScopeSignal signal(std::size_t n) const
    {
        return ModulationSource{modules[n]};
    }

    TempFolder folder;
    Project project{folder.path(), 0};
    // Each puts out one volt more than the one before. They are there before the history begins.
    std::array<ModulatorId, 6> modules = [this] {
        std::array<ModulatorId, 6> made{};
        for (std::size_t n = 0; n < made.size(); ++n) {
            made[n] = project.add_attenuverter();
            Modulator changed = project.modulator(made[n]);
            std::get<Attenuverter>(changed.kind).offset =
                static_cast<double>(n) + 1.0;
            project.set_modulator(changed);
        }
        return made;
    }();
    Engine engine;
    LoopbackDevice device{engine,
                          {.sample_rate = 48'000.0,
                           .max_block_frames = 256,
                           .input_channels = 0,
                           .output_channels = 2}};
    ProjectEditor editor{project, engine};
    ScopeWatch scope{editor, engine};
};

} // namespace

TEST_CASE("Show in Scope takes a free trace, and the picture has what the module puts out",
          "[app][cv][TOOL-61][TOOL-62]")
{
    Rig rig;
    rig.scope.open(true);
    CHECK(rig.scope.show(rig.signal(0)) == 0);
    CHECK(rig.scope.show(rig.signal(1)) == 1);
    CHECK(rig.scope.show(rig.signal(0)) == 0); // it has one
    rig.run();
    CHECK(rig.volts(0) == 1.0);
    CHECK(rig.volts(1) == 2.0);
    CHECK_FALSE(rig.volts(2));
    CHECK_FALSE(rig.scope.shows(2));

    rig.scope.show(rig.signal(2));
    rig.scope.show(rig.signal(3));
    CHECK(rig.scope.show(rig.signal(4)) == 3); // none is free
    rig.scope.clear(1);
    CHECK(rig.scope.show(rig.signal(5)) == 1);
    rig.run();
    CHECK(rig.volts(0) == 1.0);
    CHECK(rig.volts(1) == 6.0);
    CHECK(rig.volts(3) == 5.0);
    CHECK_FALSE(rig.editor.history().can_undo());
}

TEST_CASE("One trace follows what is selected, and the others go on without a gap",
          "[app][cv][TOOL-62]")
{
    Rig rig;
    rig.scope.open(true);
    rig.scope.set_span(ScopeSeconds{0.5});
    rig.scope.show(rig.signal(0));
    rig.scope.select(rig.signal(1));
    rig.scope.follow(3);
    rig.run(24'000);
    CHECK(rig.volts(3) == 2.0);
    rig.scope.select(std::nullopt); // of which there is none
    rig.scope.select(rig.signal(2));
    rig.run(4'800);
    CHECK(rig.volts(3) == 3.0);
    for (const auto& column : rig.scope.picture().columns(3, 100)) {
        REQUIRE((!column || column->low > 2.9F)); // nothing of the one before
    }
    for (const auto& column : rig.scope.picture().columns(0, 100)) {
        REQUIRE(column);
    }
    // It goes on following, whatever is shown on the others.
    rig.scope.show(rig.signal(3));
    rig.scope.show(rig.signal(4));
    CHECK(rig.scope.show(rig.signal(5)) == 2);
    CHECK(rig.scope.settings().signals[3] == rig.signal(2));
    rig.scope.show(3, rig.signal(0));
    CHECK_FALSE(rig.scope.settings().follows);
}

TEST_CASE("A signal that is removed leaves the Scope, and undo brings it back",
          "[app][cv][TOOL-65]")
{
    Rig rig;
    rig.scope.open(true);
    rig.scope.show(rig.signal(0));
    rig.run();
    CHECK(rig.editor
              .edit("Remove the module",
                    [&] { rig.project.remove_modulator(rig.modules[0]); })
              .empty());
    rig.run();
    CHECK_FALSE(rig.scope.shows(0));
    CHECK_FALSE(rig.volts(0));
    REQUIRE(rig.editor.undo());
    rig.run();
    rig.run(); // the first one came before it was asked for
    CHECK(rig.scope.shows(0));
    CHECK(rig.volts(0) == 1.0);
}

TEST_CASE("Nothing is watched while the Scope is closed, and it opens with nothing old",
          "[app][cv][TOOL-65]")
{
    Rig rig;
    rig.scope.show(rig.signal(0));
    rig.run();
    CHECK_FALSE(rig.volts(0));
    rig.scope.open(true);
    rig.run(2'400);
    CHECK(rig.volts(0) == 1.0);
    rig.scope.open(false);
    rig.device.step(48'000);
    ScopePart part;
    CHECK_FALSE(rig.engine.read_scope(part));
    rig.scope.open(true);
    rig.run(2'400);
    const auto columns = rig.scope.picture().columns(0, 100); // of a tenth of a second
    CHECK_FALSE(columns[20]);
    CHECK(columns[80]);
}

TEST_CASE("Groups of signals have names, and only the one that shows is watched",
          "[app][cv][TOOL-72]")
{
    Rig rig;
    rig.scope.open(true);
    CHECK(rig.scope.groups().all.front().name == "Group 1");
    rig.scope.rename_group("Drums");
    rig.scope.show(rig.signal(0));
    rig.scope.set_fitted(true);

    rig.scope.add_group();
    CHECK(rig.scope.groups().all.size() == 2);
    CHECK(rig.scope.groups().all[1].name == "Group 1"); // which none has now
    CHECK_FALSE(rig.scope.shows(0));
    CHECK_FALSE(rig.scope.settings().fitted);
    rig.scope.show(rig.signal(4));
    rig.scope.show(rig.signal(5));
    rig.run();
    rig.run();
    CHECK(rig.volts(0) == 5.0);
    CHECK(rig.volts(1) == 6.0);

    rig.scope.show_group(0);
    rig.run();
    rig.run();
    CHECK(rig.scope.settings().fitted);
    CHECK(rig.volts(0) == 1.0);
    CHECK_FALSE(rig.volts(1));

    // A copy comes next to it, and what is changed there is not changed in the first.
    rig.scope.add_group(true);
    CHECK(rig.scope.groups().shown == 1);
    CHECK(rig.scope.groups().all[1].name == "Drums copy");
    rig.scope.clear(0);
    rig.scope.show_group(0);
    CHECK(rig.scope.shows(0));

    // One that follows shows what is selected by the time it is shown again.
    rig.scope.follow(3);
    rig.scope.show_group(2);
    rig.scope.select(rig.signal(2));
    rig.scope.show_group(0);
    CHECK(rig.scope.settings().signals[3] == rig.signal(2));

    rig.scope.remove_group();
    rig.scope.remove_group();
    CHECK(rig.scope.groups().all.size() == 1);
    CHECK(rig.scope.shows(1));
    rig.scope.remove_group(); // the last one stays
    CHECK(rig.scope.groups().all.size() == 1);
    CHECK_FALSE(rig.editor.history().can_undo());
}

TEST_CASE("A pitch in volts is read as a note", "[app][cv][TOOL-61]")
{
    CHECK(note_of_volts(0.0) == "C4");
    CHECK(note_of_volts(1.0) == "C5");
    CHECK(note_of_volts(3.0 / 12.0 + 0.01) == "D#4 +12");
    CHECK(note_of_volts(-1.0 / 12.0 - 0.0025) == "B3 -3");
    CHECK(note_of_volts(9.0).empty());
}
