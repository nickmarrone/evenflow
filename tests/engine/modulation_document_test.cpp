// SPDX-License-Identifier: AGPL-3.0-or-later

// The LFO and its Amounts in the document (LFO-1, LFO-2, MOD-2, MOD-9,
// MOD-10): editing, undo (PRJ-30) and saving (PRJ-2, PRJ-3).

#include "wav_writer.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::TempFolder;
using Catch::Matchers::ContainsSubstring;
using evenflow::test::mappings_of;

namespace {

constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();

// An id, as the file says it.
template <typename Id>
std::string number(Id id)
{
    return std::to_string(static_cast<std::uint64_t>(id));
}

TrackId volume_track(const ModulationAmount& amount)
{
    return std::get<TrackVolumeDestination>(amount.destination).track;
}

// What a new LFO's line in the file says after its rate.
const std::string first_settings =
    R"(, "cycle": "1 bar", "phase_degrees": 0, "shape": 0, "steps": 0, "jitter": 0, "smooth": 0)";
// And what it says before its waveform.
const std::string first_modulator = R"("name": "Project LFO 1", "row": 0, "level": 1, "bias": 0, )";

} // namespace

TEST_CASE("A track holds sine LFOs, a cycle a bar until set", "[engine][LFO-1][LFO-2][LFO-3]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    CHECK(project.track(track).modulators.empty());

    const ModulatorId first = project.add_lfo(track);
    const ModulatorId second = project.add_lfo(track);
    CHECK(first != second);
    REQUIRE(project.track(track).modulators.size() == 2);
    const Modulator& modulator = project.track(track).modulators[0];
    CHECK(modulator.id == first);
    CHECK(modulator.name == "LFO 1");
    CHECK(project.track(track).modulators[1].name == "LFO 2");
    const Lfo& lfo = project.lfo(first);
    CHECK(lfo.waveform == LfoWaveform::sine);
    CHECK(lfo.synced);
    CHECK(lfo.cycle == LfoCycle{.bars = 1});
    CHECK(lfo.phase_degrees == 0.0);
    CHECK(project.modulator_track(first) == track);

    project.set_lfo_rate(first, 4.5);
    CHECK(project.lfo(first).rate_hz == 4.5);
    CHECK_FALSE(project.lfo(first).synced);
    CHECK_THROWS_AS(project.set_lfo_rate(first, 400.5), std::invalid_argument);
    CHECK_THROWS_AS(project.set_lfo_rate(first, 0.0), std::invalid_argument);
    CHECK_THROWS_AS(project.set_lfo_rate(first, not_a_number), std::invalid_argument);
    CHECK_THROWS_AS(project.set_lfo_rate(ModulatorId{999}, 1.0), std::out_of_range);
    CHECK(project.lfo(first).rate_hz == 4.5);

    project.remove_modulator(second);
    CHECK(project.track(track).modulators.size() == 1);
    CHECK_THROWS_AS(project.remove_modulator(second), std::out_of_range);
    CHECK_THROWS_AS(project.add_lfo(TrackId{999}), std::out_of_range);
}

TEST_CASE("An LFO's settings are set together or not at all",
          "[engine][LFO-2][LFO-4]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId own = project.add_lfo(track);
    const ModulatorId projects = project.add_lfo();

    Lfo lfo = project.lfo(own);
    lfo.waveform = LfoWaveform::triangle;
    lfo.shape = -0.5;
    lfo.steps = 8;
    project.set_lfo(own, lfo);
    CHECK(project.lfo(own) == lfo);
    CHECK(project.lfo(projects) == Lfo{.synced = true});

    Lfo wrong = lfo;
    wrong.rate_hz = 2.0;
    wrong.steps = 25;
    CHECK_THROWS_AS(project.set_lfo(own, wrong), std::invalid_argument);
    CHECK(project.lfo(own) == lfo);
    wrong = lfo;
    wrong.cycle = {.bars = 3}; // not one of those there are
    CHECK_THROWS_AS(project.set_lfo(own, wrong), std::invalid_argument);
    wrong = lfo;
    wrong.phase_degrees = 361.0;
    CHECK_THROWS_AS(project.set_lfo(own, wrong), std::invalid_argument);
    CHECK_THROWS_AS(project.set_lfo(ModulatorId{999}, lfo), std::out_of_range);

    Modulator modulator = project.modulator(own);
    modulator.level = 1.5;
    CHECK_THROWS_AS(project.set_modulator(modulator), std::invalid_argument);
    modulator.level = 0.5;
    modulator.bias = -1.5;
    CHECK_THROWS_AS(project.set_modulator(modulator), std::invalid_argument);
    modulator.bias = -0.5;
    modulator.name.clear();
    CHECK_THROWS_AS(project.set_modulator(modulator), std::invalid_argument);
    CHECK(project.modulator(own).level == 1.0);
}

TEST_CASE("An LFO's settings are saved and opened",
          "[engine][LFO-2][LFO-4][LFO-5][LFO-6][LFO-9][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    ModulatorId third{};
    for (const auto& [waveform, word] : lfo_waveform_words) {
        const ModulatorId id = project.add_lfo();
        third = project.modulators().size() == 3 ? id : third;
        project.set_lfo(id, {.waveform = waveform,
                         .rate_hz = 250.0,
                         .times_ten = true,
                         .synced = true,
                         .cycle = {.bars = 0, .note = 8, .feel = NoteFeel::dotted},
                         .phase_degrees = 90.0,
                         .shape = 0.25,
                         .steps = 5,
                         .jitter = 0.125,
                         .smooth = 0.75,
                         .hold = true});
        Modulator modulator = project.modulator(id);
        modulator.level = 0.5;
        modulator.bias = -0.5;
        project.set_modulator(modulator);
    }
    const std::string document = project_document(project);
    CHECK_THAT(document,
               ContainsSubstring(R"({"id": )" + number(third) + R"(, "kind": "lfo", "tag": 3, "name": "Project LFO 3", "row": 0, )"
                                 R"("level": 0.5, "bias": -0.5, )"
                                 R"("waveform": "ramp_up", "rate_hz": 250, )"
                                 R"("synced": true, "cycle": "1/8 dotted", )"
                                 R"("phase_degrees": 90, )"
                                 R"("shape": 0.25, "steps": 5, "jitter": 0.125, "smooth": 0.75, )"
                                 R"("hold": true, "times_ten": true})"));
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.modulators() == project.modulators());
}

TEST_CASE("Every cycle a synced LFO can have is saved and opened", "[engine][LFO-3][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    for (const auto& [cycle, word] : lfo_cycle_words) {
        const ModulatorId id = project.add_lfo();
        project.set_lfo(id, {.synced = true, .cycle = cycle});
    }
    const Project opened = read_project_document(project_document(project), folder.path());
    CHECK(opened.modulators() == project.modulators());
}

TEST_CASE("An LFO saved with no more than its rate opens as a free one at it",
          "[engine][LFO-3][LFO-4][LFO-5][LFO-6][LFO-7][LFO-9][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const ModulatorId lfo = project.add_lfo();
    project.set_lfo_rate(lfo, 100.0);
    std::string document = project_document(project);
    const auto at = document.find(first_settings);
    REQUIRE(at != std::string::npos);
    document.erase(at, first_settings.size());
    const auto before = document.find(first_modulator);
    REQUIRE(before != std::string::npos);
    document.erase(before, first_modulator.size());
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.lfo(lfo) == Lfo{.rate_hz = 100.0});
    // A file from before Modulators had names: each is named by its place.
    CHECK(opened.modulator(lfo) == project.modulator(lfo));
}

