// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>
#include <optional>

namespace evenflow::engine {

// The tempo or beat length a file says its audio has (AUD-20).
struct FileTempo {
    std::optional<double> bpm;   // beats per minute, within the Tempo range
    std::optional<double> beats; // how many beats the whole file lasts
};

// Reads tempo metadata without decoding the audio:
//   - WAV: the "acid" chunk (tempo, beat count; a one-shot has none), and an
//     ID3 tag in an "id3 " chunk;
//   - AIFF: an ID3 tag in an "ID3 " chunk;
//   - MP3: the ID3v2 tag's BPM frame;
//   - FLAC and Ogg Vorbis: the BPM comment.
// A tempo outside the range a Project can have is ignored. A file that cannot
// be read, or whose metadata is damaged, simply has none; this never throws.
//
// Does I/O and allocates: never call it on the audio thread.
[[nodiscard]] FileTempo read_file_tempo(const std::filesystem::path& file) noexcept;

} // namespace evenflow::engine
