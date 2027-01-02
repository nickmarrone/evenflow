// SPDX-License-Identifier: AGPL-3.0-or-later

// What each command stands at and does, whatever asks for it: a menu, a key or a button of a
// controller (MAP-9, MAP-13), with a window that only notes what it is asked.

#include "recording_bench.hpp"

#include <evenflow/app/app_commands.hpp>
#include <evenflow/app/app_preferences.hpp>
#include <evenflow/app/command_mappings.hpp>
#include <evenflow/app/controller_answers.hpp>
#include <evenflow/app/project_models.hpp>
#include <evenflow/app/window_frame.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <vector>

using namespace evenflow::test;

namespace {

struct NoEditWindow final : EditWindow {
    [[nodiscard]] Part part() const override { return Part::grid; }
    [[nodiscard]] bool timeline_chosen() const override { return false; }
    [[nodiscard]] bool timeline_shows() const override { return false; }
    [[nodiscard]] std::optional<ModulatorId> module_selected() const override { return {}; }
    void say(Part, const std::string&) override {}
    void duplicate(Part) override {}
    void remove(Part) override {}
    void pasted(const std::string&) override {}
    void log(const std::string&) override {}
    [[nodiscard]] bool notes_show() const override { return false; }
    void show_notes(const NoteEditorModel::Result&) override {}
    [[nodiscard]] bool can_crop_clip() const override { return false; }
    void crop_clip() override {}
    [[nodiscard]] bool can_quantize_clip() const override { return false; }
    void quantize_clip() override {}
};

struct FakeWindow final : CommandWindow {
    ProjectSession* session_now = nullptr;
    ProjectModels* models_now = nullptr;
    const EditCommands* edits_now = nullptr;
    FrameChoices choices_now;
    AppPreferences preferences_now;
    bool exports = false;
    bool types = false;
    bool browser = false;
    bool scope = false;

    [[nodiscard]] ProjectSession* session() const override { return session_now; }
    [[nodiscard]] ProjectModels* models() const override { return models_now; }
    [[nodiscard]] const EditCommands* edits() const override { return edits_now; }
    [[nodiscard]] const FrameChoices& choices() const override { return choices_now; }
    [[nodiscard]] const AppPreferences& preferences() const override { return preferences_now; }
    [[nodiscard]] bool exporting() const override { return exports; }
    [[nodiscard]] bool typing() const override { return types; }
    [[nodiscard]] bool browser_shows() const override { return browser; }
    [[nodiscard]] bool scope_shows() const override { return scope; }
};

struct Rig {
    Bench bench;
    PluginCatalog catalog;
    ProjectModels models{*bench.session, bench.engine, catalog, bench.folder.path() / "settings"};
    OpenProjectModels& open = models.open();
    NoEditWindow edit_window;
    EditCommands edits{*bench.session, open, models.notes, edit_window};
    FakeWindow window;
    AppCommands commands{bench.engine, window};

    Rig()
    {
        window.session_now = &*bench.session;
        window.models_now = &models;
        window.edits_now = &edits;
    }
    [[nodiscard]] bool can(CommandId id) const { return commands.state(id).can; }
    [[nodiscard]] bool on(CommandId id) const { return commands.state(id).on.value(); }
    // Does it, and lets the engine come to it.
    void run(CommandId id)
    {
        CHECK(commands.run(id) == AppCommands::Done::here);
        bench.run(480);
    }
};

} // namespace

TEST_CASE("Every command that has a state says whether it is on, and no other does",
          "[app][MAP-9][MAP-13]")
{
    Rig rig;
    for (const Command& command : all_commands()) {
        INFO(command.word);
        CHECK(rig.commands.state(command.id).on.has_value() == command.has_state);
        CHECK((command.has_state || !command.is_switch));
    }
}

