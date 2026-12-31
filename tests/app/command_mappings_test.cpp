// SPDX-License-Identifier: AGPL-3.0-or-later

// Buttons, pads and pedals that trigger commands (MAP-9), and how they are kept on the computer
// (MAP-4). The window's part is in tests/ui/recording_test.cpp.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/command_mappings.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace evenflow::app;
using evenflow::engine::ControlKind;
using evenflow::engine::ControlPress;
using evenflow::engine::ControlTrigger;
using evenflow::test::TempFolder;
using Run = CommandMappings::Run;

namespace {

CommandMapping pad(CommandId command, std::uint8_t note = 36, bool follows = false)
{
    return {.port = "Desk",
            .control = {.kind = ControlKind::note, .number = note},
            .command = command,
            .follows = follows};
}

} // namespace

TEST_CASE("Every command can be mapped, and is kept", "[app][MAP-4][MAP-9]")
{
    CommandMappings mappings;
    std::set<std::string_view> words;
    for (const Command& command : all_commands()) {
        INFO(command.word);
        CHECK(words.insert(command.word).second);
        CHECK(find_command_named(command.word) == &command);
        CHECK(find_command_of(command.id) == &command);
        CHECK(mappings.add(pad(command.id)).empty());
        CHECK(mappings.add(pad(command.id, 37, true)).empty() == command.is_switch);
    }
    CommandMapping pedal{.port = "A\tdesk",
                         .control = {.kind = ControlKind::control_change, .number = 64,
                                     .channel = 3},
                         .command = record_command,
                         .follows = true};
    REQUIRE(mappings.add(pedal).empty());

    const TempFolder folder;
    const auto file = command_mappings_file(folder.path());
    REQUIRE(save_command_mappings(file, mappings));
    const auto loaded = load_command_mappings(file);
    REQUIRE(loaded);
    CHECK(std::ranges::equal(loaded->entries(), mappings.entries(), {},
                             &CommandMappings::Entry::mapping, &CommandMappings::Entry::mapping));
}

TEST_CASE("A file of mappings that is broken says why, and what is newer is left out",
          "[app][MAP-4]")
{
    std::string error;
    const std::string first = "evenflow-command-mappings\t1\n";
    CHECK_FALSE(command_mappings_from_text("nonsense\n", &error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(command_mappings_from_text(first + "command\trecord\n", &error));
    CHECK_FALSE(command_mappings_from_text(
        first + "command\trecord\tpresses\tnote\t128\t0\tDesk\n", &error));
    CHECK_FALSE(command_mappings_from_text(
        first + "command\trecord\tpresses\tnote\t36\t0\t\n", &error));
    const auto newer = command_mappings_from_text(
        first + "command\tfly\tpresses\tnote\t36\t0\tDesk\nother\tthing\n"
                "command\trecord\tpresses\tnote\t36\t0\tDesk\n");
    REQUIRE(newer);
    REQUIRE(newer->entries().size() == 1);
    CHECK(newer->entries()[0].mapping == pad(record_command));
}

TEST_CASE("The engine is told what it does by itself", "[app][MAP-9][MAP-10]")
{
    CommandMappings mappings;
    REQUIRE(mappings.add(pad(play_stop_command)).empty());
    REQUIRE(mappings.add(pad(stop_all_sound_command)).empty());
    REQUIRE(mappings.add(pad(record_command, 36, true)).empty());
    const std::vector<ControlTrigger> triggers = mappings.triggers();
    REQUIRE(triggers.size() == 3);
    CHECK(triggers[0].does == ControlTrigger::Does::play_or_stop);
    CHECK(triggers[1].does == ControlTrigger::Does::stop_all_sound);
    CHECK(triggers[2].does == ControlTrigger::Does::nothing);
    CHECK(triggers[2].follows);
    // Which the app then does not do again.
    const std::vector<ControlPress> presses{{triggers[0].id, true}, {triggers[1].id, true}};
    CHECK(mappings.runs(presses, [](CommandId) { return false; }).empty());
}

TEST_CASE("A press runs its command, and a switch may follow the button", "[app][MAP-9]")
{
    CommandMappings mappings;
    REQUIRE(mappings.add(pad(record_command)).empty());
    REQUIRE(mappings.add(pad(loop_command, 37, true)).empty());
    REQUIRE(mappings.add(pad(launch_command, 38)).empty());
    const auto id = [&](std::size_t n) { return mappings.entries()[n].id; };
    bool on = false;
    const auto runs = [&](std::vector<ControlPress> presses) {
        return mappings.runs(presses, [&on](CommandId) { return on; });
    };
    CHECK(runs({{id(0), true}, {id(0), false}}) == std::vector<Run>{{record_command}});

    CHECK(runs({{id(1), true}}) == std::vector<Run>{{loop_command}});
    CHECK(runs({{id(1), false}}).empty()); // it is off
    CHECK(runs({{id(1), true}, {id(1), false}}).size() == 2);
    on = true;
    CHECK(runs({{id(1), true}}).empty());
    CHECK(runs({{id(1), false}}) == std::vector<Run>{{loop_command}});

    // A clip can sound for as long as the pad is held.
    CHECK(runs({{id(2), true}, {id(2), false}})
          == std::vector<Run>{{launch_command, true}, {launch_command, false}});

    const auto gone = id(0);
    mappings.remove(gone);
    CHECK(runs({{gone, true}}).empty());
    REQUIRE(mappings.add(pad(lock_command)).empty());
    CHECK(mappings.entries().back().id != gone);
}
