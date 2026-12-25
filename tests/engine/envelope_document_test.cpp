// SPDX-License-Identifier: AGPL-3.0-or-later

// The envelope and what every Modulator's gate is patched to in the document (ENV-1 to ENV-7,
// MOD-21): their defaults, edits, and saving (PRJ-2, PRJ-3).

#include "wav_writer.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <stdexcept>
#include <optional>
#include <string>
#include <vector>
#include <string_view>

using namespace evenflow::engine;
using evenflow::test::TempFolder;
using Catch::Matchers::ContainsSubstring;

namespace {

ModulationSource notes_of(TrackId track)
{
    return NoteValueSource{.track = track, .value = NoteValue::gate};
}

using Sources = std::vector<ModulationSource>;

} // namespace

TEST_CASE("An envelope starts with its defaults and the trigger of where it is",
          "[engine][ENV-1][ENV-2][ENV-3][TOOL-47]")
{
    Project project("envelope-test", 1);
    const TrackId bass = project.add_midi_track("Bass");
    const TrackId drums = project.add_audio_track("Drums");

    const Modulator& on_midi = project.modulator(project.add_envelope(bass));
    CHECK(on_midi.name == "ENV 1");
    REQUIRE(on_midi.envelope() != nullptr);
    CHECK(on_midi.lfo() == nullptr);
    CHECK(on_midi.range().unipolar());
    CHECK(*on_midi.envelope() == Envelope{});
    CHECK(on_midi.envelope()->attack_s == 0.005);
    CHECK(on_midi.envelope()->decay_s == 0.3);
    CHECK(on_midi.envelope()->release_s == 0.2);
    CHECK(on_midi.envelope()->sustain == 0.7);
    CHECK(on_midi.envelope()->decay_curve == 0.5);
    CHECK(project.gates_into(on_midi.id) == Sources{notes_of(bass)});
    // At its whole strength, as any Amount to a setting.
    CHECK(project.amounts().front().strength == 1.0);
    CHECK(project.amounts().front().destination
          == ModulationDestination{ModulatorSettingDestination{on_midi.id, EnvelopeSetting::gate}});

    CHECK(project.gates_into(project.add_envelope(drums)) == Sources{LaunchSource{drums}});
    // Nothing is launched on Main.
    CHECK(project.gates_into(project.add_envelope(main_track)) == Sources{TransportSource{}});
    const Modulator& own = project.modulator(project.add_envelope());
    CHECK(own.name == "Project ENV 4");
    CHECK(project.gates_into(own.id) == Sources{TransportSource{}});
    CHECK(project.gates_into(project.add_lfo(bass)) == Sources{TransportSource{}});
    CHECK(project.gates_into(project.add_follower(bass)).empty()); // it has no gate
}

TEST_CASE("An envelope and its trigger are saved and opened", "[engine][ENV-4][TOOL-47][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId bass = project.add_midi_track("Bass");
    const TrackId lead = project.add_midi_track("Lead");
    Modulator changed = project.modulator(project.add_envelope(bass));
    changed.kind = Envelope{.delay_s = 0.5,
                            .attack_s = 1.25,
                            .hold_s = 0.1,
                            .decay_s = 2.0,
                            .release_s = 3.0,
                            .sustain = 0.25,
                            .attack_curve = -0.5,
                            .decay_curve = 0.0,
                            .release_curve = 1.0,
                            .mode = EnvelopeMode::dahdsr,
                            .loop = true,
                            .from_zero = true,
                            .velocity = 0.75,
                            .legato = true};
    project.set_modulator(changed);
    project.set_gate(changed.id, notes_of(lead));
    CHECK(project.modulator(changed.id) == changed);

    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"("kind": "envelope")"));
    CHECK_THAT(document, ContainsSubstring(R"("mode": "dahdsr")"));
    CHECK_THAT(document, ContainsSubstring(R"("kind": "note_gate")"));
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.modulator(changed.id) == changed);
    CHECK(opened.gates_into(changed.id) == Sources{notes_of(lead)});
    CHECK(project_document(opened) == document);

    // Every other gate, and nothing at all.
    const TrackId drums = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(bass);
    for (const std::optional<ModulationSource>& gate :
         {std::optional<ModulationSource>{TransportSource{}},
          std::optional<ModulationSource>{LaunchSource{drums}},
          std::optional<ModulationSource>{ModuleOutput{changed.id}},
          std::optional<ModulationSource>{}}) {
        project.set_gate(lfo, gate);
        const Project again = read_project_document(project_document(project), folder.path());
        CHECK(again.gates_into(lfo) == (gate ? Sources{*gate} : Sources{}));
    }
}