TEST_CASE("A switch is on once its command was done, and off after the next", "[app][MAP-9]")
{
    Rig rig;
    for (const CommandId id :
         {play_stop_command, punch_command, loop_command, lock_command}) {
        INFO(find_command_of(id)->word);
        REQUIRE_FALSE(rig.on(id));
        rig.run(id);
        CHECK(rig.on(id));
        rig.run(id);
        CHECK_FALSE(rig.on(id));
    }
    (void)rig.bench.armed("Voice", "Mic");
    rig.run(record_command);
    CHECK(rig.on(record_command));
    rig.run(record_command);
    CHECK_FALSE(rig.on(record_command));
}

TEST_CASE("Play / Stop is on for as long as the Transport plays, whatever started it", "[app][MAP-13]")
{
    Rig rig;
    REQUIRE(rig.bench.engine.transport().play());
    rig.bench.run(480);
    CHECK(rig.on(play_stop_command));
    rig.run(play_stop_command);
    CHECK_FALSE(rig.bench.engine.transport().state().playing);
}

TEST_CASE("What only the window knows is asked of it", "[app][MAP-9][MAP-13]")
{
    Rig rig;
    FakeWindow& window = rig.window;
    CHECK(rig.on(build_command));
    CHECK_FALSE(rig.on(perform_command));
    window.choices_now.layout = WindowLayout::perform;
    CHECK_FALSE(rig.on(build_command));
    CHECK(rig.on(perform_command));

    window.choices_now.timeline = true;
    CHECK(rig.on(timeline_command));
    window.choices_now.lower_fills = true;
    CHECK(rig.on(fill_command));
    window.choices_now.patch_view = true;
    CHECK(rig.on(patch_view_command));
    window.browser = true;
    CHECK(rig.on(browser_command));
    window.scope = true;
    CHECK(rig.on(scope_command));
    CHECK(rig.on(automation_follows_command) == window.preferences_now.automation_follows_clips);
    CHECK_FALSE(rig.on(map_controllers_command));
    rig.open.controllers.start();
    CHECK(rig.on(map_controllers_command));

    for (const CommandId id : {new_command, save_as_command, settings_command, perform_command,
                               timeline_command, copy_command, launch_command, find_command}) {
        CHECK(rig.commands.run(id) == AppCommands::Done::by_the_window);
    }
}

TEST_CASE("The buttons of a controller show whether Play / Stop, Perform and Build are on",
          "[app][MAP-13]")
{
    Rig rig;
    CommandMappings mappings;
    std::uint8_t note = 36;
    for (const CommandId id : {play_stop_command, perform_command, build_command, undo_command}) {
        REQUIRE(mappings.add({.port = "Desk",
                              .control = {.kind = ControlKind::note, .number = note++},
                              .command = id}).empty());
    }
    MidiPortSettings ports;
    REQUIRE(ports.set_choice(PortDirection::output, "Desk", {.remote = true}));
    evenflow::test::set_midi_outputs(rig.bench.engine, {{"Desk"}});
    ControllerAnswers answers(rig.bench.engine);
    std::size_t read = 0;
    // What each was told last, as the window has them told many times a second.
    std::map<int, int> lit;
    const auto tell = [&] {
        answers.send(rig.bench.project(), rig.bench.session->grid(), mappings,
                     [&](CommandId id) { return rig.commands.state(id).on.value_or(false); },
                     [](const evenflow::engine::SwitchTarget&) { return false; }, ports);
        rig.bench.run(960);
        const auto& events = rig.bench.device->midi_events(0);
        for (; read < events.size(); ++read) {
            lit[events[read].message.data1] = events[read].message.data2;
        }
    };
    tell();
    CHECK(lit == std::map<int, int>{{36, 0}, {37, 0}, {38, 127}});
    rig.run(play_stop_command);
    rig.window.choices_now.layout = WindowLayout::perform;
    tell();
    CHECK(lit == std::map<int, int>{{36, 127}, {37, 127}, {38, 0}});
}

