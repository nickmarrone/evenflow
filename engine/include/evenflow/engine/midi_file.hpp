// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Reading the notes of a Standard MIDI File (MID-2).
//
// The file is a header chunk (its format, track count and time division)
// followed by track chunks, each a list of timed events. Evenflow reads only
// what a MIDI clip holds: the notes. Tempo, time signature, controllers,
// program changes, lyrics and the rest are skipped, as MID-2 says. Notes of
// every channel in a track are merged into one list.

#include <evenflow/engine/midi_note.hpp>

#include <cstdint>
#include <evenflow/engine/controller_curve.hpp>

#include <filesystem>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace evenflow::engine {

// A file that cannot be read as a Standard MIDI File, or that this reader does
// not handle (time in SMPTE frames rather than beats). The message says why,
// for the user.
class MidiFileError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// The notes of one track of a file.
struct MidiFileTrack {
    // The track's name as the file gives it; empty if it has none.
    std::string name;
    // In ticks of the Project (ADR 0006), sorted, with no two notes of one
    // pitch overlapping (valid_notes()): where the file has any, the later of
    // two overlapping notes wins, as add_note() has it (MID-3). A note off the
    // file never closes ends where its track does; a note with no length is
    // dropped.
    std::vector<MidiNote> notes;
    // What the controllers do (MID-45), those of all its channels together.
    std::vector<ControllerCurve> controllers{};
};

// Whether what each channel does is of its notes alone (MPE-9), which a file need not say: then
// a track whose notes are on several channels, or that sets a zone, is read as MPE.
enum class MidiFileNotes : std::uint8_t { plain, mpe };

// Reads the tracks of a Standard MIDI File held in `bytes`, in the order of
// the file. Tracks without notes (the tempo track of a type-1 file, say) are
// left out, so the result may be empty. Throws MidiFileError. Allocates.
[[nodiscard]] std::vector<MidiFileTrack> parse_midi_file(
    std::span<const std::uint8_t> bytes, MidiFileNotes notes = MidiFileNotes::plain);

// Reads `file` and parses it. Throws MidiFileError, also when the file cannot
// be opened.
[[nodiscard]] std::vector<MidiFileTrack> read_midi_file(
    const std::filesystem::path& file, MidiFileNotes notes = MidiFileNotes::plain);

} // namespace evenflow::engine
