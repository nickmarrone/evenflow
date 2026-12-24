// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/transients.hpp>
#include <evenflow/engine/waveform_overview.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

namespace evenflow::engine {

// Which files are played from the disk (DSK-1), and what reads them.
struct FromDisk {
    std::shared_ptr<DiskReader> reader{}; // null: none are
    double longer_than = 60.0;            // seconds
};

// The cache of decoded audio and of waveform overviews (AUD-3), in a folder
// outside any Project, keyed by the SHA-256 of the file's bytes. The same
// content is found again whatever its name or place, and a changed file is a
// new entry.
//
// Evenflow never writes beside the file it imports: all it writes goes under
// the cache folder, each entry under a temporary name first and then renamed,
// so a reader never sees part of one. The cache is best effort: an entry that
// cannot be written is skipped, one that is damaged or from another version
// is decoded again and replaced. Several processes may share a folder.
//
// Does I/O and allocates: never use it on the audio thread.
class DecodeCache {
public:
    // The cache is kept in `folder`, created when first written to. Tests
    // pass their own; the application uses default_folder().
    explicit DecodeCache(std::filesystem::path folder);

    // The user's cache folder for Evenflow: $XDG_CACHE_HOME/evenflow or
    // ~/.cache/evenflow on Linux, ~/Library/Caches/Evenflow on macOS,
    // %LOCALAPPDATA%\Evenflow\Cache on Windows; the system's temporary folder
    // if the user has none.
    [[nodiscard]] static std::filesystem::path default_folder();

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return folder_; }

    // The SHA-256 of the file's bytes as 64 lowercase hex digits. Throws
    // AudioFileError if the file cannot be read.
    [[nodiscard]] static std::string content_hash(const std::filesystem::path& file);

    // The audio of `file`, as read_audio_file() returns it. A compressed file
    // (FLAC, Ogg Vorbis, MP3) is decoded once: the decoded audio is stored in
    // the cache, and the next load of the same content, from any path, reads
    // that. WAV and AIFF are read directly.
    [[nodiscard]] AudioData load(const std::filesystem::path& file) const;

    // The same, but a file that is long enough is not read whole: it is played from the disk.
    // A long file of another format than WAV is played from its decoded copy (DSK-4), which is
    // made the first time; if it cannot be kept, the audio is in memory after all.
    [[nodiscard]] std::shared_ptr<const AudioData> open(const std::filesystem::path& file,
                                                        const FromDisk& from_disk) const;

    // content_hash(), but remembered for a file with the same path, size and time of change, so
    // that a long file is not read whole each time a Project is opened (TLN-13).
    [[nodiscard]] std::string known_hash(const std::filesystem::path& file) const;

    // Fills `overview` from the entry for the content `hash`. Returns false,
    // changing nothing, if there is none (or it does not fit the overview).
    [[nodiscard]] bool load_overview(const std::string& hash, WaveformOverview& overview) const;

    // Stores a complete overview under `hash`; does nothing if it cannot.
    void store_overview(const std::string& hash, const WaveformOverview& overview) const noexcept;
    // The same for its transients (AUD-51).
    [[nodiscard]] bool load_transients(const std::string& hash, FoundTransients& transients) const;
    void store_transients(const std::string& hash, const FoundTransients& transients) const noexcept;

private:
    // Decodes the file `bytes` of the content `hash`, or takes it from the cache.
    [[nodiscard]] AudioData decoded(const std::filesystem::path& file, AudioFileKind kind,
                                    std::span<const std::uint8_t> bytes,
                                    const std::string& hash) const;

    std::filesystem::path folder_;
};

} // namespace evenflow::engine