TEST_CASE("The track of a gate must be there, and the cable goes when it does",
          "[engine][TOOL-47]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId bass = project.add_midi_track("Bass");
    const TrackId lead = project.add_midi_track("Lead");
    const TrackId drums = project.add_audio_track("Drums");
    const ModulatorId envelope = project.add_envelope(bass);
    CHECK_THROWS_AS(project.set_gate(envelope, notes_of(TrackId{999})), std::out_of_range);
    CHECK_THROWS_AS(project.set_gate(envelope, notes_of(drums)), std::out_of_range); // no notes
    CHECK(project.gates_into(envelope) == Sources{notes_of(bass)});
    project.set_gate(envelope, notes_of(lead));

    project.remove_track(lead);
    CHECK(project.gates_into(envelope).empty());
    CHECK(project.amounts().empty());
}

TEST_CASE("What starts a Modulator goes with its copies", "[engine][TOOL-47][MOD-18]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId bass = project.add_midi_track("Bass");
    const TrackId lead = project.add_midi_track("Lead");
    const TrackId drums = project.add_audio_track("Drums");
    const ModulatorId envelope = project.add_envelope(bass);

    SECTION("duplicated, with its mappings or without")
    {
        project.set_gate(envelope, LaunchSource{drums});
        CHECK(project.gates_into(project.duplicate_modulator(envelope, false))
              == Sources{LaunchSource{drums}});
        CHECK(project.gates_into(project.duplicate_modulator(envelope, true))
              == Sources{LaunchSource{drums}});
        CHECK(project.amounts().size() == 3);
    }
    SECTION("pasted on another track, whose notes start it there")
    {
        const Project from = project;
        CHECK(project.gates_into(project.paste_modulator(from, envelope, lead))
              == Sources{notes_of(lead)});
        // One without notes: those it had.
        CHECK(project.gates_into(project.paste_modulator(from, envelope, drums))
              == Sources{notes_of(bass)});
        // In a Project that has no such track, what starts a new one there.
        Project other(folder.path(), 0);
        const TrackId audio = other.add_audio_track("Audio");
        (void)other.add_audio_track("Audio 2");
        CHECK(other.gates_into(other.paste_modulator(from, envelope, audio))
              == Sources{LaunchSource{audio}});
    }
    SECTION("moved to another track")
    {
        project.move_modulator(envelope, lead);
        CHECK(project.gates_into(envelope) == Sources{notes_of(lead)});
        project.move_modulator(envelope, drums);
        CHECK(project.gates_into(envelope) == Sources{LaunchSource{drums}});
        project.move_modulator(envelope, {});
        CHECK(project.gates_into(envelope) == Sources{TransportSource{}});
        // One that something else starts keeps that.
        project.move_modulator(envelope, bass);
        CHECK(project.gates_into(envelope) == Sources{TransportSource{}});
    }
    SECTION("with its settings, in place of what started the other")
    {
        const Project from = project;
        const ModulatorId other = project.add_envelope(drums);
        project.replace_settings(other, from, envelope);
        CHECK(project.gates_into(other).size() == 1);
    }
    SECTION("with a copy of its track")
    {
        const TrackId copied = project.duplicate_track(bass);
        const ModulatorId copy = project.track(copied).modulators.front().id;
        CHECK(project.gates_into(copy) == Sources{notes_of(copied)});
    }
}

TEST_CASE("A Modulator set to one per voice is started by its track's notes",
          "[engine][TOOL-47][VOX-1]")
{
    Project project("per-voice-gate", 1);
    const TrackId bass = project.add_midi_track("Bass");
    const TrackId drums = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(bass);
    project.set_per_voice(lfo, true);
    CHECK(project.per_voice(lfo));
    CHECK(project.gates_into(lfo) == Sources{notes_of(bass)});
    project.set_per_voice(lfo, false);
    CHECK(project.gates_into(lfo) == Sources{notes_of(bass)}); // as it was
    project.set_gate(lfo, LaunchSource{drums});
    project.set_per_voice(lfo, true);
    CHECK(project.gates_into(lfo) == Sources{LaunchSource{drums}}); // what was chosen stays
    CHECK_THROWS_AS(project.set_per_voice(project.add_lfo(drums), true), std::invalid_argument);
}

TEST_CASE("A document with a broken envelope is refused", "[engine][ENV-2][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId bass = project.add_midi_track("Bass");
    (void)project.add_envelope(bass);
    const std::string good = project_document(project);
    CHECK_NOTHROW((void)read_project_document(good, folder.path()));
    const auto refused = [&](std::string_view from, std::string_view to) {
        std::string text = good;
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        CHECK_THROWS_AS(read_project_document(text, folder.path()), ProjectFileError);
    };
    refused(R"("attack_s": 0.005)", R"("attack_s": 61)");
    refused(R"("attack_s": 0.005)", R"("attack_s": -1)");
    refused(R"("sustain": 0.7)", R"("sustain": 1.5)");
    refused(R"("decay_curve": 0.5)", R"("decay_curve": 2)");
    refused(R"("mode": "held")", R"("mode": "sometimes")");
    refused(R"("kind": "note_gate")", R"("kind": "moon")");
}
