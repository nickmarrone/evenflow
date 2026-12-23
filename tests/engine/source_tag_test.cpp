// SPDX-License-Identifier: AGPL-3.0-or-later

// The tags of the Modulation Sources (MOD-23).

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include "wav_writer.hpp"

#include <catch2/catch_test_macros.hpp>

#include <regex>
#include <string>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::TempFolder;

TEST_CASE("Each Source has a tag of its own, which it keeps", "[engine][MOD-23]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId track = project.add_midi_track("Pad");
    const TrackId other = project.add_midi_track("Bass");
    const ModulatorId first = project.add_lfo(track);
    const ModulatorId second = project.add_lfo(other);
    const ModulatorId third = project.add_lfo();
    const ModulatorId envelope = project.add_envelope(track);
    CHECK(project.tag_of(first) == "L1");
    CHECK(project.tag_of(second) == "L2");
    CHECK(project.tag_of(third) == "L3");
    CHECK(project.tag_of(envelope) == "E1");
    CHECK(project.tag_of(project.add_step_sequencer(track)) == "Q1");
    CHECK(project.tag_of(project.add_follower(track)) == "F1");
    CHECK(project.tag_of(project.add_random()) == "R1");
    CHECK(project.tag_of(NoteValueSource{.track = other, .value = NoteValue::velocity}) == "N1");
    CHECK(project.tag_of(NoteValueSource{.track = track, .value = NoteValue::random}) == "N3");

    // Moved, renamed, or with another gone, they stay; a new one has the lowest that is free.
    project.move_modulator(third, track);
    project.remove_modulator(first);
    CHECK(project.tag_of(first).empty());
    CHECK(project.tag_of(second) == "L2");
    CHECK(project.tag_of(third) == "L3");
    const ModulatorId copy = project.duplicate_modulator(third, false);
    CHECK(project.tag_of(copy) == "L1");
    CHECK(project.tag_of(third) == "L3");
    CHECK(project.tag_of(project.paste_modulator(project, second, ModulatorOwner{})) == "L4");

    // A copied track's are its own.
    const TrackId twin = project.duplicate_track(track);
    std::vector<std::string> tags;
    for (const Track& each : project.tracks()) {
        if (each.id == twin) {
            for (const Modulator& modulator : each.modulators) {
                tags.push_back(project.tag_of(modulator.id));
            }
        }
    }
    CHECK(tags == std::vector<std::string>{"E2", "Q2", "F2", "L5", "L6"});
}

TEST_CASE("The Macros of all Stacks have different tags", "[engine][MOD-23][MAC-1]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId track = project.add_midi_track("Pad");
    const auto macros = [&](DeviceId stack) {
        std::string tags;
        for (const Macro& macro :
             project.tracks().front().device<StackDevice>(stack)->macros) {
            tags += project.tag_of(macro.id) + " ";
        }
        return tags;
    };
    const DeviceId stack = project.add_device(track, StackDevice::of(StackRole::effect));
    CHECK(macros(stack) == "M1 M2 M3 M4 M5 M6 M7 M8 ");
    project.remove_macro(project.tracks().front().device<StackDevice>(stack)->macros[1].id);
    const DeviceId copy = project.duplicate_stack(stack);
    CHECK(macros(stack) == "M1 M3 M4 M5 M6 M7 M8 ");
    CHECK(macros(copy) == "M2 M9 M10 M11 M12 M13 M14 ");
}

TEST_CASE("Tags are saved, and a Project from before them is given some", "[engine][MOD-23][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId track = project.add_midi_track("Pad");
    const ModulatorId gone = project.add_lfo();
    const ModulatorId kept = project.add_lfo(track);
    const DeviceId stack = project.add_device(track, StackDevice::of(StackRole::effect));
    const MacroId macro = project.tracks().front().device<StackDevice>(stack)->macros[2].id;
    project.remove_modulator(gone);
    const std::string document = project_document(project);

    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.tag_of(kept) == "L2");
    CHECK(opened.tag_of(macro) == "M3");
    CHECK(project_document(opened) == document);

    const Project old = read_project_document(
        std::regex_replace(document, std::regex(R"("tag": \d+, )"), ""), folder.path());
    CHECK(old.tag_of(kept) == "L1");
    CHECK(old.tag_of(macro) == "M3");
}
