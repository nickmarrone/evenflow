// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The recordings of a Project that its saved document may not name yet (REC-34, PRJ-50). They
// stand in a file beside the recovery copy from the moment they are begun until the Project is
// saved or its changes are given up, so that after a crash each file is found, with the place
// where it was played, whichever document the user opens.

#include <evenflow/engine/musical_time.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::engine {

struct ListedRecording {
    std::filesystem::path file{}; // relative to the Project's folder
    std::string track{};          // its name then
    Tick at = 0;                  // where in the song it was played
    std::uint64_t frame = 0;      // of the file, that is there
    Tempo tempo{};                // there
    friend bool operator==(const ListedRecording&, const ListedRecording&) = default;
};

[[nodiscard]] std::filesystem::path recording_list_path(const std::filesystem::path& project_folder);

// Those listed in the Project's folder; none if there is no list, or it cannot be read. Only
// files of its media folder.
[[nodiscard]] std::vector<ListedRecording>
read_recording_list(const std::filesystem::path& project_folder);

// Writes the list, or removes it if there are none. Throws std::filesystem::filesystem_error if
// it cannot.
void write_recording_list(const std::filesystem::path& project_folder,
                          const std::vector<ListedRecording>& recordings);

// Has the head of a file of SoundRecorder's say how much sound there is, if a crash kept it
// from being finished (PRJ-50). Returns how long that is, in seconds; none for a file that is
// not one of these, which is left as it is, or cannot be read or written.
[[nodiscard]] std::optional<double> mend_recording(const std::filesystem::path& file);

} // namespace evenflow::engine
