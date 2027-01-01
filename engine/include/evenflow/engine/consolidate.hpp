// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// One clip that sounds as several do (TED-9), worked out on values: whoever has the Project puts
// it in their place with Project::place_clip().

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/timeline_export.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::engine {

// A part of a track's Timeline, `to` after `from`.
struct TrackSpan {
    TrackId track{};
    Tick from = 0;
    Tick to = 0;
    friend bool operator==(const TrackSpan&, const TrackSpan&) = default;
};

// The part of a track that these clips of it are in, from the first to the last, with the
// crossfades at its ends. None if none of them is there.
[[nodiscard]] std::optional<TrackSpan> span_of(const Project& project, TrackId track,
                                               const std::vector<ClipId>& clips);
// The clips that are in the part, if only with a piece of them.
[[nodiscard]] std::vector<TimelineClip> clips_in(const Project& project, const TrackSpan& span);

// The Anchors of a file at `rate` with that part of the song from its first frame on: it plays
// directly where the tempo is what it was and does not ramp (AUD-32).
[[nodiscard]] std::vector<Anchor> anchors_of_part(const TempoMap& song, Tick from, Tick to,
                                                  std::uint32_t rate, std::size_t frames);

// Of a MIDI Track: a clip with the notes that are heard there. One that began before the part
// and still sounds begins with it.
[[nodiscard]] TimelineClip consolidated_notes(const Project& project, const TrackSpan& span);

// Of an Audio Track: a Project with nothing but its clips, whose export with these settings is
// what they put out before the chain, as 32-bit float.
struct ConsolidatingRender {
    Project project;
    ExportSettings settings;
};
[[nodiscard]] ConsolidatingRender render_of(const Project& project, const TrackSpan& span,
                                            const std::filesystem::path& file,
                                            std::uint32_t sample_rate, std::uint32_t block_frames);
// The clip that plays that file, which is brought into the Project. It plays it directly
// (AUD-32) where the tempo is what it is now and does not ramp. Throws what
// Project::read_audio_clip() does.
[[nodiscard]] TimelineClip consolidated_audio(Project& project, const TrackSpan& span,
                                              const std::filesystem::path& file);

} // namespace evenflow::engine
