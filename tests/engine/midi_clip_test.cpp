// SPDX-License-Identifier: AGPL-3.0-or-later

// MIDI clips in the Project and the Standard MIDI File reader: creating clips
// (MID-1), importing a file (MID-2), the rules of a note (MID-3, MID-25), the
// clip's properties (MID-10) and where clips may go (GRID-1, TRK-12).

#include "midi_bytes.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/midi_file.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using evenflow::engine::IncompatibleSlot;
using evenflow::engine::MidiFileError;
using evenflow::engine::MidiInputSource;
using evenflow::engine::MidiNote;
using evenflow::engine::MidiOutputTarget;
using evenflow::engine::Project;
using evenflow::engine::Tick;
using evenflow::engine::ticks_per_quarter_note;
using evenflow::engine::TimeSignature;
using evenflow::engine::TrackId;
using evenflow::test::midi_file_bytes;
using evenflow::test::MidiTrackBytes;
using evenflow::test::TempFolder;
using evenflow::test::write_bytes;
namespace fs = std::filesystem;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;

MidiNote note(std::uint8_t pitch, Tick start, Tick length, std::uint8_t velocity = 100)
{
    return MidiNote{.pitch = pitch, .start = start, .length = length, .velocity = velocity};
}

// A type-0 file at 480 ticks to the quarter note: C4 for a quarter note from
// the start, then E4 for a quarter note an eighth note later.
std::vector<std::uint8_t> simple_file()
{
    MidiTrackBytes track;
    track.note_on(0, 0, 60, 90).note_off(480, 0, 60).note_on(240, 0, 64, 70).note_off(480, 0, 64).end();
    return midi_file_bytes(0, 480, {track});
}

} // namespace

TEST_CASE("A note's values are checked", "[engine][MID-3]")
{
    CHECK(note(0, 0, 1, 1).valid());
    CHECK(note(127, 5, quarter, 127).valid());
    CHECK_FALSE(note(128, 0, 1).valid());
    CHECK_FALSE(note(60, 0, 1, 0).valid());
    CHECK_FALSE(note(60, 0, 1, 128).valid());
    CHECK_FALSE(note(60, -1, 1).valid());
    CHECK_FALSE(note(60, 0, 0).valid());
}

TEST_CASE("Notes of the same pitch never overlap in a clip, and adding one keeps it so",
          "[engine][MID-3][MID-25]")
{
    using evenflow::engine::add_note;
    using evenflow::engine::valid_notes;
    std::vector<MidiNote> notes;
    add_note(notes, note(60, 0, 100));
    add_note(notes, note(64, 50, 100));
    CHECK(valid_notes(notes));

    SECTION("a note that starts inside another shortens it")
    {
        add_note(notes, note(60, 40, 100));
        REQUIRE(notes.size() == 3);
        CHECK(notes[0] == note(60, 0, 40));
        CHECK(notes[1] == note(60, 40, 100));
    }
    SECTION("a note that covers another's start removes it, even if it ends before the other does")
    {
        add_note(notes, note(60, 0, 30));
        REQUIRE(notes.size() == 2);
        CHECK(notes[0] == note(60, 0, 30));
        add_note(notes, note(60, 0, 20, 50));
        CHECK(notes[0] == note(60, 0, 20, 50));
        // A note from before covers the start of the next one.
        add_note(notes, note(60, 10, 200));
        CHECK(notes[0] == note(60, 0, 10, 50));
        add_note(notes, note(60, 0, 300));
        for (const MidiNote& kept : notes) {
            if (kept.pitch == 60) {
                CHECK(kept == note(60, 0, 300));
            }
        }
    }
    SECTION("notes of other pitches are left alone")
    {
        add_note(notes, note(61, 0, 1000));
        CHECK(notes.size() == 3);
    }
    SECTION("notes that only touch do not overlap")
    {
        add_note(notes, note(60, 100, 10));
        CHECK(notes.size() == 3);
        CHECK(notes[0] == note(60, 0, 100));
    }
    CHECK(valid_notes(notes));
}

TEST_CASE("A note that is not valid is refused and changes nothing", "[engine][MID-3]")
{
    std::vector<MidiNote> notes{note(60, 0, 10)};
    CHECK_THROWS_AS(evenflow::engine::add_note(notes, note(60, 0, 0)), std::invalid_argument);
    CHECK_THROWS_AS(evenflow::engine::add_note(notes, note(200, 0, 5)), std::invalid_argument);
    CHECK(notes == std::vector<MidiNote>{note(60, 0, 10)});
}

