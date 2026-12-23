// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the readers of the individual audio formats share (not public).

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::engine::detail {

// The file's name for messages.
inline std::string display_name(const std::filesystem::path& path)
{
    return "\"" + utf8(path.filename()) + "\"";
}

[[noreturn]] inline void fail(const std::filesystem::path& path, std::string_view problem)
{
    throw AudioFileError(display_name(path) + " " + std::string(problem));
}

// The refusal for a file with more than two channels (AUD-1).
[[noreturn]] inline void fail_too_many_channels(const std::filesystem::path& path,
                                                std::uint32_t channels)
{
    fail(path, "has " + std::to_string(channels)
                   + " channels. Evenflow imports mono and stereo files only.");
}

// Whether the bytes at `b` are the name `tag`, of a chunk or a page.
[[nodiscard]] inline bool tag_is(const std::uint8_t* b, std::string_view tag) noexcept
{
    return std::equal(tag.begin(), tag.end(), b,
                      [](char c, std::uint8_t x) { return static_cast<std::uint8_t>(c) == x; });
}

// A floating-point sample of a file as Evenflow holds it. One that is no number, is
// infinite or is too large for a float is silent, so that no Device is taken to have
// put it out (SIG-5); any other is kept, however loud (SIG-2).
[[nodiscard]] inline float finite_sample(double sample) noexcept
{
    constexpr auto largest = static_cast<double>(std::numeric_limits<float>::max());
    return std::abs(sample) <= largest ? static_cast<float>(sample) : 0.0f;
}

// Each decodes a whole file held in memory, `path` serving for messages only.
// Throw AudioFileError. Allocate and take time: never on the audio thread.
[[nodiscard]] AudioData read_aiff(const std::filesystem::path& path,
                                  std::span<const std::uint8_t> bytes);
[[nodiscard]] AudioData decode_flac(const std::filesystem::path& path,
                                    std::span<const std::uint8_t> bytes);
[[nodiscard]] AudioData decode_ogg_vorbis(const std::filesystem::path& path,
                                          std::span<const std::uint8_t> bytes);
[[nodiscard]] AudioData decode_mp3(const std::filesystem::path& path,
                                   std::span<const std::uint8_t> bytes);

// Decodes `bytes` as `kind`, which is not WAV.
[[nodiscard]] AudioData decode_bytes(const std::filesystem::path& path, AudioFileKind kind,
                                     std::span<const std::uint8_t> bytes);

// The whole file, or throws AudioFileError.
[[nodiscard]] std::vector<std::uint8_t> read_whole_file(const std::filesystem::path& path);

} // namespace evenflow::engine::detail
