// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A track's Send to a Return, in the render graph (SEND-2).
//
// A Send that is at -inf and that nothing modulates is not compiled at all
// (SEND-7): the Engine compiles a new graph when one is turned up from there.
//
// The Return that takes the Sends in renders them, with its own sound (add_to()),
// so each is rendered by one thread. It takes the track's sound where its chain
// ends, as that was rendered in an earlier stage (TrackBlock), and makes it as late
// as all that goes into the Return (LAT-4). Then come the gains: the Send's level,
// and the track's strip, or for a pre-fader Send only what mute and solo do to it
// (SEND-4, SEND-5). Those answer at once, as they do on the track's way to Main.

#include <evenflow/engine/delay_line.hpp>
#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>

#include <atomic>
#include <cstddef>
#include <vector>

namespace evenflow::engine {

struct TrackNode;

struct SendNode {
    TrackId to{};
    // Its sound would go round: it is not sent.
    bool closes_loop = false;
    // Set by the UI thread at any time (RenderGraph::set_mixer()).
    std::atomic<double> gain{0.0};
    std::atomic<bool> pre_fader{false};
    // Its level, among the DestinationValues of its graph.
    const DestinationValues* values = nullptr;
    DestinationValues::Index level = 0;

    // What goes on across an edit (RT-2).
    struct Playing {
        GainRamp pre;   // 1 while it is pre-fader, 0 while it is post-fader
        GainRamp share; // how much of it an edit has let in, or left
    };
    Playing playing;
    DelayLine<2> delay;
    // It goes on in a newer graph.
    bool gone_on = false;
    // An edit took it away: here it fades out.
    bool leaving = false;

    // Its way, made with those of the mix (connect_mix()): null while it has none.
    // It can lead from one graph to another while an edit fades.
    const TrackNode* from = nullptr;
    TrackNode* into = nullptr;
    SendNode* next = nullptr; // the next one into the same Return

    // Scratch for the block, each at least as long as the longest one.
    std::vector<double> left;
    std::vector<double> right;

    // Audio thread, once what it comes from has rendered: whether it brings a sound.
    [[nodiscard]] bool sounds() const noexcept EVENFLOW_REALTIME;
    // Adds what it brings to `to_left` and `to_right`. A change between pre- and
    // post-fader, or of its delay, fades over `fade_frames` frames.
    void add_to(double* to_left, double* to_right, std::size_t frames,
                std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Moves on as that does, while it brings no sound.
    void skip(std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;

    // Audio thread: goes on from the same Send in the graph being replaced.
    void take_over_from(SendNode& old) noexcept EVENFLOW_REALTIME;
    // Audio thread: an edit added it to a track that plays on, so it fades in.
    void come_in() noexcept EVENFLOW_REALTIME { playing.share.set_target(0.0, 0); }
    void leave(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Whether an edit took it away and nothing is left of it.
    [[nodiscard]] bool has_left() const noexcept EVENFLOW_REALTIME
    {
        return leaving && playing.share.settled();
    }

private:
    void aim(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
};

} // namespace evenflow::engine