TEST_CASE("A file's notes become notes in ticks, whatever its channels and running status",
          "[engine][MID-2][MID-3]")
{
    MidiTrackBytes track;
    track.name(0, "Lead")
        .tempo(0, 500000)
        .time_signature(0, 3, 2)
        .program_change(0, 0, 5)
        .note_on(0, 0, 60, 90)
        .running(120, 64, 80) // E on, with the status byte left out
        .note_off(120, 0, 60)
        .note_on(0, 1, 72, 40) // another channel
        .note_off(240, 0, 64)
        .note_on(0, 0, 67, 100)
        .running(480, 67, 0) // a note on with no velocity is a note off
        .note_off(0, 1, 72)
        .end();
    const auto bytes = midi_file_bytes(0, 480, {track});

    const auto tracks = evenflow::engine::parse_midi_file(bytes);

    REQUIRE(tracks.size() == 1);
    CHECK(tracks[0].name == "Lead");
    // 480 file ticks to the quarter note: one file tick is 168 ticks.
    REQUIRE(tracks[0].notes.size() == 4);
    CHECK(tracks[0].notes[0] == note(60, 0, 240 * 168, 90));
    CHECK(tracks[0].notes[1] == note(64, 120 * 168, 360 * 168, 80));
    CHECK(tracks[0].notes[2] == note(72, 240 * 168, 720 * 168, 40));
    CHECK(tracks[0].notes[3] == note(67, 480 * 168, 480 * 168, 100));
}

TEST_CASE("Tempo and time signature in a file are ignored", "[engine][MID-2]")
{
    MidiTrackBytes with;
    with.tempo(0, 300000).time_signature(0, 7, 3).note_on(0, 0, 60, 100).note_off(480, 0, 60).end();
    MidiTrackBytes without;
    without.note_on(0, 0, 60, 100).note_off(480, 0, 60).end();

    const auto a = evenflow::engine::parse_midi_file(midi_file_bytes(0, 480, {with}));
    const auto b = evenflow::engine::parse_midi_file(midi_file_bytes(0, 480, {without}));

    REQUIRE(a.size() == 1);
    CHECK(a[0].notes == b.at(0).notes);
    CHECK(a[0].notes.at(0).length == quarter);
}

TEST_CASE("A time division other than 480 scales to ticks exactly", "[engine][MID-2][MID-3]")
{
    MidiTrackBytes track;
    // 96 to the quarter note: a triplet eighth is 32 file ticks.
    track.note_on(0, 0, 60, 100).note_off(32, 0, 60).note_on(0, 0, 62, 100).note_off(32, 0, 62).end();

    const auto tracks = evenflow::engine::parse_midi_file(midi_file_bytes(1, 96, {track}));

    REQUIRE(tracks.size() == 1);
    CHECK(tracks[0].notes.at(0) == note(60, 0, quarter / 3));
    CHECK(tracks[0].notes.at(1) == note(62, quarter / 3, quarter / 3));
}

TEST_CASE("Overlapping notes of one pitch in a file end up not overlapping", "[engine][MID-2][MID-3]")
{
    MidiTrackBytes track;
    // C is on at 0 and again at 240, and the offs come at 480 and 720.
    track.note_on(0, 0, 60, 80)
        .note_on(240, 0, 60, 90)
        .note_off(240, 0, 60)
        .note_off(240, 0, 60)
        .end();

    const auto tracks = evenflow::engine::parse_midi_file(midi_file_bytes(0, 480, {track}));

    REQUIRE(tracks.size() == 1);
    REQUIRE(tracks[0].notes.size() == 2);
    CHECK(evenflow::engine::valid_notes(tracks[0].notes));
    CHECK(tracks[0].notes[0] == note(60, 0, 240 * 168, 80));
    CHECK(tracks[0].notes[1] == note(60, 240 * 168, 480 * 168, 90));
}

TEST_CASE("A note the file never turns off ends where its track does", "[engine][MID-2]")
{
    MidiTrackBytes track;
    track.note_on(0, 0, 60, 100).meta(480, 0x2F, {});
    const auto tracks = evenflow::engine::parse_midi_file(midi_file_bytes(0, 480, {track}));
    REQUIRE(tracks.size() == 1);
    CHECK(tracks[0].notes.at(0) == note(60, 0, quarter));
}

TEST_CASE("Tracks without notes are left out, and a file with none gives no tracks",
          "[engine][MID-2]")
{
    MidiTrackBytes conductor;
    conductor.tempo(0, 500000).time_signature(0, 4, 2).end();
    MidiTrackBytes bass;
    bass.name(0, "Bass").note_on(0, 0, 36, 100).note_off(480, 0, 36).end();
    MidiTrackBytes keys;
    keys.name(0, "Keys").note_on(480, 0, 60, 100).note_off(480, 0, 60).end();

    const auto tracks =
        evenflow::engine::parse_midi_file(midi_file_bytes(1, 480, {conductor, bass, keys}));
    REQUIRE(tracks.size() == 2);
    CHECK(tracks[0].name == "Bass");
    CHECK(tracks[1].name == "Keys");
    CHECK(tracks[1].notes.at(0).start == quarter);

    CHECK(evenflow::engine::parse_midi_file(midi_file_bytes(1, 480, {conductor})).empty());
}

