// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_data.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>

namespace evenflow::engine {

// Why an audio file could not be read. what() is a message for the user that
// names the file.
class AudioFileError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// The formats Evenflow imports (AUD-1).
enum class AudioFileKind : std::uint8_t { wav, aiff, flac, ogg_vorbis, mp3 };

// The format of a file from its first bytes (at least 12 are needed to tell
// every format), never from its name; nullopt if it is none of ours.
[[nodiscard]] std::optional<AudioFileKind>
detect_audio_file_kind(std::span<const std::uint8_t> head) noexcept;

// Whether a file of this format must be decoded before it can be played, so
// that its decoded audio is worth caching (AUD-3). WAV and AIFF hold samples
// that are only converted to float.
[[nodiscard]] constexpr bool is_compressed(AudioFileKind kind) noexcept
{
    return kind == AudioFileKind::flac || kind == AudioFileKind::ogg_vorbis
           || kind == AudioFileKind::mp3;
}

// Reads an audio file into memory (AUD-1, GRID-20), keeping its sample rate.
// The format is found from the file's contents.
//
// WAV: integer samples of 8 (unsigned), 16, 24 or 32 bits, and 32- or 64-bit
// floating-point samples, also in the extensible layout and as RF64, for files over 4 GB. AIFF and AIFF-C:
// integer samples of 1 to 32 bits (also little-endian "sowt") and 32- or
// 64-bit floating point. FLAC, Ogg Vorbis and MP3 are decoded. Integer
// samples are scaled so that full scale is -1 to just under 1; floating-point
// samples are kept as they are, even beyond full scale (SIG-2). A file cut
// short keeps the whole frames it has.
//
// Throws AudioFileError if the file cannot be opened, is in no supported
// format, is malformed, or has more than two channels (AUD-1).
//
// Does I/O and allocates: never call it on the audio thread. For a cache of
// decoded files see DecodeCache.
[[nodiscard]] AudioData read_audio_file(const std::filesystem::path& path);

// Writes it as a WAV file of 32-bit floats, in place of any that is there. Throws
// std::runtime_error, and what there is of the file then is taken away.
void write_audio_file(const std::filesystem::path& path, const AudioData& audio);

} // namespace evenflow::engine
