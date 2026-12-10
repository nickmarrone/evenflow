// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_data.hpp>

#include <filesystem>
#include <stdexcept>

namespace evenflow::engine {

// Why an audio file could not be read. what() is a message for the user that
// names the file.
class AudioFileError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Reads an audio file into memory (AUD-1, GRID-20), keeping its sample rate.
//
// Reads WAV files: integer samples of 8 (unsigned), 16, 24 or 32 bits, and
// 32- or 64-bit floating-point samples, also in the extensible layout, which
// are scaled so that integer full scale is -1 to just under 1. Floating-point
// samples are kept as they are, even beyond full scale (SIG-2). A file cut
// short keeps the whole frames it has.
//
// Throws AudioFileError if the file cannot be opened, is not a WAV file, uses
// a compressed encoding, is malformed, or has more than two channels
// (AUD-1). Other formats come later (AIFF, FLAC, Ogg Vorbis, MP3: #14).
//
// Does I/O and allocates: never call it on the audio thread.
[[nodiscard]] AudioData read_audio_file(const std::filesystem::path& path);

} // namespace evenflow::engine
