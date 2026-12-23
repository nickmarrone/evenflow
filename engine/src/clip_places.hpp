// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Where in the clip that plays a Track is, on every frame, for what goes along with it (CLA-2).

#include <evenflow/engine/automation_player.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/transport.hpp>

#include <cstddef>
#include <optional>
#include <span>

namespace evenflow::engine {

struct Into;
struct TrackClips;
class ClipPlayer;

// Goes by what is decided for a block before any of it is rendered, and is set right by what the
// players came to after the block before.
//
// Audio thread only. Trivially copyable, as the ClipPlayer that it is a part of.
class ClipPlaces {
public:
    // The most parts that the frames of one call have: a clip that starts may end between.
    static constexpr std::size_t most_parts = 100;

    // The clip playing goes on from there on the block's first frame, which is `by` further, or
    // with a minus less far, by the same measure.
    void nudge(const Into& into, double by) noexcept EVENFLOW_REALTIME;
    // The `frames` frames from `first` of the block, which come one after the other. Of a run of
    // the Timeline each part is of the clip that is there.
    [[nodiscard]] std::span<const ClipPart>
    parts(const ClipPlayer& player, const TransportBlock& block, const TrackClips& clips,
          std::size_t first, std::size_t frames, double seconds_per_frame,
          std::span<ClipPart> into) noexcept EVENFLOW_REALTIME;

private:
    struct Nudge {
        double ticks = 0.0;
        std::size_t frames = 0;
        double by = 0.0;
    };

    ClipId clip_{}; // that plays, in a Slot or not
    double place_ = 0.0;
    double since_ = 0.0;
    bool over_ = false; // it has come to its end
    bool starts_ = false; // it is not where the frame before was on its way to
    std::optional<Nudge> nudged_{};
    std::size_t next_change_ = 0;
};

} // namespace evenflow::engine