TEST_CASE("An LFO maps to its track's volume with Offset Amounts, as many as wanted",
          "[engine][MOD-2][MOD-9][MOD-10]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);

    const AmountId a = project.add_offset(lfo, TrackVolumeDestination{track}, 0.25);
    const AmountId b = project.add_offset(lfo, TrackVolumeDestination{track}, -0.5);
    CHECK(a != b);
    REQUIRE(mappings_of(project).size() == 2);
    CHECK(mappings_of(project)[0].id == a);
    CHECK(mappings_of(project)[0].source == ModulationSource{lfo});
    CHECK(volume_track(mappings_of(project)[0]) == track);
    CHECK(mappings_of(project)[0].mode == ModulationMode::offset);
    CHECK(mappings_of(project)[0].strength == 0.25);
    CHECK(mappings_of(project)[1].strength == -0.5);

    project.set_amount_strength(b, 1.0);
    CHECK(mappings_of(project)[1].strength == 1.0);

    // A strength is a fraction of the range, -100 % to +100 % (MOD-2).
    CHECK_THROWS_AS(project.set_amount_strength(b, 1.5), std::invalid_argument);
    CHECK_THROWS_AS(project.set_amount_strength(b, not_a_number), std::invalid_argument);
    CHECK_THROWS_AS(project.add_offset(lfo, TrackVolumeDestination{track}, -1.01),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.add_offset(ModulatorId{999}, TrackVolumeDestination{track}, 0.1),
                    std::out_of_range);
    CHECK_THROWS_AS(project.add_offset(lfo, TrackVolumeDestination{TrackId{999}}, 0.1),
                    std::out_of_range);
    CHECK_THROWS_AS(project.set_amount_strength(AmountId{999}, 0.1), std::out_of_range);
    CHECK(mappings_of(project).size() == 2);

    project.remove_amount(a);
    REQUIRE(mappings_of(project).size() == 1);
    CHECK(mappings_of(project)[0].id == b);
    CHECK_THROWS_AS(project.remove_amount(a), std::out_of_range);
}