TEST_CASE("A switch that follows its button is on for as long as that is down", "[app][MAP-9]")
{
    Rig rig;
    CommandMappings mappings;
    REQUIRE(mappings.add({.port = "Desk",
                          .control = {.kind = ControlKind::note, .number = 36},
                          .command = lock_command,
                          .follows = true}).empty());
    const auto press = [&](bool down) {
        const std::vector<ControlPress> presses{
            {.trigger = mappings.entries().front().id, .down = down}};
        for (const CommandMappings::Run& run : mappings.runs(presses, [&](CommandId id) {
                 return rig.commands.state(id).on.value_or(false);
             })) {
            rig.run(run.command);
        }
    };
    press(true);
    CHECK(rig.on(lock_command));
    press(true);
    CHECK(rig.on(lock_command));
    press(false);
    CHECK_FALSE(rig.on(lock_command));
}

TEST_CASE("A command can be chosen only while there is something for it", "[app][UI-64]")
{
    Rig rig;
    FakeWindow& window = rig.window;
    const auto with = [&](std::initializer_list<CommandId> ids, bool can) {
        for (const CommandId id : ids) {
            INFO(find_command_of(id)->word);
            CHECK(rig.can(id) == can);
        }
    };
    SECTION("before a Project is open")
    {
        window.session_now = nullptr;
        window.models_now = nullptr;
        window.edits_now = nullptr;
        with({new_command, open_command, settings_command, play_stop_command}, true);
        with({undo_command, lock_command, record_command, launch_command, copy_command, loop_command,
              first_place_command, plugin_windows_command, release_command, find_command,
              stop_all_command, next_scene_command, arm_command}, false);
        for (const Command& command : all_commands()) {
            (void)rig.commands.state(command.id); // none of them asks a Project that is not there
        }
    }
    SECTION("undo and redo")
    {
        ProjectEditor& editor = rig.bench.session->editor();
        while (editor.undo()) {
        }
        with({undo_command}, false);
        REQUIRE(editor.edit("Tempo", [&] {
            rig.bench.project().set_tempo(Tempo::from_bpm(90.0));
        }).empty());
        with({undo_command}, true);
        with({redo_command}, false);
        REQUIRE(editor.undo());
        with({redo_command}, true);
    }
    SECTION("the Timeline, in sight")
    {
        with({zoom_in_command, show_all_command, lanes_command, takes_command}, false);
        with({next_scene_command, previous_scene_command}, true);
        window.choices_now.timeline = true;
        with({zoom_in_command, show_all_command, lanes_command, takes_command}, true);
        with({next_scene_command, previous_scene_command}, false);
        window.choices_now.lower_fills = true;
        with({zoom_in_command, show_all_command, lanes_command, takes_command}, false);
    }
    SECTION("a text field takes Copy, Cut and Paste")
    {
        with({paste_command}, false);
        window.types = true;
        with({copy_command, cut_command, paste_command}, true);
    }
    SECTION("a Scene is launched from the Grid, and not out of sight")
    {
        rig.bench.session->grid().select_scene(0);
        with({launch_command}, true);
        window.choices_now.timeline = true;
        with({launch_command, record_scene_command}, false);
    }
    SECTION("recording into the next empty Slot needs a track that is armed")
    {
        with({record_below_command}, false);
        (void)rig.bench.armed("Voice", "Mic");
        with({record_below_command}, true);
    }
}

TEST_CASE("While an export runs no command does anything", "[app][EXP-12]")
{
    Rig rig;
    rig.window.exports = true;
    for (const Command& command : all_commands()) {
        CHECK(rig.commands.run(command.id) == AppCommands::Done::here);
    }
    rig.bench.run(480);
    CHECK_FALSE(rig.bench.engine.transport().state().playing);
    CHECK_FALSE(rig.bench.session->edit_lock().on());
    CHECK_FALSE(rig.on(record_command));
}
