// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What Freeze and Bounce share: rendering a clip of a Slot, and the clip that plays it.

#include <evenflow/engine/project.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::engine {

// Whether anything is heard of it.
[[nodiscard]] bool can_play(const AnyClip& clip);

// `folder`/`name`.wav, with the first number after it that no file has, nor one of `taken`.
[[nodiscard]] std::filesystem::path
free_name(const std::filesystem::path& folder, const std::string& name,
          const std::vector<std::filesystem::path>& taken);

// The Project for launching one clip of its Grid after the other: it stands at the tempo that it
// begins with, without a Timeline, and a clip starts at once.
[[nodiscard]] Project grid_alone(const Project& project);

// How long a clip of a Slot is rendered: a looped one once, and once more with the tail of that
// in it (FRZ-3).
struct SlotLength {
    Tick length = 0;
    std::optional<Tick> loop_begin{}; // of the second time round
    Tick before_loop = 0;             // what is only in the first
};
[[nodiscard]] SlotLength slot_length(const Project& project, ClipId clip);

// `length` ticks of a file that was rendered from tick `from` on, or as long as the file is, if
// that is longer.
[[nodiscard]] Tick length_with_tail(const TempoMap& song, Tick from, Tick length,
                                    const AudioData& audio);

// Plays what was rendered of a clip that is in a Slot of the Project, its `frozen`. What it has
// for its track and its Sources goes over both passes, as it went round with it.
[[nodiscard]] AudioClip rendered_in_slot(const Project& project, const AnyClip& clip);

} // namespace evenflow::engine