TEST_CASE("An Amount is taken to another Destination with its settings", "[engine][UI-96][MOD-5]")
{
    Project project{std::filesystem::temp_directory_path(), 1};
    const TrackId track = project.add_audio_track("Audio");
    const ModulatorId lfo = project.add_lfo(track);
    const AmountId moved = project.add_offset(lfo, TrackVolumeDestination{track}, -0.4);
    const AmountId later = project.add_offset(lfo, TrackVolumeDestination{track}, 0.1);
    project.set_amount_curve(moved, 0.5);
    project.set_amount_unipolar(moved, true);
    project.move_amount(moved, TrackPanDestination{track}, 0.0, 0.0);
    ModulationAmount expected = mappings_of(project)[0];
    CHECK(expected.id == moved);
    CHECK(expected.destination == ModulationDestination{TrackPanDestination{track}});
    CHECK(expected.strength == -0.4);
    CHECK(expected.curve == 0.5);
    CHECK(expected.unipolar);

    // A Range has other ends there, and there is at most one.
    project.set_amount_range(later, -20.0, -6.0);
    project.move_amount(later, TrackPanDestination{track}, -0.5, 0.5);
    CHECK(mappings_of(project)[1].minimum == -0.5);
    CHECK(mappings_of(project)[1].maximum == 0.5);
    project.set_amount_range(project.add_offset(lfo, TrackMuteDestination{track}, 0.1), 0.0, 1.0);
    const std::vector<ModulationAmount> before = project.amounts();
    CHECK_THROWS_AS(project.move_amount(later, TrackMuteDestination{track}, 0.0, 1.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.move_amount(moved, TrackPanDestination{TrackId{999}}, 0.0, 0.0),
                    std::out_of_range);
    CHECK(project.amounts() == before);
}

TEST_CASE("An LFO maps to the level of a CV level device on its track",
          "[engine][MOD-10][CV-20][CV-4]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const TrackId other = project.add_audio_track("Bass");
    const ModulatorId lfo = project.add_lfo(track);
    const DeviceId level = project.add_device(track, CvLevelDevice{.output = "Mod"});
    const DeviceId clock = project.add_device(track, ClockDevice{});
    const DeviceId elsewhere = project.add_device(other, CvLevelDevice{.output = "Mod"});

    (void)project.add_offset(lfo, CvLevelDestination{level}, 0.5);
    REQUIRE(mappings_of(project).size() == 1);
    CHECK(mappings_of(project)[0].destination == ModulationDestination{CvLevelDestination{level}});
    CHECK(project.has(CvLevelDestination{level}));
    CHECK(project.has(CvLevelDestination{elsewhere}));

    // Only a CV level device has a level.
    CHECK_THROWS_AS(project.add_offset(lfo, CvLevelDestination{clock}, 0.5), std::out_of_range);
    CHECK_THROWS_AS(project.add_offset(lfo, CvLevelDestination{DeviceId{999}}, 0.5),
                    std::out_of_range);
    CHECK(mappings_of(project).size() == 1);
}

TEST_CASE("Removing a CV level device removes the Amounts that reach it, and undo brings them back",
          "[engine][MOD-12][PRJ-30][CV-20]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);
    const DeviceId first = project.add_device(track, CvLevelDevice{.output = "Mod"});
    const DeviceId second = project.add_device(track, CvLevelDevice{.output = "Pitch"});
    (void)project.add_offset(lfo, CvLevelDestination{first}, 0.5);
    const AmountId stays = project.add_offset(lfo, CvLevelDestination{second}, 0.25);
    const ProjectSnapshot before = project.snapshot();

    project.remove_device(track, first);
    REQUIRE(mappings_of(project).size() == 1);
    CHECK(mappings_of(project)[0].id == stays);

    project.restore(before);
    CHECK(mappings_of(project).size() == 2);
    CHECK(project.snapshot() == before);

    project.remove_track(track);
    CHECK(mappings_of(project).empty());
}

TEST_CASE("Removing an LFO or its track removes its Amounts", "[engine][MOD-12][LFO-1]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const TrackId kept = project.add_audio_track("Bass");
    const ModulatorId lfo = project.add_lfo(track);
    const ModulatorId other = project.add_lfo(kept);
    (void)project.add_offset(lfo, TrackVolumeDestination{track}, 0.25);
    const AmountId stays = project.add_offset(other, TrackVolumeDestination{kept}, 0.5);

    project.remove_modulator(lfo);
    REQUIRE(mappings_of(project).size() == 1);
    CHECK(mappings_of(project)[0].id == stays);

    const ModulatorId again = project.add_lfo(track);
    (void)project.add_offset(again, TrackVolumeDestination{track}, 0.25);
    project.remove_track(track);
    REQUIRE(mappings_of(project).size() == 1);
    CHECK(mappings_of(project)[0].id == stays);
    CHECK_THROWS_AS(project.modulator_track(again), std::out_of_range);
}

TEST_CASE("A duplicated track has its own LFOs and Amounts", "[engine][LFO-1][GRID-6]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);
    project.set_lfo_rate(lfo, 3.0);
    (void)project.add_offset(lfo, TrackVolumeDestination{track}, 0.25);

    const TrackId copy = project.duplicate_track(track);
    REQUIRE(project.track(copy).modulators.size() == 1);
    const Modulator& copied = project.track(copy).modulators[0];
    CHECK(copied.id != lfo);
    CHECK(copied.name == "LFO 2"); // after its tag
    CHECK(copied.lfo()->rate_hz == 3.0);
    REQUIRE(mappings_of(project).size() == 2);
    const ModulationAmount amount = mappings_of(project)[1];
    CHECK(amount.id != mappings_of(project)[0].id);
    CHECK(amount.source == ModulationSource{copied.id});
    CHECK(volume_track(amount) == copy);
    CHECK(amount.strength == 0.25);
}

TEST_CASE("A duplicated track's LFO drives the copy's own CV level device",
          "[engine][LFO-1][GRID-6][CV-20]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);
    (void)project.add_device(track, CvLevelDevice{.output = "Mod"});
    const DeviceId level = project.add_device(track, CvLevelDevice{.output = "Pitch"});
    (void)project.add_offset(lfo, CvLevelDestination{level}, 0.5);

    const TrackId copy = project.duplicate_track(track);
    const DeviceId copied = project.track(copy).devices_of<CvLevelDevice>().at(1)->id;
    CHECK(copied != level);
    REQUIRE(mappings_of(project).size() == 2);
    CHECK(mappings_of(project)[0].destination == ModulationDestination{CvLevelDestination{level}});
    CHECK(mappings_of(project)[1].destination == ModulationDestination{CvLevelDestination{copied}});
}

TEST_CASE("The Project holds LFOs of its own", "[engine][LFO-1][MOD-11]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    CHECK(project.modulators().empty());

    const ModulatorId lfo = project.add_lfo();
    const ModulatorId second = project.add_lfo();
    const ModulatorId tracks = project.add_lfo(track);
    REQUIRE(project.modulators().size() == 2);
    CHECK(project.modulators()[0].id == lfo);
    CHECK(project.modulators()[1].id == second);
    CHECK(project.modulator_track(lfo) == std::nullopt);
    CHECK(project.modulator_track(tracks) == track);

    project.set_lfo_rate(lfo, 3.0);
    CHECK(project.lfo(lfo).rate_hz == 3.0);
    CHECK(project.lfo(second).rate_hz == 1.0);

    // It drives any track, and outlives them all.
    (void)project.add_offset(lfo, TrackVolumeDestination{track}, 0.25);
    const AmountId kept = project.add_offset(second, TrackVolumeDestination{track}, 0.5);
    project.remove_modulator(lfo);
    REQUIRE(project.modulators().size() == 1);
    REQUIRE(mappings_of(project).size() == 1);
    CHECK(mappings_of(project)[0].id == kept);
    CHECK_THROWS_AS(project.remove_modulator(lfo), std::out_of_range);
    project.remove_track(track);
    CHECK(mappings_of(project).empty());
    CHECK(project.modulators().size() == 1);
}

TEST_CASE("An LFO on one track drives Destinations on another", "[engine][MOD-11][MOD-12]")
{
    Project project("modulation-test", 1);
    const TrackId from = project.add_audio_track("Drums");
    const TrackId to = project.add_audio_track("Bass");
    const DeviceId level = project.add_device(to, CvLevelDevice{.output = "Mod"});
    const ModulatorId lfo = project.add_lfo(from);
    (void)project.add_offset(lfo, TrackVolumeDestination{to}, 0.25);
    (void)project.add_offset(lfo, CvLevelDestination{level}, 0.5);
    const AmountId own = project.add_offset(lfo, TrackVolumeDestination{from}, 0.75);
    const ProjectSnapshot mapped = project.snapshot();

    // Removing the Source's track or the Destinations' takes the Amounts
    // between them away, and undo brings them back as they were.
    project.remove_track(from);
    CHECK(mappings_of(project).empty());
    project.restore(mapped);
    CHECK(mappings_of(project).size() == 3);
    CHECK(project.snapshot() == mapped);

    project.remove_track(to);
    REQUIRE(mappings_of(project).size() == 1);
    CHECK(mappings_of(project)[0].id == own);
    project.restore(mapped);
    CHECK(project.snapshot() == mapped);

    project.remove_device(to, level);
    CHECK(mappings_of(project).size() == 2);
    project.restore(mapped);
    CHECK(project.snapshot() == mapped);
}

TEST_CASE("A duplicated track is modulated as the original is, and the others stay as they were",
          "[engine][MOD-11][GRID-6]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const TrackId other = project.add_audio_track("Bass");
    const ModulatorId own = project.add_lfo(track);
    const ModulatorId others = project.add_lfo(other);
    const ModulatorId projects = project.add_lfo();
    (void)project.add_offset(own, TrackVolumeDestination{track}, 0.1);
    (void)project.add_offset(others, TrackVolumeDestination{track}, 0.2);
    (void)project.add_offset(projects, TrackVolumeDestination{track}, 0.3);
    (void)project.add_offset(own, TrackVolumeDestination{other}, 0.4);

    const TrackId copy = project.duplicate_track(track);
    const ModulatorId copied = project.track(copy).modulators.at(0).id;
    REQUIRE(mappings_of(project).size() == 7);
    const std::vector<ModulatorId> sources{copied, others, projects};
    for (std::size_t n = 0; n < sources.size(); ++n) {
        INFO("copied Amount " << n);
        const ModulationAmount amount = mappings_of(project)[4 + n];
        CHECK(amount.source == ModulationSource{sources[n]});
        CHECK(volume_track(amount) == copy);
        CHECK(amount.strength == mappings_of(project)[n].strength);
    }
    // One Amount reaches the other track, as before.
    CHECK(std::ranges::count_if(mappings_of(project), [other](const ModulationAmount& amount) {
              return volume_track(amount) == other;
          }) == 1);
}

TEST_CASE("The Project's LFOs can be undone, saved and opened", "[engine][PRJ-30][PRJ-3][LFO-1]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Drums");
    const ProjectSnapshot empty = project.snapshot();
    const ModulatorId lfo = project.add_lfo();
    project.set_lfo_rate(lfo, 2.5);
    const ProjectSnapshot with_lfo = project.snapshot(&empty);
    CHECK_FALSE(with_lfo == empty);
    CHECK(with_lfo.bytes_beyond(empty) > empty.bytes_beyond(empty));
    (void)project.add_offset(lfo, TrackVolumeDestination{track}, 0.25);
    const ProjectSnapshot mapped = project.snapshot(&with_lfo);

    project.remove_modulator(lfo);
    CHECK(project.modulators().empty());
    CHECK(mappings_of(project).empty());
    project.restore(mapped);
    CHECK(project.snapshot() == mapped);

    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"(
  "modulators": [
    {"id": 2, "kind": "lfo", "tag": 1, )" + first_modulator + R"("waveform": "sine", "rate_hz": 2.5)"
                                          + first_settings + R"(}
  ],)"));
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.modulators() == project.modulators());
    CHECK(opened.amounts() == project.amounts());
    CHECK(project_document(opened) == document);

    project.restore(empty);
    CHECK(project.modulators().empty());
    CHECK(project_document(project).find("modulators") == std::string::npos);
}

TEST_CASE("An Amount between two tracks is saved and opened", "[engine][MOD-11][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId from = project.add_audio_track("Drums");
    const TrackId to = project.add_audio_track("Bass");
    // Both ways: one Source's track comes after the Destination's.
    (void)project.add_offset(project.add_lfo(from), TrackVolumeDestination{to}, 0.25);
    (void)project.add_offset(project.add_lfo(to), TrackVolumeDestination{from}, 0.5);
    const std::string document = project_document(project);
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.amounts() == project.amounts());
    CHECK(project_document(opened) == document);
}

