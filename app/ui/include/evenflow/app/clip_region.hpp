// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/tempo_map.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace evenflow::app::clip_region {

// The part of a clip that plays and its loop (AUD-40, AUD-41, MID-10), in
// whole units of one kind: ticks for a stretched audio clip or a MIDI clip,
// frames of the file for an unstretched audio clip. The rules do not care
// which; the text functions below say the units to the user.
//
// The engine throws std::invalid_argument for a region or loop that makes no
// sense. These functions decide first, so the model never asks for one: an
// edit is refused with a message, or clamped where the user clearly meant
// "as far as it goes".
struct Region {
    std::int64_t start = 0;
    // Empty: up to `limit`.
    std::optional<std::int64_t> end{};
    // Where the clip's material ends: the clip's length, or where the file's
    // audio ends. Nothing plays past it.
    std::int64_t limit = 0;
    bool loop = false;
    // Empty: the loop starts at `start`.
    std::optional<std::int64_t> loop_start{};
    // Empty: the loop runs to the end of the region.
    std::optional<std::int64_t> loop_length{};

    [[nodiscard]] std::int64_t end_or_limit() const noexcept { return end.value_or(limit); }
    [[nodiscard]] std::int64_t loop_begin() const noexcept { return loop_start.value_or(start); }
    [[nodiscard]] std::int64_t loop_span() const noexcept
    {
        return loop_length.value_or(end_or_limit() - loop_begin());
    }

    friend bool operator==(const Region&, const Region&) noexcept = default;
};

// What an edit comes to: the new region, or none, with a message for the
// user saying why the edit was refused. `message` can also say what a
// clamped edit did, beside a region.
struct Outcome {
    std::optional<Region> region;
    std::string message;
};

// Whether `region` can be handed to the engine as it is: a start before the
// end, an end inside the material, and a loop that starts inside the region
// and lasts longer than nothing.
[[nodiscard]] bool valid(const Region& region) noexcept;

// Brings the loop back inside the region after the region moved: a loop start
// before the clip's start moves to it, one at or past the end resets the loop
// to the whole region, and a loop running past the end stops there.
[[nodiscard]] Region normalised(Region region) noexcept;

// The edits. Each returns the region as it ends up, never an invalid one.
[[nodiscard]] Outcome set_start(const Region& region, std::int64_t start);
[[nodiscard]] Outcome set_end(const Region& region, std::int64_t end);
[[nodiscard]] Outcome set_loop_start(const Region& region, std::int64_t loop_start);
[[nodiscard]] Outcome set_loop_length(const Region& region, std::int64_t loop_length);
// What can be dragged of it: an edge, or the loop as it is, by where that begins.
enum class Edge : std::uint8_t { start, end, loop_start, loop_end, loop };
// `region` with that edge at `to`, or as near as it can be: the loop stays within the start and
// the end, and both last `least` or longer, if they did. The loop's other end stays.
[[nodiscard]] Region dragged(Region region, Edge edge, std::int64_t to,
                             std::int64_t least = 1) noexcept;
// Back to the whole clip, loop included (the loop's on/off stays).
[[nodiscard]] Region whole(Region region) noexcept;

// ---- Text -------------------------------------------------------------------

// A position in a stretched or MIDI clip, as a musician reads it: bar and beat
// counted from 1 at the clip's start, as the transport shows them ("1.1" is
// the start, "3.2" the second beat of the third bar). Ticks into the beat
// follow when there are any ("3.2.20160").
[[nodiscard]] std::string format_position(engine::Tick tick, const engine::TimeSignature& signature);
// The same of a place in the song, whose bars can change (TMP-8).
[[nodiscard]] std::string format_position(engine::Tick tick, const engine::TempoMap& song);
[[nodiscard]] std::optional<engine::Tick> parse_position(std::string_view text,
                                                         const engine::TempoMap& song);
// Accepts what format_position() writes, "3" for a bar, and a beat past the
// bar's last ("1.5" in 4/4 is "2.1"). Nothing for anything else, or for a
// position before the start of the clip (a bar or beat of 0).
[[nodiscard]] std::optional<engine::Tick> parse_position(std::string_view text,
                                                         const engine::TimeSignature& signature);

// A length in a stretched or MIDI clip: "2 bars", "1 bar 2 beats", "1.5 beats",
// "20160 ticks". Every part is optional but one.
[[nodiscard]] std::string format_length(engine::Tick ticks, const engine::TimeSignature& signature);
// Accepts that, with or without the plural, parts in any order, and a bare
// number as beats. Nothing for anything else or for a negative length.
[[nodiscard]] std::optional<engine::Tick> parse_length(std::string_view text,
                                                       const engine::TimeSignature& signature);

// A position in an unstretched clip, in seconds into the file: "1.250 s", or
// "1:02.500" from a minute on.
[[nodiscard]] std::string format_seconds(std::int64_t frames, std::uint32_t sample_rate);
// Accepts seconds ("1.25", "1.25 s"), milliseconds ("250 ms") and "m:ss.fff",
// rounded to the nearest frame. Nothing for anything else or a negative time.
[[nodiscard]] std::optional<std::int64_t> parse_seconds(std::string_view text,
                                                        std::uint32_t sample_rate);

} // namespace evenflow::app::clip_region