TEST_CASE("Files that are not MIDI files, or that cannot be read, are refused", "[engine][MID-2]")
{
    using evenflow::engine::parse_midi_file;
    CHECK_THROWS_AS(parse_midi_file({}), MidiFileError);
    const std::vector<std::uint8_t> text{'h', 'e', 'l', 'l', 'o', ' ', 'w', 'o', 'r', 'l', 'd', '!', '!', '!'};
    CHECK_THROWS_AS(parse_midi_file(text), MidiFileError);

    // Time in SMPTE frames.
    MidiTrackBytes track;
    track.note_on(0, 0, 60, 100).note_off(10, 0, 60).end();
    CHECK_THROWS_AS(parse_midi_file(midi_file_bytes(0, 0xE728, {track})), MidiFileError);
    CHECK_THROWS_AS(parse_midi_file(midi_file_bytes(0, 0, {track})), MidiFileError);
    CHECK_THROWS_AS(parse_midi_file(midi_file_bytes(3, 480, {track})), MidiFileError);

    // An event cut off by the end of the file.
    auto cut = midi_file_bytes(0, 480, {track});
    cut.resize(cut.size() - 5);
    CHECK_THROWS_AS(parse_midi_file(cut), MidiFileError);

    // Data with no status before it.
    MidiTrackBytes bad;
    bad.running(0, 60, 100);
    CHECK_THROWS_AS(parse_midi_file(midi_file_bytes(0, 480, {bad})), MidiFileError);

    CHECK_THROWS_AS(evenflow::engine::read_midi_file("/no/such/file.mid"), MidiFileError);
}

TEST_CASE("Chunks of unknown kinds are skipped", "[engine][MID-2]")
{
    auto bytes = simple_file();
    const std::vector<std::uint8_t> other{'X', 'F', 'I', 'H', 0, 0, 0, 3, 1, 2, 3};
    bytes.insert(bytes.end(), other.begin(), other.end());
    MidiTrackBytes more;
    more.note_on(0, 0, 40, 100).note_off(480, 0, 40).end();
    const auto chunk = more.chunk();
    bytes.insert(bytes.end(), chunk.begin(), chunk.end());

    const auto tracks = evenflow::engine::parse_midi_file(bytes);
    CHECK(tracks.size() == 2);
}

TEST_CASE("A MIDI clip is created empty in an empty Slot of a MIDI Track, one bar long",
          "[engine][MID-1][GRID-1]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId midi = project.add_midi_track("Notes");

    const auto& clip = project.create_midi_clip(midi, 2);

    CHECK(clip.notes.empty());
    CHECK(clip.length == 4 * quarter);
    CHECK(clip.loop);
    CHECK(clip.active);
    CHECK(clip.start == 0);
    CHECK(clip.region_end() == clip.length);
    CHECK(clip.loop_begin() == 0);
    CHECK(clip.loop_end() == clip.length);
    CHECK(project.track(midi).slots[2].clip.is_midi());
    CHECK_FALSE(project.track(midi).slots[2].clip.is_audio());

    // A bar of the Project's time signature.
    project.set_time_signature(TimeSignature{.numerator = 3, .denominator = 4});
    CHECK(project.create_midi_clip(midi, 3).length == 3 * quarter);
    project.set_time_signature(TimeSignature{.numerator = 7, .denominator = 8});
    CHECK(project.create_midi_clip(midi, 4).length == 7 * quarter / 2);

    CHECK_THROWS_AS(project.create_midi_clip(midi, 99), std::out_of_range);
}

TEST_CASE("A MIDI clip goes only on a MIDI Track, and an audio clip only on an Audio Track",
          "[engine][GRID-1]")
{
    TempFolder folder;
    TempFolder sources;
    Project project(folder.path());
    const TrackId audio = project.add_audio_track("Audio");
    const TrackId midi = project.add_midi_track("Notes");
    CHECK_THROWS_AS(project.create_midi_clip(audio, 0), IncompatibleSlot);
    CHECK_FALSE(project.track(audio).slots[0].clip.is_midi());
    const auto file = sources.write("a.mid", simple_file());
    CHECK_THROWS_AS(project.import_midi_file(audio, 0, file), IncompatibleSlot);

    const auto wav = sources.write("kick.wav", evenflow::test::float_wav_file(44100, {{0.5f, 0.25f}}));
    CHECK_THROWS_AS(project.import_audio_clip(midi, 0, wav), IncompatibleSlot);

    // Moving and copying clips between tracks follows the same rule.
    (void)project.import_audio_clip(audio, 0, wav);
    (void)project.create_midi_clip(midi, 0);
    CHECK_THROWS_AS(project.move_clip(midi, 0, audio, 1), IncompatibleSlot);
    CHECK_THROWS_AS(project.move_clip(audio, 0, midi, 1), IncompatibleSlot);
    CHECK_THROWS_AS(project.copy_midi_clip(midi, 0, audio, 1), IncompatibleSlot);
    CHECK_THROWS_AS(project.copy_clip(midi, 0, midi, 1), std::invalid_argument);
}