TEST_CASE("An Amount becomes a Range mapping and an Offset again", "[engine][MOD-3][MOD-10]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const DeviceId level = project.add_device(track, CvLevelDevice{.output = "Mod"});
    const ModulatorId lfo = project.add_lfo(track);
    const ModulationDestination volume = TrackVolumeDestination{track};
    const AmountId amount = project.add_offset(lfo, volume, 0.5);
    CHECK(project.amounts_to(volume).offsets);
    CHECK_FALSE(project.amounts_to(volume).range);
    const ModulationAmount as_offset = mappings_of(project)[0];

    // In dB, and up to +6; the minimum may be above the maximum.
    project.set_amount_range(amount, 9.0, -std::numeric_limits<double>::infinity());
    CHECK(mappings_of(project)[0].id == amount);
    CHECK(mappings_of(project)[0].mode == ModulationMode::range);
    CHECK(mappings_of(project)[0].minimum == MixerStrip::max_volume_db);
    CHECK(mappings_of(project)[0].maximum == -std::numeric_limits<double>::infinity());
    CHECK(project.amounts_to(volume).range);
    CHECK_FALSE(project.amounts_to(volume).offsets);
    project.set_amount_range(amount, -12.0, -3.0); // its own ends can be moved
    CHECK(mappings_of(project)[0].maximum == -3.0);
    CHECK_THROWS_AS(project.set_amount_range(amount, not_a_number, 0.0), std::invalid_argument);

    project.set_amount_strength(amount, 0.5);
    CHECK(mappings_of(project)[0] == as_offset); // nothing of the Range mapping is left

    const AmountId volts = project.add_offset(lfo, CvLevelDestination{level}, 0.5);
    project.set_amount_range(volts, -20.0, 20.0);
    CHECK(mappings_of(project)[1].minimum == -20.0);
    CHECK_THROWS_AS(
        project.set_amount_range(volts, 0.0, std::numeric_limits<double>::infinity()),
        std::invalid_argument);
    CHECK_THROWS_AS(project.set_amount_range(AmountId{99}, 0.0, 1.0), std::out_of_range);
}

TEST_CASE("A Destination takes one Range mapping, and a second is refused", "[engine][MOD-5]")
{
    Project project("modulation-test", 1);
    const TrackId drums = project.add_audio_track("Drums");
    const TrackId bass = project.add_audio_track("Bass");
    const ModulatorId lfo = project.add_lfo(drums);
    const ModulatorId other = project.add_lfo(bass);
    const AmountId first = project.add_offset(lfo, TrackVolumeDestination{drums}, 0.5);
    const AmountId second = project.add_offset(other, TrackVolumeDestination{drums}, 0.5);
    const AmountId elsewhere = project.add_offset(lfo, TrackVolumeDestination{bass}, 0.5);
    project.set_amount_range(first, -12.0, 0.0);

    const ProjectSnapshot before = project.snapshot();
    CHECK_THROWS_AS(project.set_amount_range(second, -6.0, 0.0), std::invalid_argument);
    CHECK(project.snapshot() == before);
    CHECK(project.amounts_to(TrackVolumeDestination{drums}).offsets);
    CHECK(project.amounts_to(TrackVolumeDestination{drums}).range);

    project.set_amount_range(elsewhere, -6.0, 0.0); // each Destination may have one
    const TrackId copy = project.duplicate_track(drums);
    CHECK(project.amounts_to(TrackVolumeDestination{copy}).range);

    project.remove_amount(first);
    project.set_amount_range(second, -6.0, 0.0);
    CHECK(project.amounts_to(TrackVolumeDestination{drums}).range);
}

TEST_CASE("Range mappings are saved and opened, in the Destination's units",
          "[engine][MOD-3][MOD-5][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);
    const DeviceId level = project.add_device(track, CvLevelDevice{.output = "Mod"});
    project.set_amount_range(project.add_offset(lfo, TrackVolumeDestination{track}, 0.5),
                             -std::numeric_limits<double>::infinity(), -6.0);
    project.set_amount_range(project.add_offset(lfo, CvLevelDestination{level}, 0.5), 2.5, -5.0);
    (void)project.add_offset(lfo, CvLevelDestination{level}, 0.5);
    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"("mode": "range", "minimum": "-inf", "maximum": -6})"));
    CHECK_THAT(document, ContainsSubstring(R"("mode": "range", "minimum": 2.5, "maximum": -5})"));

    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.amounts() == project.amounts());
    CHECK(project_document(opened) == document);

    const auto refused = [&](std::string_view from, std::string_view to) {
        std::string broken = document;
        const auto at = broken.find(from);
        REQUIRE(at != std::string::npos);
        broken.replace(at, from.size(), to);
        CHECK_THROWS_AS(read_project_document(broken, folder.path()), ProjectFileError);
    };
    refused(R"("maximum": -6)", R"("maximum": 7)");
    refused(R"("maximum": -6)", R"("strength": 1)");
    refused(R"("minimum": 2.5)", R"("minimum": "-inf")");
    // Two on one Destination.
    refused(R"("mode": "offset", "strength": 0.5)", R"("mode": "range", "minimum": 0, "maximum": 1)");
}

TEST_CASE("A track's pan and mute take Amounts, which are saved and opened",
          "[engine][MIX-6][MOD-3][MOD-12][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo();
    const AmountId pan = project.add_offset(lfo, TrackPanDestination{track}, 0.5);
    const AmountId mute = project.add_offset(lfo, TrackMuteDestination{track}, 1.0);
    CHECK(project.amounts_to(TrackPanDestination{track}).offsets);
    CHECK(project.amounts_to(TrackMuteDestination{track}).offsets);
    CHECK_FALSE(project.amounts_to(TrackVolumeDestination{track}).any());
    const TrackPanDestination nowhere{TrackId{99}};
    CHECK_THROWS_AS(project.add_offset(lfo, nowhere, 0.5), std::out_of_range);

    // A Range mapping's ends are within the control's own.
    for (const double beyond : {-1.5, 1.5, not_a_number}) {
        CHECK_THROWS_AS(project.set_amount_range(pan, beyond, 0.0), std::invalid_argument);
        CHECK_THROWS_AS(project.set_amount_range(mute, 0.0, beyond), std::invalid_argument);
    }
    CHECK_THROWS_AS(project.set_amount_range(mute, -0.5, 1.0), std::invalid_argument);
    project.set_amount_range(pan, -0.5, 1.0);
    project.set_amount_range(mute, 1.0, 0.0);

    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"("destination": {"kind": "track_pan", "track": 1})"));
    CHECK_THAT(document, ContainsSubstring(R"("destination": {"kind": "track_mute", "track": 1})"));
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.amounts() == project.amounts());
    CHECK(project_document(opened) == document);
    const auto refused = [&](std::string_view from, std::string_view to) {
        std::string broken = document;
        const auto at = broken.find(from);
        REQUIRE(at != std::string::npos);
        broken.replace(at, from.size(), to);
        CHECK_THROWS_AS(read_project_document(broken, folder.path()), ProjectFileError);
    };
    refused(R"("minimum": -0.5)", R"("minimum": -1.5)");
    refused(R"("minimum": 1, "maximum": 0)", R"("minimum": 1, "maximum": -0.5)");
    refused(R"("track_mute", "track": 1)", R"("track_mute", "track": 99)");

    // The copy of a track is moved as the track is, and both go with it.
    const TrackId copy = project.duplicate_track(track);
    CHECK(project.amounts_to(TrackPanDestination{copy}).range);
    CHECK(project.amounts_to(TrackMuteDestination{copy}).range);
    project.remove_track(track);
    REQUIRE(mappings_of(project).size() == 2);
    CHECK(mappings_of(project)[0].destination == ModulationDestination{TrackPanDestination{copy}});
    CHECK(mappings_of(project)[1].destination == ModulationDestination{TrackMuteDestination{copy}});
}

