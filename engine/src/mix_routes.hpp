// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Which sound goes into which sum: every track's into the Group it is in, into
// Main (GRP-1), into an Audio Track or into a hardware output (TRK-20), by its Sends
// into Returns (SEND-1), and from its tap points into the Audio Tracks that take it in
// (TRK-23) and the Devices that listen to it (SIDE-1), across all the graphs that sound.
//
// What a sum takes in must be rendered before it, so the tracks render in
// stages: those that take nothing in first, then each Group, Return and
// Audio Track with an input one stage after the last of what goes into it. Those of one stage do not depend on each other, and
// so render at the same time (RT-3). A Send that closes a loop brings what went into
// it a block earlier (SEND-6), so it asks for no order.
//
// The routes between the tracks of one graph are made when it is compiled. While
// an edit fades out (RT-2) they also lead from one graph to another, and are made
// again for each block:
//  - a track that the edit removed goes on into the Group it was in, which is now
//    in the graph in play;
//  - a track that it moved to another Group fades from the old one to the new one
//    (TrackPlaying::moved), and the old one may be in a graph being replaced;
//  - a Send that it took away fades out in the graph being replaced, fed by the
//    track where it plays now; and what still goes into a Return that it took away
//    does so there.

#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <span>

namespace evenflow::engine {

class Chain;
class RenderGraph;
struct SendNode;
struct MixPlace;
struct TrackNode;

// One track's way into a sum, as an entry in the list of what that takes in.
struct MixRoute {
    const TrackNode* from = nullptr;
    MixPlace* to = nullptr; // a track's, Main's or a hardware output's; null if none
    const MixRoute* next = nullptr;
};

// A node's place in the mix.
struct MixPlace {
    // The track whose place it is: null if Main's or a hardware output's.
    TrackNode* track = nullptr;
    // Its ways out: where its sound goes, and where it went until an edit moved it.
    MixRoute output;
    MixRoute former_output;
    // The outputs it takes in, unless it is a Return, in the order they
    // are summed: the tracks' order, then that of the graphs being replaced.
    const MixRoute* first_input = nullptr;
    MixRoute* last_input = nullptr;
    // The Sends that a Return takes in, or what an Audio Track takes in at a tap point.
    SendNode* first_send = nullptr;
    SendNode* last_send = nullptr;
    // What the Devices of its chain listen to.
    SendNode* first_sidechain = nullptr;
    SendNode* last_sidechain = nullptr;
    // Something takes its sound before its effects.
    bool dry_taken = false;
    // When it renders: 0 for a track that takes nothing in.
    std::size_t stage = 0;
    // Main's and the hardware outputs': they are summed after all the stages.
    bool last = false;
};

// Makes the routes between the tracks of `graphs`: first the one in play, whose
// Main they all end in, then those being replaced. Returns how many stages there
// are. What an edit took away and can only stop is smoothed over `fade_frames`.
[[nodiscard]] std::size_t connect_mix(std::span<RenderGraph* const> graphs,
                                      std::size_t fade_frames) noexcept EVENFLOW_REALTIME;

// Whether anything that goes into `into`, a track's place, made a sound in this block.
[[nodiscard]] bool takes_in_sound(const MixPlace& into) noexcept EVENFLOW_REALTIME;
// Puts what the Devices of `chain`, whose place `into` is, listen to where they take it
// (Chain::side()), or moves on as that does while none of it sounds.
void fill_sides(const MixPlace& into, Chain& chain, std::size_t frames,
                std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
void skip_sides(const MixPlace& into, std::size_t frames, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME;
// Adds all that goes into `into` to `left` and `right`, after each one's strip, in
// 64 bits (SIG-4).
void add_inputs(const MixPlace& into, double* left, double* right, std::size_t frames) noexcept
    EVENFLOW_REALTIME;

} // namespace evenflow::engine