TEST_CASE("Importing a file puts its notes in a clip and keeps no copy of the file",
          "[engine][MID-2]")
{
    TempFolder folder;
    TempFolder sources;
    Project project(folder.path());
    const TrackId midi = project.add_midi_track("Notes");
    const auto file = sources.write("riff.mid", simple_file());

    const auto ids = project.import_midi_file(midi, 1, file);

    REQUIRE(ids.size() == 1);
    const auto& clip = *project.track(midi).slots[1].clip.midi();
    CHECK(clip.id == ids[0]);
    CHECK(clip.name == "riff");
    CHECK(clip.notes == std::vector<MidiNote>{note(60, 0, quarter, 90),
                                              note(64, 3 * quarter / 2, quarter, 70)});
    // The last note ends two and a half quarter notes in: one bar holds it.
    CHECK(clip.length == 4 * quarter);

    // The file was read, never copied: nothing in the Project folder is a MIDI
    // file, and the clip needs no file to play.
    for (const auto& entry : fs::recursive_directory_iterator(folder.path())) {
        CHECK(entry.path().extension() != ".mid");
    }
    CHECK_FALSE(fs::exists(folder.path() / "media"));
    fs::remove(file);
    CHECK(project.track(midi).slots[1].clip.midi()->notes.size() == 2);
}

TEST_CASE("A clip is as long as its notes, in whole bars", "[engine][MID-2][MID-1]")
{
    TempFolder folder;
    TempFolder sources;
    Project project(folder.path());
    const TrackId midi = project.add_midi_track("Notes");
    MidiTrackBytes track;
    // Ends exactly on the second bar line, then another file whose last note runs a tick over.
    track.note_on(0, 0, 60, 100).note_off(480 * 8, 0, 60).end();
    MidiTrackBytes longer;
    longer.note_on(0, 0, 60, 100).note_off(480 * 8 + 1, 0, 60).end();

    (void)project.import_midi_file(midi, 0, sources.write("two.mid", midi_file_bytes(0, 480, {track})));
    (void)project.import_midi_file(midi, 1, sources.write("three.mid", midi_file_bytes(0, 480, {longer})));

    CHECK(project.track(midi).slots[0].clip.midi()->length == 8 * quarter);
    CHECK(project.track(midi).slots[1].clip.midi()->length == 12 * quarter);
}

TEST_CASE("A file with several tracks becomes a clip for each, in consecutive Slots",
          "[engine][MID-2]")
{
    TempFolder folder;
    TempFolder sources;
    Project project(folder.path(), 3);
    const TrackId midi = project.add_midi_track("Notes");
    const TrackId audio = project.add_audio_track("Audio");
    MidiTrackBytes conductor;
    conductor.tempo(0, 400000).end();
    MidiTrackBytes bass;
    bass.name(0, "Bass").note_on(0, 0, 36, 100).note_off(480, 0, 36).end();
    MidiTrackBytes keys;
    keys.note_on(0, 0, 60, 100).note_off(480, 0, 60).end();
    MidiTrackBytes lead;
    lead.name(0, "Lead").note_on(0, 0, 72, 100).note_off(480, 0, 72).end();
    const auto file =
        sources.write("song.mid", midi_file_bytes(1, 480, {conductor, bass, keys, lead}));

    (void)project.create_midi_clip(midi, 1); // replaced by the import

    const auto ids = project.import_midi_file(midi, 1, file);

    // Three clips from Slot 1: the project had Scenes 1 and 2 below, so one is added.
    REQUIRE(ids.size() == 3);
    CHECK(project.scene_count() == 4);
    const auto& slots = project.track(midi).slots;
    CHECK_FALSE(slots[0].clip.is_midi());
    CHECK(slots[1].clip.midi()->name == "Bass");
    CHECK(slots[2].clip.midi()->name == "song 2"); // no name in the file: the file's, numbered
    CHECK(slots[3].clip.midi()->name == "Lead");
    CHECK(slots[1].clip.midi()->notes.at(0).pitch == 36);
    CHECK(slots[3].clip.midi()->notes.at(0).pitch == 72);
    // Every Track has a Slot for the added Scene.
    CHECK(project.track(audio).slots.size() == 4);
}