TEST_CASE("A mapping by octaves is for a pitch or a frequency, and is saved",
          "[engine][TOOL-45][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Drums");
    const DeviceId filter = project.add_device(track, EffectDevice::of(EffectKind::filter));
    const ModulatorId lfo = project.add_lfo(track);
    const EffectSettingDestination cutoff{filter, FilterSetting::frequency};
    const AmountId amount = project.add_offset(lfo, cutoff, 0.5);
    const AmountId other = project.add_offset(lfo, TrackVolumeDestination{track}, 0.5);
    CHECK_THROWS_AS(project.set_amount_octaves(other), std::invalid_argument);
    project.set_amount_octaves(amount);
    CHECK(mappings_of(project)[0].mode == ModulationMode::octaves);
    CHECK_FALSE(project.amounts_to(cutoff).range);

    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"("mode": "octaves"})"));
    CHECK(read_project_document(document, folder.path()).amounts() == project.amounts());
    std::string broken = document;
    broken.replace(broken.find("\"mode\": \"offset\""), 16, "\"mode\": \"octaves\"");
    CHECK_THROWS_AS(read_project_document(broken, folder.path()), ProjectFileError);

    // An LFO's rate is a frequency too, and what is copied stays as it is.
    const ModulatorId second = project.add_lfo(track);
    project.move_amount(amount, ModulatorSettingDestination{second, LfoSetting::rate}, 0.0, 0.0);
    CHECK(mappings_of(project)[0].mode == ModulationMode::octaves);
    (void)project.duplicate_track(track);
    CHECK(std::ranges::count(project.amounts(), ModulationMode::octaves, &ModulationAmount::mode)
          == 2);
    // On what is neither it is an Offset.
    project.move_amount(amount, TrackPanDestination{track}, 0.0, 0.0);
    CHECK(mappings_of(project)[0].mode == ModulationMode::offset);
}

TEST_CASE("The Project keeps its limit of CV", "[engine][TOOL-42][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    CHECK(project.cv_limit() == 10.0);
    CHECK_THAT(project_document(project), !ContainsSubstring("cv_limit"));
    const ProjectSnapshot before = project.snapshot();
    project.set_cv_limit(100.0);
    CHECK_FALSE(project.snapshot(&before) == before);
    project.set_cv_limit(5.0);
    CHECK_THROWS_AS(project.set_cv_limit(4.9), std::invalid_argument);
    CHECK_THROWS_AS(project.set_cv_limit(100.1), std::invalid_argument);
    CHECK_THROWS_AS(project.set_cv_limit(not_a_number), std::invalid_argument);
    std::string document = project_document(project);
    CHECK(read_project_document(document, folder.path()).cv_limit() == 5.0);
    document.replace(document.find("\"cv_limit\": 5"), 13, "\"cv_limit\": 3");
    CHECK_THROWS_AS(read_project_document(document, folder.path()), ProjectFileError);
    project.restore(before);
    CHECK(project.cv_limit() == 10.0);
}

TEST_CASE("Modules stand in rows, which are kept, and a new one comes last in the last",
          "[engine][TOOL-68][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = GENERATE(true, false) ? project.add_midi_track("Pad") : main_track;
    const ModulatorId a = project.add_lfo(track);
    const ModulatorId b = project.add_random(track);
    const ModulatorId c = project.add_lfo(track);
    CHECK(project.modulator(c).row == 0);
    const std::vector<std::vector<ModulatorId>> wanted{{c, a}, {b}};
    project.arrange_modulators(track, wanted);
    const auto check = [&](const Project& in) {
        const std::vector<Modulator>& all =
            track == main_track ? in.main().modulators : in.track(track).modulators;
        REQUIRE(all.size() == 3);
        CHECK(all[0].id == c);
        CHECK(all[1].id == a);
        CHECK(all[2].id == b);
        CHECK(all[0].row == 0);
        CHECK(all[1].row == 0);
        CHECK(all[2].row == 1);
    };
    check(project);
    check(read_project_document(project_document(project), folder.path()));

    CHECK(project.modulator(project.add_lfo(track)).row == 1);
    CHECK(project.modulator(project.paste_modulator(project, a, track)).row == 1);
    const ModulatorId copy = project.duplicate_modulator(a, true); // beside it
    CHECK(project.modulator(copy).row == 0);
    // With another owner it is one of others.
    project.move_modulator(b, {});
    CHECK(project.modulator(b).row == 0);

    // Each of them, and once.
    CHECK_THROWS_AS(project.arrange_modulators(track, wanted), std::invalid_argument);
    const std::vector<std::vector<ModulatorId>> twice{{b, b}};
    CHECK_THROWS_AS(project.arrange_modulators({}, twice), std::invalid_argument);
    CHECK_THROWS_AS(project.arrange_modulators({}, {}), std::invalid_argument);
}

TEST_CASE("An Amount's curve and unipolar switch are kept, saved and opened",
          "[engine][MOD-4][MOD-16][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);
    const AmountId amount = project.add_offset(lfo, TrackVolumeDestination{track}, 0.5);
    CHECK(mappings_of(project)[0].curve == 0.0);
    CHECK_FALSE(mappings_of(project)[0].unipolar);
    // Left out of the file while they are as an Amount starts.
    CHECK_THAT(project_document(project), !ContainsSubstring("curve"));
    CHECK_THAT(project_document(project), !ContainsSubstring("unipolar"));

    const ProjectSnapshot before = project.snapshot();
    project.set_amount_curve(amount, -0.25);
    const ProjectSnapshot curved = project.snapshot(&before);
    CHECK_FALSE(curved == before);
    project.set_amount_unipolar(amount, true);
    CHECK_FALSE(project.snapshot(&curved) == curved);
    CHECK_THROWS_AS(project.set_amount_curve(amount, 1.1), std::invalid_argument);
    CHECK_THROWS_AS(project.set_amount_curve(amount, not_a_number), std::invalid_argument);
    CHECK_THROWS_AS(project.set_amount_curve(AmountId{99}, 0.0), std::out_of_range);
    CHECK_THROWS_AS(project.set_amount_unipolar(AmountId{99}, true), std::out_of_range);

    // Either mode has them.
    project.set_amount_range(amount, -12.0, 0.0);
    CHECK(mappings_of(project)[0].curve == -0.25);
    CHECK(mappings_of(project)[0].unipolar);
    CHECK(read_project_document(project_document(project), folder.path()).amounts()
          == project.amounts());
    project.set_amount_strength(amount, 0.5);
    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(
                             R"("curve": -0.25, "unipolar": true, "mode": "offset")"));
    CHECK(read_project_document(document, folder.path()).amounts() == project.amounts());

    std::string broken = document;
    broken.replace(broken.find("-0.25"), 5, "-1.25");
    CHECK_THROWS_AS(read_project_document(broken, folder.path()), ProjectFileError);
}

TEST_CASE("An LFO maps to the strength of an Amount", "[engine][MOD-7][MOD-3][MOD-5]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);
    const ModulatorId other = project.add_lfo();
    const AmountId moved = project.add_offset(lfo, TrackVolumeDestination{track}, 0.25);
    const AmountDestination strength{moved};
    CHECK(project.has(strength));
    CHECK_FALSE(project.has(AmountDestination{AmountId{999}}));
    CHECK_FALSE(project.amounts_to(strength).any());

    const AmountId moving = project.add_offset(other, strength, 0.5);
    CHECK(project.amounts_to(strength).offsets);
    CHECK_THROWS_AS(project.add_offset(other, AmountDestination{AmountId{999}}, 0.5),
                    std::out_of_range);

    // In its own units, a strength from -1 to +1.
    project.set_amount_range(moving, -0.5, 1.0);
    CHECK(project.amounts_to(strength).range);
    CHECK(mappings_of(project)[1].minimum == -0.5);
    CHECK_THROWS_AS(project.set_amount_range(moving, -1.5, 1.0), std::invalid_argument);
    CHECK_THROWS_AS(project.set_amount_range(moving, 0.0, not_a_number), std::invalid_argument);
    CHECK(mappings_of(project)[1].maximum == 1.0);
}

