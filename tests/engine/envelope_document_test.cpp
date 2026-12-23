// SPDX-License-Identifier: AGPL-3.0-or-later

// The envelope and every Modulator's trigger in the document (ENV-1 to ENV-7,
// MOD-21): their defaults, edits, and saving (PRJ-2, PRJ-3).

#include "wav_writer.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <stdexcept>
#include <string>
#include <string_view>

using namespace evenflow::engine;
using evenflow::test::TempFolder;
using Catch::Matchers::ContainsSubstring;

TEST_CASE("An envelope starts with its defaults and the trigger of where it is",
          "[engine][ENV-1][ENV-2][ENV-3][MOD-21]")
{
    Project project("envelope-test", 1);
    const TrackId bass = project.add_midi_track("Bass");
    const TrackId drums = project.add_audio_track("Drums");

    const Modulator& on_midi = project.modulator(project.add_envelope(bass));
    CHECK(on_midi.name == "Envelope 1");
    REQUIRE(on_midi.envelope() != nullptr);
    CHECK(on_midi.lfo() == nullptr);
    CHECK(on_midi.unipolar());
    CHECK(*on_midi.envelope() == Envelope{});
    CHECK(on_midi.envelope()->attack_s == 0.005);
    CHECK(on_midi.envelope()->decay_s == 0.3);
    CHECK(on_midi.envelope()->release_s == 0.2);
    CHECK(on_midi.envelope()->sustain == 0.7);
    CHECK(on_midi.envelope()->decay_curve == 0.5);
    CHECK(on_midi.trigger == ModulatorTrigger{.kind = TriggerKind::notes});

    CHECK(project.modulator(project.add_envelope(drums)).trigger.kind == TriggerKind::launches);
    CHECK(project.modulator(project.add_envelope(main_track)).trigger.kind
          == TriggerKind::launches);
    const Modulator& own = project.modulator(project.add_envelope());
    CHECK(own.name == "Project Envelope 4");
    CHECK(own.trigger.kind == TriggerKind::transport);
    // An LFO's is the transport, as before triggers.
    CHECK(project.modulator(project.add_lfo(bass)).trigger.kind == TriggerKind::transport);
}

TEST_CASE("An envelope and its trigger are saved and opened", "[engine][ENV-4][MOD-21][PRJ-3]")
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
                            .mode = EnvelopeMode::loop,
                            .from_zero = true,
                            .velocity = 0.75,
                            .legato = true};
    changed.trigger = {.kind = TriggerKind::notes, .track = lead};
    project.set_modulator(changed);
    CHECK(project.modulator(changed.id) == changed);

    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"("kind": "envelope")"));
    CHECK_THAT(document, ContainsSubstring(R"("mode": "loop")"));
    CHECK_THAT(document, ContainsSubstring(R"("trigger": "notes")"));
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.modulator(changed.id) == changed);
    CHECK(project_document(opened) == document);

    // An LFO's trigger is written only when it is not the transport, so that
    // what milestone 1 wrote is unchanged.
    const ModulatorId lfo = project.add_lfo(bass);
    CHECK(project_document(project).find(R"("trigger": "transport")") == std::string::npos);
    Modulator by_hand = project.modulator(lfo);
    by_hand.trigger.kind = TriggerKind::hand;
    project.set_modulator(by_hand);
    const Project again = read_project_document(project_document(project), folder.path());
    CHECK(again.modulator(lfo).trigger.kind == TriggerKind::hand);
}

TEST_CASE("A trigger's track must be there, and goes when its track does", "[engine][MOD-21]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId bass = project.add_midi_track("Bass");
    const TrackId lead = project.add_midi_track("Lead");
    Modulator changed = project.modulator(project.add_envelope(bass));
    changed.trigger.track = TrackId{999};
    CHECK_THROWS_AS(project.set_modulator(changed), std::out_of_range);
    changed.trigger.track = lead;
    project.set_modulator(changed);

    // Saved with it, and refused if it is not there.
    const std::string good = project_document(project);
    const std::string from = R"("trigger_track": )" + std::to_string(static_cast<int>(lead));
    const auto at = good.find(from);
    REQUIRE(at != std::string::npos);
    std::string broken = good;
    broken.replace(at, from.size(), R"("trigger_track": 999)");
    CHECK_THROWS_AS(read_project_document(broken, folder.path()), ProjectFileError);

    // Its track gone, it takes the one it is on again.
    project.remove_track(lead);
    CHECK(project.modulator(changed.id).trigger
          == ModulatorTrigger{.kind = TriggerKind::notes});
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
    refused(R"("trigger": "notes")", R"("trigger": "moon")");
}
