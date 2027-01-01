// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_file.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace evenflow::engine {

// What the head of an audio file says of it, for lists of many files.
struct AudioFileInfo {
    AudioFileKind kind = AudioFileKind::wav;
    std::uint32_t sample_rate = 0;
    std::uint32_t channels = 0;
    std::uint64_t frames = 0; // of an MP3 without a count, as its size tells

    [[nodiscard]] double seconds() const noexcept
    {
        return sample_rate > 0 ? static_cast<double>(frames) / sample_rate : 0.0;
    }
    friend bool operator==(const AudioFileInfo&, const AudioFileInfo&) = default;
};

// Reads a few blocks of the file, however long it is. Nothing for one that Evenflow cannot
// play, as far as its head tells: read_audio_file() may still refuse what is damaged later on.
// Does I/O: never call it on the audio thread.
[[nodiscard]] std::optional<AudioFileInfo>
read_audio_file_info(const std::filesystem::path& file) noexcept;

// Tells files apart by their size, their beginning and their end, so that one that was moved or
// renamed is known again without all of it being read. Empty if it cannot be read.
[[nodiscard]] std::string quick_content_id(const std::filesystem::path& file) noexcept;

} // namespace evenflow::engine