TEST_CASE("A file that cannot be imported changes nothing", "[engine][MID-2]")
{
    TempFolder folder;
    TempFolder sources;
    Project project(folder.path(), 2);
    const TrackId midi = project.add_midi_track("Notes");
    (void)project.create_midi_clip(midi, 0);

    CHECK_THROWS_AS(project.import_midi_file(midi, 0, sources.write("x.mid", std::vector<std::uint8_t>{1, 2, 3})),
                    MidiFileError);
    MidiTrackBytes silent;
    silent.tempo(0, 500000).end();
    CHECK_THROWS_AS(project.import_midi_file(midi, 0, sources.write("silent.mid", midi_file_bytes(0, 480, {silent}))),
                    MidiFileError);
    CHECK_THROWS_AS(project.import_midi_file(midi, 5, sources.write("a.mid", simple_file())), std::out_of_range);

    CHECK(project.scene_count() == 2);
    CHECK(project.track(midi).slots[0].clip.midi()->name == "MIDI clip");
}

TEST_CASE("Adding notes to a clip keeps its notes free of overlaps", "[engine][MID-3][MID-25]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId midi = project.add_midi_track("Notes");
    (void)project.create_midi_clip(midi, 0);

    project.add_midi_note(project.clip_at(midi, 0), note(60, quarter, quarter));
    // Covers the first note's start, so the first is removed.
    project.add_midi_note(project.clip_at(midi, 0), note(60, quarter / 2, quarter));
    project.add_midi_note(project.clip_at(midi, 0), note(62, 0, quarter));
    // Starts inside the second note, which is then shortened.
    project.add_midi_note(project.clip_at(midi, 0), note(60, quarter, quarter));
    const auto& notes = project.track(midi).slots[0].clip.midi()->notes;
    CHECK(evenflow::engine::valid_notes(notes));
    REQUIRE(notes.size() == 3);
    CHECK(notes[0] == note(62, 0, quarter));
    CHECK(notes[1] == note(60, quarter / 2, quarter / 2));
    CHECK(notes[2] == note(60, quarter, quarter));

    CHECK_THROWS_AS(project.add_midi_note(project.clip_at(midi, 0),
        note(60, 0, 0)), std::invalid_argument);
    CHECK_THROWS_AS(project.add_midi_note(project.clip_at(midi, 3),
        note(60, 0, 5)), std::invalid_argument);

    project.remove_midi_note(project.clip_at(midi, 0), 0);
    CHECK(project.track(midi).slots[0].clip.midi()->notes.size() == 2);
    CHECK_THROWS_AS(project.remove_midi_note(project.clip_at(midi, 0), 2), std::out_of_range);
}