TEST_CASE("Removing an Amount removes those that move it, and undo brings them back",
          "[engine][MOD-12][MOD-7][PRJ-30]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const TrackId other = project.add_audio_track("Bass");
    const ModulatorId lfo = project.add_lfo(track);
    const ModulatorId projects = project.add_lfo();
    const AmountId first = project.add_offset(lfo, TrackVolumeDestination{other}, 0.1);
    const AmountId second = project.add_offset(projects, AmountDestination{first}, 0.2);
    (void)project.add_offset(projects, AmountDestination{second}, 0.3);
    const AmountId apart = project.add_offset(projects, TrackVolumeDestination{track}, 0.4);
    const ProjectSnapshot mapped = project.snapshot();
    const auto only_apart_is_left = [&] {
        REQUIRE(mappings_of(project).size() == 1);
        CHECK(mappings_of(project)[0].id == apart);
        project.restore(mapped);
        CHECK(mappings_of(project).size() == 4);
        CHECK(project.snapshot() == mapped);
    };
    project.remove_amount(first);
    only_apart_is_left();
    project.remove_modulator(lfo); // the first one's Source
    only_apart_is_left();
    project.remove_track(other); // and its Destination
    only_apart_is_left();
    project.remove_amount(second);
    CHECK(mappings_of(project).size() == 2);
}

TEST_CASE("A duplicated track's Amounts are modulated as the original's are",
          "[engine][MOD-7][MOD-11][GRID-6]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const TrackId other = project.add_audio_track("Bass");
    const ModulatorId own = project.add_lfo(track);
    const ModulatorId projects = project.add_lfo();
    const AmountId on_track = project.add_offset(projects, TrackVolumeDestination{track}, 0.1);
    const AmountId on_other = project.add_offset(projects, TrackVolumeDestination{other}, 0.2);
    const AmountId moving = project.add_offset(own, AmountDestination{on_track}, 0.3);
    (void)project.add_offset(projects, AmountDestination{moving}, 0.4);
    (void)project.add_offset(own, AmountDestination{on_other}, 0.5); // not the copy's business

    const TrackId copy = project.duplicate_track(track);
    const ModulatorId copied = project.track(copy).modulators.at(0).id;
    const std::vector<ModulationAmount> amounts = mappings_of(project);
    REQUIRE(amounts.size() == 8);
    CHECK(volume_track(amounts[5]) == copy);
    CHECK(amounts[5].source == ModulationSource{projects});
    CHECK(amounts[6].destination == ModulationDestination{AmountDestination{amounts[5].id}});
    CHECK(amounts[6].source == ModulationSource{copied});
    CHECK(amounts[7].destination == ModulationDestination{AmountDestination{amounts[6].id}});
    CHECK(amounts[7].source == ModulationSource{projects});
    CHECK(amounts[7].strength == 0.4);
}

TEST_CASE("An Amount on another's strength is saved and opened, in either order",
          "[engine][MOD-7][PRJ-3][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);
    const AmountId first = project.add_offset(lfo, TrackVolumeDestination{track}, 0.25);
    const AmountId second = project.add_offset(lfo, AmountDestination{first}, 0.5);
    project.set_amount_range(project.add_offset(lfo, AmountDestination{first}, 0.5), -0.5, 1.0);
    const std::string document = project_document(project);
    const std::string destination =
        R"("destination": {"kind": "amount", "amount": )" + number(first) + "}";
    CHECK_THAT(document, ContainsSubstring(destination));
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.amounts() == project.amounts());
    CHECK(project_document(opened) == document);

    const auto changed = [&](std::string_view from, std::string_view to) {
        std::string text = document;
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        return text;
    };
    // The first Amount moving one that comes after it: the document is opened.
    const Project forward = read_project_document(
        changed(R"("destination": {"kind": "track_volume", "track": 1})",
                R"("destination": {"kind": "amount", "amount": )" + number(second) + "}"),
        folder.path());
    CHECK(mappings_of(forward)[0].destination
          == ModulationDestination{AmountDestination{second}});

    const auto refused = [&](std::string_view from, std::string_view to) {
        CHECK_THROWS_AS(read_project_document(changed(from, to), folder.path()), ProjectFileError);
    };
    refused(destination, R"("destination": {"kind": "amount", "amount": 99})");
    refused(destination, R"("destination": {"kind": "amount", "amount": )" + number(lfo) + "}");
    refused(destination, R"("destination": {"kind": "amount", "track": 1})");
    refused(R"("maximum": 1)", R"("maximum": 1.5)");
}

TEST_CASE("Every modulation edit can be undone", "[engine][PRJ-30][MOD-10]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const ProjectSnapshot empty = project.snapshot();

    const ModulatorId lfo = project.add_lfo(track);
    const ProjectSnapshot with_lfo = project.snapshot(&empty);
    CHECK_FALSE(with_lfo == empty);

    const AmountId amount = project.add_offset(lfo, TrackVolumeDestination{track}, 0.25);
    const ProjectSnapshot mapped = project.snapshot(&with_lfo);
    CHECK_FALSE(mapped == with_lfo);
    CHECK(mapped.bytes_beyond(with_lfo) > 0);

    project.set_amount_strength(amount, 0.75);
    const ProjectSnapshot stronger = project.snapshot(&mapped);
    CHECK_FALSE(stronger == mapped);

    project.set_amount_range(amount, -12.0, 0.0);
    CHECK_FALSE(project.snapshot(&stronger) == stronger);

    project.restore(mapped);
    REQUIRE(mappings_of(project).size() == 1);
    CHECK(mappings_of(project)[0].strength == 0.25);
    CHECK(project.snapshot() == mapped);

    project.restore(with_lfo);
    CHECK(mappings_of(project).empty());
    CHECK(project.track(track).modulators.size() == 1);

    project.restore(empty);
    CHECK(project.track(track).modulators.empty());

    project.restore(stronger);
    CHECK(mappings_of(project)[0].strength == 0.75);
}

TEST_CASE("LFOs and their Amounts are saved and opened, one to a line",
          "[engine][LFO-1][MOD-10][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);
    project.set_lfo_rate(lfo, 2.5);
    (void)project.add_offset(lfo, TrackVolumeDestination{track}, 0.25);
    (void)project.add_offset(lfo, TrackVolumeDestination{track}, -0.125);
    const std::string document = project_document(project);

    CHECK_THAT(document, ContainsSubstring(R"(      "modulators": [
        {"id": 2, "kind": "lfo", "tag": 1, "name": "LFO 1", "row": 0, "level": 1, "bias": 0, "waveform": "sine", "rate_hz": 2.5)"
                                               + first_settings + R"(}
      ],)"));
    CHECK_THAT(document,
               ContainsSubstring(R"(  "modulation": [
    {"id": 3, "source": {"kind": "transport"}, "destination": {"kind": "modulator_setting", "modulator": 2, "setting": "gate"}, "mode": "offset", "strength": 1},
    {"id": 4, "source": {"module": 2, "output": 0}, "destination": {"kind": "track_volume", "track": 1}, "mode": "offset", "strength": 0.25},
    {"id": 5, "source": {"module": 2, "output": 0}, "destination": {"kind": "track_volume", "track": 1}, "mode": "offset", "strength": -0.125}
  ]
})"));

    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.track(track).modulators == project.track(track).modulators);
    CHECK(opened.amounts() == project.amounts());
    CHECK(project_document(opened) == document);
}

