// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Bounce (BNC-1): audio clips of clips, as they sound through their track. Whoever has the
// Project renders the jobs, one after the other, and gives their parts to put_bounced().

#include <evenflow/engine/consolidate.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/timeline_export.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::engine {

// Where the sound of the track is taken (BNC-2), as at the tap points of TRK-24.
enum class BounceTap : std::uint8_t { before_effects, after_effects, after_strip };

struct BounceSettings {
    BounceTap tap = BounceTap::after_effects;
    // Where the clips were, in place of them, or on a new track after theirs.
    bool in_place = false;
    // What is chosen on the Timeline of a track becomes one clip, and not one for each.
    bool as_one = false;
    // Without it a clip ends where it ended. A loop has it in its beginning.
    bool tail = true;
    // Of a looped clip in a Slot the first time round, which no tail runs into (BNC-4).
    bool first_pass = false;
    std::uint32_t sample_rate = 48'000;
    std::uint32_t block_frames = 512;
    double most_tail = 30.0; // seconds
};

struct BounceChoice {
    std::vector<TrackSpan> spans; // of Timelines, at most one of a track
    std::vector<ClipId> in_slots;
};
// All clips of the track.
[[nodiscard]] BounceChoice all_clips_of(const Project& project, TrackId track);

// What was rendered into a file: a part of a Timeline, or a clip of a Slot.
struct BouncedPart {
    std::filesystem::path file;
    TrackSpan span; // of a clip in a Slot its track, and nothing else
    std::optional<ClipId> in_slot{};
    Tick length = 0;                // of that clip, as rendered
    std::optional<Tick> loop_begin; // where it goes round from: its second pass
    Tick before_loop = 0;           // what its first pass has before its loop
};
struct BounceJob {
    Project project;
    ExportSettings settings;
    BouncedPart part;
};

// Why that cannot be bounced, for the user; empty if it can.
[[nodiscard]] std::string bounce_refusal(const Project& project, const BounceChoice& choice,
                                         const BounceSettings& settings);

// The files go into `media` in the Project's folder, under names that nothing has yet. Throws
// std::invalid_argument for what bounce_refusal() refuses.
[[nodiscard]] std::vector<BounceJob> bounce_plan(const Project& project,
                                                 const BounceChoice& choice,
                                                 const BounceSettings& settings);

// Puts the clips where they belong, once all of them are rendered, and returns their ids. In
// place the Devices they went through go, and a MIDI Track becomes an Audio Track.
std::vector<ClipId> put_bounced(Project& project, const std::vector<BouncedPart>& parts,
                                const BounceSettings& settings);

} // namespace evenflow::engine