TEST_CASE("Placing a set of notes at once keeps MID-3 and MID-25 true", "[engine][MID-3][MID-25]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId midi = project.add_midi_track("Notes");
    (void)project.create_midi_clip(midi, 0);
    const auto notes = [&]() -> const std::vector<MidiNote>& {
        return project.track(midi).slots[0].clip.midi()->notes;
    };
    using evenflow::engine::NotePlacement;

    SECTION("Notes moving over where each other were do not remove each other")
    {
        project.add_midi_note(project.clip_at(midi, 0), note(60, 0, quarter));
        project.add_midi_note(project.clip_at(midi, 0), note(60, quarter, quarter));
        // Both a quarter later: the first lands where the second was.
        const std::vector<NotePlacement> moves{{0, note(60, quarter, quarter)},
                                               {1, note(60, 2 * quarter, quarter)}};
        project.place_midi_notes(project.clip_at(midi, 0), moves, false);
        REQUIRE(notes().size() == 2);
        CHECK(notes()[0] == note(60, quarter, quarter));
        CHECK(notes()[1] == note(60, 2 * quarter, quarter));
    }
    SECTION("A moved note that covers another's start removes it, and only its end shortens it")
    {
        project.add_midi_note(project.clip_at(midi, 0), note(60, 0, quarter));
        project.add_midi_note(project.clip_at(midi, 0), note(64, 0, quarter));
        project.add_midi_note(project.clip_at(midi, 0), note(64, quarter, quarter));
        project.add_midi_note(project.clip_at(midi, 0), note(64, 2 * quarter, quarter));
        // The C moves to E and lasts from 240 to 720: the E from 0 is cut
        // short where it starts, the one from 480 is covered at its start so
        // it goes, the one from 960 is not reached.
        const std::vector<NotePlacement> moves{{0, note(64, quarter / 2, quarter)}};
        project.place_midi_notes(project.clip_at(midi, 0), moves, false);
        CHECK(evenflow::engine::valid_notes(notes()));
        REQUIRE(notes().size() == 3);
        CHECK(notes()[0] == note(64, 0, quarter / 2));
        CHECK(notes()[1] == note(64, quarter / 2, quarter));
        CHECK(notes()[2] == note(64, 2 * quarter, quarter));
    }
    SECTION("A moved note that starts inside another shortens it")
    {
        project.add_midi_note(project.clip_at(midi, 0), note(60, 0, 2 * quarter));
        project.add_midi_note(project.clip_at(midi, 0), note(62, 3 * quarter, quarter));
        const std::vector<NotePlacement> moves{{1, note(60, quarter, quarter)}};
        project.place_midi_notes(project.clip_at(midi, 0), moves, false);
        REQUIRE(notes().size() == 2);
        CHECK(notes()[0] == note(60, 0, quarter));
        CHECK(notes()[1] == note(60, quarter, quarter));
    }
    SECTION("Moved notes that overlap each other keep the later")
    {
        project.add_midi_note(project.clip_at(midi, 0), note(60, 0, quarter));
        project.add_midi_note(project.clip_at(midi, 0), note(60, quarter, quarter));
        // Both stretched to the right by half a quarter: the first now runs
        // into the second.
        const std::vector<NotePlacement> moves{{0, note(60, 0, quarter + quarter / 2)},
                                               {1, note(60, quarter, quarter + quarter / 2)}};
        project.place_midi_notes(project.clip_at(midi, 0), moves, false);
        CHECK(evenflow::engine::valid_notes(notes()));
        REQUIRE(notes().size() == 2);
        CHECK(notes()[0] == note(60, 0, quarter));
        CHECK(notes()[1] == note(60, quarter, quarter + quarter / 2));
    }
    SECTION("A copy leaves the originals, which the copies cover as MID-25 says")
    {
        project.add_midi_note(project.clip_at(midi, 0), note(60, 0, quarter));
        const std::vector<NotePlacement> copies{{0, note(60, quarter / 2, quarter)},
                                                {0, note(67, 0, quarter)}};
        project.place_midi_notes(project.clip_at(midi, 0), copies, true);
        CHECK(evenflow::engine::valid_notes(notes()));
        REQUIRE(notes().size() == 3);
        CHECK(notes()[0] == note(60, 0, quarter / 2));
        CHECK(notes()[1] == note(67, 0, quarter));
        CHECK(notes()[2] == note(60, quarter / 2, quarter));
    }
    SECTION("Anything wrong changes nothing")
    {
        project.add_midi_note(project.clip_at(midi, 0), note(60, 0, quarter));
        project.add_midi_note(project.clip_at(midi, 0), note(62, quarter, quarter));
        const auto before = notes();
        const std::vector<NotePlacement> bad_note{{0, note(60, quarter, quarter)},
                                                  {1, note(62, -1, quarter)}};
        CHECK_THROWS_AS(project.place_midi_notes(project.clip_at(midi, 0),
            bad_note, false), std::invalid_argument);
        const std::vector<NotePlacement> bad_index{{0, note(61, 0, quarter)}, {2, note(61, 0, 5)}};
        CHECK_THROWS_AS(project.place_midi_notes(project.clip_at(midi, 0),
            bad_index, false), std::out_of_range);
        const std::vector<NotePlacement> twice{{0, note(61, 0, quarter)}, {0, note(63, 0, quarter)}};
        CHECK_THROWS_AS(project.place_midi_notes(project.clip_at(midi, 0),
            twice, false), std::invalid_argument);
        CHECK_THROWS_AS(project.place_midi_notes(project.clip_at(midi, 3),
            twice, false), std::invalid_argument);
        CHECK(notes() == before);
        // Nothing to place is nothing done.
        project.place_midi_notes(project.clip_at(midi, 0), {}, false);
        CHECK(notes() == before);
    }
}

TEST_CASE("Removing several notes at once is all or nothing", "[engine][MID-3]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId midi = project.add_midi_track("Notes");
    (void)project.create_midi_clip(midi, 0);
    for (std::uint8_t pitch = 60; pitch < 65; ++pitch) {
        project.add_midi_note(project.clip_at(midi, 0), note(pitch, 0, quarter));
    }
    const auto& notes = project.track(midi).slots[0].clip.midi()->notes;
    const std::vector<std::size_t> bad{1, 9};
    CHECK_THROWS_AS(project.remove_midi_notes(project.clip_at(midi, 0), bad), std::out_of_range);
    const std::vector<std::size_t> twice{1, 1};
    CHECK_THROWS_AS(project.remove_midi_notes(project.clip_at(midi, 0),
        twice), std::invalid_argument);
    CHECK(notes.size() == 5);
    const std::vector<std::size_t> some{4, 0, 2};
    project.remove_midi_notes(project.clip_at(midi, 0), some);
    REQUIRE(notes.size() == 2);
    CHECK(notes[0].pitch == 61);
    CHECK(notes[1].pitch == 63);
}