TEST_CASE("An Amount on a CV level is saved and opened by its device",
          "[engine][CV-20][MOD-10][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);
    const DeviceId level = project.add_device(track, CvLevelDevice{.output = "Mod"});
    const DeviceId clock = project.add_device(track, ClockDevice{});
    (void)project.add_offset(lfo, CvLevelDestination{level}, 0.5);
    const std::string document = project_document(project);
    const std::string destination =
        R"("destination": {"kind": "cv_level", "device": )" + number(level) + "}";
    CHECK_THAT(document, ContainsSubstring(destination));

    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.amounts() == project.amounts());
    CHECK(project_document(opened) == document);

    // A device that is not there, and one that has no level.
    for (const std::string& device : {std::string("99"), number(clock)}) {
        std::string broken = document;
        broken.replace(broken.find(destination), destination.size(),
                       R"("destination": {"kind": "cv_level", "device": )" + device
                           + "}");
        CHECK_THROWS_AS(read_project_document(broken, folder.path()), ProjectFileError);
    }
}

TEST_CASE("An Amount reaches a plugin's parameter, and goes with the plugin",
          "[engine][PLG-20][MOD-12][PLG-4]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_midi_track("Bass");
    const ModulatorId lfo = project.add_lfo(track);
    const PluginDevice synth{.role = PluginRole::instrument, .plugin_id = "synth", .name = "Synth"};
    const PluginDevice delay{.role = PluginRole::effect, .plugin_id = "delay", .name = "Delay"};
    const DeviceId effect = project.add_device(track, delay);
    const DeviceId clock = project.add_device(track, ClockDevice{});
    const DeviceId instrument = project.add_device(track, synth);

    // The Project does not know which parameters a plugin has.
    const AmountId amount =
        project.add_offset(lfo, PluginParameterDestination{effect, 7}, 0.5);
    CHECK(project.has(PluginParameterDestination{effect, 8}));
    CHECK_FALSE(project.has(PluginParameterDestination{clock, 7}));
    CHECK_THROWS_AS(project.add_offset(lfo, PluginParameterDestination{clock, 7}, 0.5),
                    std::out_of_range);
    project.set_amount_range(amount, 20.0, 12000.0); // in the plugin's own units
    CHECK(project.amounts_to(PluginParameterDestination{effect, 7}).range);
    CHECK_FALSE(project.amounts_to(PluginParameterDestination{effect, 8}).any());
    CHECK_FALSE(project.amounts_to(PluginParameterDestination{instrument, 7}).any());

    // A copy of the track modulates its own plugins.
    const TrackId copy = project.duplicate_track(track);
    REQUIRE(mappings_of(project).size() == 2);
    CHECK(mappings_of(project)[1].destination
          == ModulationDestination{
              PluginParameterDestination{project.track(copy).effects().at(0)->id, 7}});
    project.remove_track(copy);
    project.remove_device(track, effect);
    CHECK(mappings_of(project).empty());

    // Replacing an Instrument, or taking it away, is the end of it too.
    (void)project.add_offset(lfo, PluginParameterDestination{instrument, 1}, 0.5);
    const DeviceId next = project.add_device(track, synth);
    CHECK(mappings_of(project).empty());
    (void)project.add_offset(lfo, PluginParameterDestination{next, 1}, 0.5);
    project.remove_instrument(track);
    CHECK(mappings_of(project).empty());
}

TEST_CASE("An Amount on a plugin's parameter is saved and opened by its device and the id",
          "[engine][PLG-20][MOD-10][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);
    const DeviceId delay = project.add_device(
        track, PluginDevice{.role = PluginRole::effect, .plugin_id = "delay", .name = "Delay"});
    const DeviceId clock = project.add_device(track, ClockDevice{});
    (void)project.add_offset(lfo, PluginParameterDestination{delay, 4294967295U}, 0.5);
    const std::string document = project_document(project);
    const std::string destination =
        R"("destination": {"kind": "plugin_parameter", "device": )" + number(delay)
        + R"(, "parameter": 4294967295})";
    CHECK_THAT(document, ContainsSubstring(destination));

    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.amounts() == project.amounts());
    CHECK(project_document(opened) == document);

    // A device that is not there, one that is no plugin, and an id no plugin has.
    const std::string there = R"("device": )" + number(delay);
    for (const std::string& which :
         {std::string(R"("device": 99, "parameter": 1)"),
          R"("device": )" + number(clock) + R"(, "parameter": 1)",
          there + R"(, "parameter": 4294967296)", there}) {
        std::string broken = document;
        broken.replace(broken.find(destination), destination.size(),
                       R"("destination": {"kind": "plugin_parameter", )" + std::string(which)
                           + "}");
        CHECK_THROWS_AS(read_project_document(broken, folder.path()), ProjectFileError);
    }
}

TEST_CASE("A document without modulation opens as it always did", "[engine][LFO-1][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 1);
    (void)project.add_audio_track("Audio");
    const std::string document = project_document(project);
    CHECK(document.find("modulators") == std::string::npos);
    CHECK(document.find("modulation") == std::string::npos);
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.tracks()[0].modulators.empty());
    CHECK(mappings_of(opened).empty());
}

TEST_CASE("A document with a broken LFO or Amount is refused", "[engine][LFO-1][MOD-10][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Drums");
    (void)project.add_audio_track("Bass");
    const ModulatorId lfo = project.add_lfo(track);
    (void)project.add_offset(lfo, TrackVolumeDestination{track}, 0.25);
    const std::string good = project_document(project);
    CHECK_NOTHROW((void)read_project_document(good, folder.path()));

    const auto changed = [&](std::string_view from, std::string_view to) {
        std::string text = good;
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        return text;
    };
    const auto refused = [&](std::string_view from, std::string_view to) {
        CHECK_THROWS_AS(read_project_document(changed(from, to), folder.path()), ProjectFileError);
    };
    refused(R"("rate_hz": 1,)", R"("rate_hz": 0,)");
    refused(R"("rate_hz": 1,)", R"("rate_hz": "fast",)");
    refused(R"("shape": 0)", R"("shape": -1.5)");
    refused(R"("steps": 0)", R"("steps": 25)");
    refused(R"("steps": 0)", R"("steps": 2.5)");
    refused(R"("smooth": 0)", R"("smooth": 1.5)");
    refused(R"("level": 1)", R"("level": -1)");
    refused(R"("waveform": "sine")", R"("waveform": "wobble")");
    refused(R"("kind": "lfo")", R"("kind": "dice")");
    refused(R"({"id": 3, "kind": "lfo")", R"({"id": 1, "kind": "lfo")");
    refused(R"("module": 3)", R"("module": 99)");
    refused(R"("module": 3, "output": 0)", R"("module": 3, "output": 4)"); // it has 0 to 3
    refused(R"("track": 1})", R"("track": 99})");
    refused(R"("kind": "track_volume")", R"("kind": "pitch")");
    refused(R"("mode": "offset")", R"("mode": "sideways")");
    refused(R"("strength": 0.25)", R"("strength": 2)");
    refused(R"({"id": 4, "source")", R"({"id": 3, "source")");
}

TEST_CASE("A Modulator's name, colour and switch are saved and opened", "[engine][MOD-17][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);
    const ModulatorId own = project.add_lfo();
    CHECK(project.modulator(own).name == "Project LFO 2");
    Modulator changed = project.modulator(lfo);
    CHECK(changed.on);
    CHECK_FALSE(changed.colour);
    changed.name = "Wobble";
    changed.colour = Colour{.red = 10, .green = 200, .blue = 30};
    changed.on = false;
    project.set_modulator(changed);
    CHECK(project.modulator(lfo) == changed);

    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"("name": "Wobble", "row": 0, "on": false)"));
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.modulator(lfo) == changed);
    CHECK(opened.modulators() == project.modulators());

    // One that is not there cannot be set.
    changed.id = ModulatorId{999};
    CHECK_THROWS_AS(project.set_modulator(changed), std::out_of_range);
}

