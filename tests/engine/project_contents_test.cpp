// SPDX-License-Identifier: AGPL-3.0-or-later

// What an undo puts back (PRJ-30), field by field: each is in a snapshot, tells two documents
// apart, comes back, and is in the file (PRJ-2).

#include "wav_writer.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <cstddef>
#include <functional>
#include <string>
#include <tuple>
#include <vector>

using namespace evenflow::engine;

namespace {

struct Song {
    evenflow::test::TempFolder folder;
    Project project{folder.path(), 2};
    TrackId track = project.add_midi_track("Keys");
    TrackId other = project.add_midi_track("More keys");
};

// How many there are. It stops compiling when there is one more, which needs a row in the table.
std::size_t field_count()
{
    const ProjectContents contents;
    const auto& [scenes, main, modulators, amounts, controller_mappings, pad_mappings,
                 switch_mappings, notes_cables, lanes, tempo_map, loop_range, crossfader, grooves, groove_amount,
                 tuning, places, launch_quantization, cv_limit, scale, next_actions, next_id] =
        contents;
    return std::tuple_size_v<decltype(std::tie(
        scenes, main, modulators, amounts, controller_mappings, pad_mappings, switch_mappings,
        notes_cables, lanes, tempo_map, loop_range, crossfader, grooves, groove_amount, tuning, places,
        launch_quantization, cv_limit, scale, next_actions, next_id))>;
}

struct Change {
    std::string field;
    std::function<void(Song&)> make;
};

const std::vector<Change>& changes()
{
    static const std::vector<Change> all{
        {"scenes", [](Song& song) { song.project.rename_scene(0, "Intro"); }},
        {"main", [](Song& song) { song.project.set_main_volume(-6.0); }},
        {"modulators", [](Song& song) { (void)song.project.add_lfo(); }},
        {"amounts",
         [](Song& song) {
             (void)song.project.add_offset(LaunchSource{song.track},
                                           TrackPanDestination{song.track}, 0.5);
         }},
        {"controller_mappings",
         [](Song& song) {
             ControllerMapping mapping;
             mapping.port = "Desk";
             mapping.destination = TrackVolumeDestination{song.track};
             (void)song.project.add_controller_mapping(mapping);
         }},
        {"pad_mappings", [](Song& song) { (void)song.project.add_pad_mapping({.port = "Desk"}); }},
        {"switch_mappings",
         [](Song& song) {
             (void)song.project.add_switch_mapping(
                 {.port = "Desk", .target = {.track = song.track}});
         }},
        {"notes_cables",
         [](Song& song) {
             const ModulatorId module = song.project.add_notes_to_cv(song.other);
             (void)song.project.add_notes_cable(song.track, module);
         }},
        {"lanes",
         [](Song& song) {
             song.project.set_automation(TrackVolumeDestination{song.track},
                                         {{.tick = 0, .value = -6.0}});
         }},
        {"tempo_map", [](Song& song) { song.project.set_tempo(Tempo::from_bpm(90.0)); }},
        {"loop_range",
         [](Song& song) {
             song.project.set_loop_range({.start = 0, .end = 2 * ticks_per_quarter_note});
         }},
        {"crossfader", [](Song& song) { song.project.set_crossfader(0.5); }},
        {"grooves",
         [](Song& song) {
             (void)song.project.add_groove({.name = "Mine", .steps = {{}, {.move = 5'000}}});
         }},
        {"groove_amount", [](Song& song) { song.project.set_groove_amount(0.5); }},
        {"tuning",
         [](Song& song) {
             song.project.set_tuning(ChosenTuning(TuningSettings{.reference_hz = 430.0}));
         }},
        {"places", [](Song& song) { (void)song.project.add_place(0, "Here"); }},
        {"launch_quantization",
         [](Song& song) { song.project.set_launch_quantization(LaunchQuantization::none()); }},
        {"cv_limit", [](Song& song) { song.project.set_cv_limit(5.0); }},
        {"scale", [](Song& song) { song.project.set_scale(Scale{}); }},
        {"next_actions", [](Song& song) { song.project.set_next_actions(false); }},
        // Ids are never made twice, so what made one is still told apart once it is gone.
        {"next_id",
         [](Song& song) { song.project.remove_modulator(song.project.add_lfo()); }},
    };
    return all;
}

} // namespace

TEST_CASE("Each field of the document is undone, told apart and saved", "[engine][PRJ-30][PRJ-2]")
{
    REQUIRE(changes().size() == field_count());
    const Change& change = changes().at(GENERATE(range(std::size_t{0}, field_count())));
    INFO(change.field);
    Song song;
    const ProjectSnapshot before = song.project.snapshot();
    const std::string document = project_document(song.project);

    change.make(song);
    const ProjectSnapshot after = song.project.snapshot(&before);
    CHECK_FALSE(after == before);
    const std::string changed = project_document(song.project);
    CHECK(changed != document);
    const Project read = read_project_document(changed, song.folder.path());
    CHECK(project_document(read) == changed);

    song.project.restore(before);
    CHECK(song.project.snapshot() == before);
    song.project.restore(after);
    CHECK(song.project.snapshot() == after);
    CHECK(project_document(song.project) == changed);
}

TEST_CASE("The memory of an undo step counts all that it holds", "[engine][PRJ-31]")
{
    Song song;
    const ProjectSnapshot before = song.project.snapshot();
    const std::size_t outline = song.project.snapshot(&before).bytes_beyond(before);
    const std::size_t many = 1'000;
    std::size_t least = 0;
    SECTION("grooves")
    {
        (void)song.project.add_groove({.name = "Long", .steps = std::vector<Groove::Step>(many)});
        least = many * sizeof(Groove::Step);
    }
    SECTION("places")
    {
        for (std::size_t n = 0; n < many; ++n) {
            (void)song.project.add_place(static_cast<Tick>(n) * ticks_per_quarter_note, "Place");
        }
        least = many * sizeof(Place);
    }
    CHECK(song.project.snapshot(&before).bytes_beyond(before) >= outline + least);
}