TEST_CASE("A MIDI clip's start, end and loop have the rules of an audio clip's", "[engine][MID-10]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId midi = project.add_midi_track("Notes");
    (void)project.create_midi_clip(midi, 0);
    const auto clip = [&]() -> const evenflow::engine::MidiClip& {
        return *project.track(midi).slots[0].clip.midi();
    };

    project.set_midi_clip_region(project.clip_at(midi, 0), quarter, 3 * quarter);
    CHECK(clip().start == quarter);
    CHECK(clip().region_end() == 3 * quarter);
    // The loop is by default the whole region.
    CHECK(clip().loop_begin() == quarter);
    CHECK(clip().loop_end() == 3 * quarter);

    project.set_midi_clip_loop(project.clip_at(midi, 0), true, 2 * quarter, quarter);
    CHECK(clip().loop_begin() == 2 * quarter);
    CHECK(clip().loop_end() == 3 * quarter);
    project.set_midi_clip_loop(project.clip_at(midi, 0), false);
    CHECK_FALSE(clip().loop);

    CHECK_THROWS_AS(project.set_midi_clip_region(project.clip_at(midi, 0),
        3 * quarter, 3 * quarter), std::invalid_argument);
    CHECK_THROWS_AS(project.set_midi_clip_region(project.clip_at(midi, 0),
        -1, std::nullopt), std::invalid_argument);
    CHECK_THROWS_AS(project.set_midi_clip_region(project.clip_at(midi, 0),
        0, 5 * quarter), std::invalid_argument);
    CHECK_THROWS_AS(project.set_midi_clip_loop(project.clip_at(midi, 0),
        true, std::nullopt, 0), std::invalid_argument);
    CHECK_THROWS_AS(project.set_midi_clip_loop(project.clip_at(midi, 0),
        true, -5, std::nullopt), std::invalid_argument);
    CHECK_THROWS_AS(project.set_midi_clip_length(project.clip_at(midi, 0),
        2 * quarter), std::invalid_argument);
    CHECK(clip().start == quarter);

    project.set_midi_clip_length(project.clip_at(midi, 0), 8 * quarter);
    CHECK(clip().length == 8 * quarter);
    project.set_midi_clip_region(project.clip_at(midi, 0), 0, std::nullopt);
    CHECK(clip().region_end() == 8 * quarter);

    project.set_clip_name(project.clip_at(midi, 0), "Bass line");
    project.set_clip_colour(project.clip_at(midi, 0), evenflow::engine::Colour{1, 2, 3});
    project.set_clip_active(project.clip_at(midi, 0), false);
    project.set_clip_time_signature(project.clip_at(midi, 0),
        TimeSignature{.numerator = 6, .denominator = 8});
    project.set_clip_launch_quantization(project.clip_at(midi, 0),
        evenflow::engine::LaunchQuantization::none());
    CHECK(clip().name == "Bass line");
    CHECK(clip().colour == evenflow::engine::Colour{1, 2, 3});
    CHECK_FALSE(clip().active);
    CHECK(clip().time_signature == TimeSignature{.numerator = 6, .denominator = 8});
    CHECK(clip().launch_quantization == evenflow::engine::LaunchQuantization::none());
    CHECK_THROWS_AS(project.set_clip_time_signature(project.clip_at(midi, 0),
        TimeSignature{.numerator = 0, .denominator = 4}),
                    std::invalid_argument);

    // An empty Slot has no clip to change.
    CHECK_THROWS_AS(project.set_clip_name(project.clip_at(midi, 1), "x"), std::invalid_argument);
}

TEST_CASE("MIDI clips move, copy and duplicate like audio clips", "[engine][GRID-6]")
{
    TempFolder folder;
    Project project(folder.path(), 4);
    const TrackId first = project.add_midi_track("A");
    const TrackId second = project.add_midi_track("B");
    (void)project.create_midi_clip(first, 0);
    project.add_midi_note(project.clip_at(first, 0), note(60, 0, quarter));
    const auto original = project.track(first).slots[0].clip.midi()->id;

    project.move_clip(first, 0, second, 2);
    CHECK(project.track(first).slots[0].empty());
    REQUIRE(project.track(second).slots[2].clip.is_midi());
    CHECK(project.track(second).slots[2].clip.midi()->id == original);

    const auto& copy = project.copy_midi_clip(second, 2, first, 1);
    CHECK(copy.id != original);
    CHECK(copy.notes == project.track(second).slots[2].clip.midi()->notes);

    CHECK(project.duplicate_clip(second, 2) == std::optional<std::size_t>(3));
    CHECK(project.duplicate_clip(second, 3) == std::nullopt);
    CHECK(project.track(second).slots[3].clip.midi()->id != original);

    // Duplicating a Scene or a track copies the MIDI clips with new ids.
    const TrackId duplicate = project.duplicate_track(second);
    CHECK(project.track(duplicate).slots[2].clip.midi()->id != original);
    CHECK(project.track(duplicate).slots[2].clip.midi()->notes.size() == 1);
    (void)project.duplicate_scene(2);
    CHECK(project.track(second).slots[3].clip.is_midi());
    CHECK(project.track(second).slots[3].clip.midi()->id != original);

    project.remove_clip(second, 2);
    CHECK(project.track(second).slots[2].empty());
}