TEST_CASE("A Modulator is duplicated with or without its Amounts", "[engine][MOD-18][MOD-19]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);
    const ModulatorId other = project.add_lfo(track);
    project.set_lfo_rate(lfo, 3.0);
    const AmountId out = project.add_offset(lfo, TrackVolumeDestination{track}, 0.25);
    (void)project.add_offset(other, AmountDestination{out}, 0.5); // on its strength
    (void)project.add_offset(
        other, ModulatorSettingDestination{.modulator = lfo, .setting = LfoSetting::rate}, 0.1);
    const std::size_t before = mappings_of(project).size();

    const bool with_amounts = GENERATE(false, true);
    CAPTURE(with_amounts);
    const ModulatorId copy = project.duplicate_modulator(lfo, with_amounts);
    CHECK(copy != lfo);
    // Right after the original.
    REQUIRE(project.track(track).modulators.size() == 3);
    const Modulator& copied = project.track(track).modulators[1];
    CHECK(copied.id == copy);
    CHECK(copied.name == "LFO 3"); // after its tag
    CHECK(project.lfo(copy) == project.lfo(lfo));
    if (!with_amounts) {
        CHECK(mappings_of(project).size() == before);
        return;
    }
    // Its own Offset, the one on that Offset's strength, and the one to its rate.
    REQUIRE(mappings_of(project).size() == before + 3);
    const auto from_copy = std::ranges::count_if(project.amounts(), [&](const auto& amount) {
        return amount.source == ModulationSource{copy};
    });
    CHECK(from_copy == 1);
    CHECK(std::ranges::count(project.amounts(),
                             ModulationDestination{ModulatorSettingDestination{
                                 .modulator = copy, .setting = LfoSetting::rate}},
                             &ModulationAmount::destination)
          == 1);
    const auto copied_out = std::ranges::find(project.amounts(), ModulationSource{copy},
                                              &ModulationAmount::source);
    CHECK(std::ranges::count(project.amounts(), ModulationDestination{AmountDestination{copied_out->id}},
                             &ModulationAmount::destination)
          == 1);
}

TEST_CASE("A Range mapping is not duplicated with its Modulator", "[engine][MOD-18][MOD-5]")
{
    Project project("modulation-test", 1);
    const TrackId track = project.add_audio_track("Drums");
    const ModulatorId lfo = project.add_lfo(track);
    const AmountId ranged = project.add_offset(lfo, TrackVolumeDestination{track}, 0.5);
    project.set_amount_range(ranged, -20.0, 0.0);
    const ModulatorId copy = project.duplicate_modulator(lfo, true);
    CHECK(mappings_of(project).size() == 1);
    CHECK(mappings_of(project)[0].source == ModulationSource{lfo});
    CHECK(project.find_modulator(copy) != nullptr);
}

TEST_CASE("A Modulator moved to another owner keeps its Amounts", "[engine][MOD-18][MOD-17]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId drums = project.add_audio_track("Drums");
    const TrackId bass = project.add_audio_track("Bass");
    const ModulatorId lfo = project.add_lfo(drums);
    const AmountId amount = project.add_offset(lfo, TrackVolumeDestination{drums}, 0.25);
    const std::vector<ModulationAmount> amounts = project.amounts();

    project.move_modulator(lfo, bass);
    CHECK(project.track(drums).modulators.empty());
    REQUIRE(project.track(bass).modulators.size() == 1);
    CHECK(project.modulator_track(lfo) == bass);
    CHECK(project.amounts() == amounts);

    project.move_modulator(lfo, main_track);
    CHECK(project.modulator_track(lfo) == main_track);
    project.move_modulator(lfo, std::nullopt);
    CHECK(project.modulator_track(lfo) == std::nullopt);
    REQUIRE(project.modulators().size() == 1);
    CHECK(project.amounts() == amounts);
    CHECK(mappings_of(project)[0].id == amount);
    CHECK_THROWS_AS(project.move_modulator(lfo, TrackId{999}), std::out_of_range);

    // Where it went is saved, and it still drives the track it did.
    const Project opened = read_project_document(project_document(project), folder.path());
    CHECK(opened.modulators() == project.modulators());
    CHECK(opened.amounts() == amounts);
}

TEST_CASE("An Attenuverter has channels, outputs and inputs, and what is mapped to them goes with "
          "them",
          "[engine][cv][document][TOOL-1][TOOL-4][TOOL-43][TOOL-8][TOOL-9]")
{
    const evenflow::test::TempFolder folder;
    Project project(folder.path(), 0);
    const ModulatorId lfo = project.add_lfo();
    const ModulatorId inverter = project.add_attenuverter({}, true);
    const ModulatorId id = project.add_attenuverter();
    CHECK(project.modulator(inverter).attenuverter()->channels.front().level == -1.0);
    CHECK(project.modulator(id).name == "Project ATT 2");
    CHECK(project.tag_of(ModuleOutput(id)) == "A2");

    Modulator changed = project.modulator(id);
    changed.kind = Attenuverter{
        .offset = -2.0, .channels = {{}, {.input = 3.0, .level = -0.5, .turns_over = true}}};
    project.set_modulator(changed);
    REQUIRE(output_count(changed.kind) == 3);
    CHECK(module_output_name(changed.kind, 0) == "Mix");
    CHECK(module_output_name(changed.kind, 2) == "Out 2");
    CHECK(project.has(ModuleOutput(id, 2)));
    CHECK_FALSE(project.has(ModuleOutput(id, 3)));

    const ModulatorSettingDestination second{
        id, std::size_t{Attenuverter::channel} + Attenuverter::Channel::count};
    (void)project.add_offset(lfo, second, 1.0);
    (void)project.add_offset(ModuleOutput(id, 2), MainVolumeDestination{}, 0.5);
    const AmountId mix = project.add_offset(ModuleOutput(id, 0), MainVolumeDestination{}, 0.5);
    // The range of each output (TOOL-43).
    CHECK(project.goes_one_way(ModuleOutput(id, 2)) == false);
    project.set_output_range({id, 2}, OutputRange::up_8);
    CHECK(project.goes_one_way(ModuleOutput(id, 2)));
    CHECK(project.modulator(id).range(2) == CvRange{.low = 0.0, .high = 8.0});
    CHECK(project.modulator(id).range(1) == cv_bipolar);
    CHECK_THROWS_AS(project.set_output_range({id, 3}, OutputRange::up_8), std::out_of_range);
    const std::string document = project_document(project);
    const Project read = read_project_document(document, folder.path());
    CHECK(project_document(read) == document);
    CHECK(read.modulator(id) == project.modulator(id));

    // Without the second channel what was mapped to and from it is gone.
    changed.kind = Attenuverter{.channels = {{}}};
    project.set_modulator(changed);
    REQUIRE(mappings_of(project).size() == 1);
    CHECK(mappings_of(project).front().id == mix);

    changed.kind = Attenuverter{.channels = std::vector<Attenuverter::Channel>(9)};
    CHECK_THROWS_AS(project.set_modulator(changed), std::invalid_argument);
    changed.kind = Attenuverter{.channels = {{.level = 1.5}}};
    CHECK_THROWS_AS(project.set_modulator(changed), std::invalid_argument);
}