TEST_CASE("A MIDI Track may send its notes to a named port and a channel", "[engine][TRK-12]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId midi = project.add_midi_track("Hardware");
    const TrackId audio = project.add_audio_track("Audio");
    CHECK_FALSE(project.track(midi).midi_output.has_value());

    project.set_track_midi_output(midi, MidiOutputTarget{.port = "Synth", .channel = 16});
    CHECK(project.track(midi).midi_output == MidiOutputTarget{.port = "Synth", .channel = 16});
    // A copy of the track sends to the same place.
    const TrackId copy = project.duplicate_track(midi);
    CHECK(project.track(copy).midi_output == project.track(midi).midi_output);
    project.set_track_midi_output(midi, std::nullopt);
    CHECK_FALSE(project.track(midi).midi_output.has_value());

    CHECK_THROWS_AS(project.set_track_midi_output(midi, MidiOutputTarget{.port = "", .channel = 1}), std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_midi_output(midi, MidiOutputTarget{.port = "Synth", .channel = 0}), std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_midi_output(midi, MidiOutputTarget{.port = "Synth", .channel = 17}), std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_midi_output(audio, MidiOutputTarget{.port = "Synth", .channel = 1}), IncompatibleSlot);
    CHECK_THROWS_AS(project.set_track_midi_output(TrackId{9999}, std::nullopt), std::out_of_range);
}

TEST_CASE("A MIDI Track may play another's Instrument, or take its notes", "[engine][TRK-26]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId synth = project.add_midi_track("Synth");
    const TrackId bass = project.add_midi_track("Bass");
    const TrackId audio = project.add_audio_track("Audio");

    const auto output = MidiOutputTarget::to_track(synth, 2);
    project.set_track_midi_output(bass, output);
    CHECK(project.track(bass).midi_output == output);
    for (const TrackId wrong : {bass, audio, TrackId{9999}}) {
        CHECK_THROWS(project.set_track_midi_output(bass, MidiOutputTarget::to_track(wrong, 1)));
    }
    CHECK_THROWS_AS(project.set_track_midi_output(bass, MidiOutputTarget::to_track(synth, 17)),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_midi_output(
                        bass, MidiOutputTarget{.port = "Synth", .channel = 1, .track = synth}),
                    std::invalid_argument);
    CHECK(project.track(bass).midi_output == output);

    const MidiInputSource input{.track = synth};
    project.set_track_midi_input(bass, input);
    for (const TrackId wrong : {bass, audio, TrackId{9999}}) {
        CHECK_THROWS(project.set_track_midi_input(bass, MidiInputSource{.track = wrong}));
    }
    CHECK_THROWS_AS(project.set_track_midi_input(
                        bass, MidiInputSource{.port = "Keys", .track = synth}),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_midi_input(
                        bass, MidiInputSource{.channel = 1, .track = synth}),
                    std::invalid_argument);
    CHECK(project.track(bass).midi_input == input);

    // Deleted, it is neither: the rest of the choice goes with it.
    project.remove_track(synth);
    CHECK_FALSE(project.track(bass).midi_output.has_value());
    CHECK(project.track(bass).midi_input == MidiInputSource{});
}

TEST_CASE("Taking a track's notes may not close a loop", "[engine][TRK-27]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId a = project.add_midi_track("A");
    const TrackId b = project.add_midi_track("B");
    const TrackId c = project.add_midi_track("C");
    project.set_track_midi_input(b, MidiInputSource{.track = a});
    project.set_track_midi_input(c, MidiInputSource{.track = b});

    CHECK(project.loop_of_midi_input(c, a).empty());
    CHECK(project.loop_of_midi_input(a, c).size() == 3);
    CHECK_THROWS_AS(project.set_track_midi_input(a, MidiInputSource{.track = c}),
                    std::invalid_argument);
    CHECK_FALSE(project.track(a).midi_input.track.has_value());
    // Notes sent to a track's Instrument are not among its own notes: no loop.
    project.set_track_midi_output(c, MidiOutputTarget::to_track(a, 1));
    project.set_track_midi_output(b, MidiOutputTarget::to_track(a, 2));
    CHECK(project.track(c).midi_output->track == a);
}
