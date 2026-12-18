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
// (SEND-4, SEND-5). Those answer at once, as they do on the track's way to Main. But
// what modulates the strip has to meet the sound where each of them takes it, and the
// sound can be there at another time than on that way: so a Send works the strip's
// gains out for itself, from readings of the strip's Destinations in its own time.
//
// Where Sends would lead round in a circle, one of them closes the loop: what it
// brings went through all of this one block of the audio device before (SEND-6,
// LAT-5). Once all tracks have rendered, close_loop() puts it into a LoopDelay, from
// which add_to() takes it in the next block. A loop that grows without end would in
// time put out what is not finite, so one that got too loud begins anew from silence
// (SIG-5).
//
// What an Audio Track takes in from another track (TRK-23) comes to it in the same way:
// it is held here, with the track it is taken from, as a Send with no level whose
// `to` is that Audio Track. It takes the sound at a tap point (TRK-24), before the strip
// without what a mute does, and never closes a loop (TRK-27). Or it takes a further output
// of a plugin in that track's chain (PLG-60), which the chain keeps for it.
//
// What a plugin of a track's chain, or of Main's, listens to (SIDE-1) comes to it as one
// more kind: at a tap point too, with a gain of its own, as late as the sound that
// reaches that plugin. It goes into the buffers that the chain has for it (Chain::side()).
// It may close a loop, as a Send does (SIDE-5), and solo leaves it as it is (MIX-12).

#include <evenflow/engine/delay_line.hpp>
#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>

#include "chain.hpp"
#include "loop_delay.hpp"
#include "strip_gains.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace evenflow::engine {

struct MixPlace;
struct TrackNode;

// Smooths a sound that stops dead: from where it was, down to silence (RT-2).
class StepFade {
public:
    // The sound was last at `left` and `right`. What still fades goes on from there.
    void begin(double left, double right, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
    {
        left_ = left;
        right_ = right;
        share_.set_target(1.0, 0);
        share_.set_target(0.0, fade_frames);
    }
    [[nodiscard]] bool over() const noexcept EVENFLOW_REALTIME { return share_.settled(); }
    void add_to(double* left, double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
    {
        for (std::size_t n = 0; n < frames && !over(); ++n) {
            const double share = share_.next();
            left[n] += share * left_;
            right[n] += share * right_;
        }
    }

private:
    double left_ = 0.0;
    double right_ = 0.0;
    GainRamp share_;
};

struct SendNode {
    // 300 dB: a level in a loop above this counts as infinite (SIG-5). An effect can
    // still square it without reaching the end of what a float holds.
    static constexpr double loudest_in_loop = 1e15;

    enum class Kind : std::uint8_t {
        send,
        input,     // what an Audio Track takes in
        sidechain, // what a Device listens to
    };

    Kind kind = Kind::send;
    // The Return, the Audio Track, or the track of the Device: main_track if Main's.
    TrackId to{};
    TrackNode* target = nullptr; // it, in the same graph; null for Main
    DeviceId listener{};         // that Device
    // Where an input or a sidechain is taken.
    TapPoint tap = TapPoint::after_effects;
    // Or the further output of a plugin of that track (PLG-60), whatever `tap` is.
    std::optional<PluginOutput> output;
    // Its sound would go round within a block, so it comes a block later (SEND-6).
    bool closes_loop = false;
    // Set by the UI thread at any time (RenderGraph::set_mixer()). The gain is a Send's
    // level, or a sidechain's (SIDE-3).
    std::atomic<double> gain{0.0};
    std::atomic<bool> pre_fader{false};
    // Its level, among the DestinationValues of its graph.
    const DestinationValues* values = nullptr;
    DestinationValues::Index level = 0;
    // The volume, pan and mute of the track it comes from, in this Send's time.
    std::array<DestinationValues::Index, 3> strip_readings{};
    StripGains strip;
    // Whether solo lets what it brings through (RenderGraph::follow_solo()).
    bool open = true;

    // What goes on across an edit (RT-2).
    struct Playing {
        GainRamp pre;   // 1 while it is pre-fader, 0 while it is post-fader
        GainRamp share; // how much of it an edit has let in, or left
        GainRamp trim;  // the gain of a sidechain: 1 for the others
        // The same of what comes out of the loop's delay: an edit that takes it away
        // does so there, as what goes in would still be heard a block later.
        GainRamp late_share;
        // It came in, and the sound it is to bring is still held back (LAT-4): it
        // fades in once there is some.
        bool waits = false;
        // The last frame it brought, and what is left of that where it had to stop.
        double last_left = 0.0;
        double last_right = 0.0;
        StepFade stopped;
    };
    Playing playing;
    DelayLine<2> delay;
    LoopDelay loop; // in use where it closes one
    bool broken = false; // the loop was too loud when it was last closed (SIG-5)
    bool untold = false; // so it was, and take_broken() has not told of it
    // It goes on in a newer graph.
    bool gone_on = false;
    // An edit took it away: here it fades out.
    bool leaving = false;
    // An edit did, and what it brings cannot be rendered any more: only `stopped`
    // fades.
    bool cut = false;

    // Its way, made with those of the mix (connect_mix()): null while it has none.
    // It can lead from one graph to another while an edit fades.
    const TrackNode* from = nullptr;
    MixPlace* into = nullptr;
    SendNode* next = nullptr; // the next one of those into the same place

    // Scratch for the block, each at least as long as the longest one.
    std::vector<double> left;
    std::vector<double> right;

    // Scratch for what goes into the loop's delay, of the same length.
    std::vector<double> late_left;
    std::vector<double> late_right;

    // Whether it is heard through the strip of the track it comes from: any Send is, as
    // even a pre-fader one is muted with it, but not what is taken in before the strip.
    [[nodiscard]] bool uses_strip() const noexcept EVENFLOW_REALTIME
    {
        return kind == Kind::send || (!output && tap == TapPoint::after_strip);
    }
    // Whether it takes the sound before the effects.
    [[nodiscard]] bool is_dry() const noexcept EVENFLOW_REALTIME
    {
        return kind != Kind::send && !output && tap == TapPoint::before_effects;
    }
    // Whether a Device listens to what goes into its own chain, which is there before the
    // chain plays.
    [[nodiscard]] bool hears_own_input() const noexcept EVENFLOW_REALTIME;
    // Whether both are the same way out of their track, each in its own graph.
    [[nodiscard]] bool same_way(const SendNode& other) const noexcept EVENFLOW_REALTIME
    {
        return to == other.to && kind == other.kind && listener == other.listener
               && tap == other.tap && output == other.output;
    }
    // UI thread: how late the sound is where it takes it, by what the plugins of that
    // track report, or by what those that run add (Chain).
    [[nodiscard]] std::size_t reported_tap(const TrackNode& track) const noexcept;
    [[nodiscard]] std::size_t running_tap(const TrackNode& track) const noexcept;

    // UI thread: makes room for blocks of at most `frames` frames, on a device whose
    // blocks have `device_frames`.
    void reserve_block(std::size_t frames, std::size_t device_frames);
    // Forgets the sound it holds back, and what is left of one that stopped.
    void clear_delays() noexcept EVENFLOW_REALTIME;

    // Whether what it brings in a block depends on what it comes from in that block,
    // which then has to render first.
    [[nodiscard]] bool needs_source() const noexcept EVENFLOW_REALTIME
    {
        return !closes_loop && !cut;
    }
    // Audio thread, once what it comes from has rendered: whether it brings a sound.
    [[nodiscard]] bool sounds() const noexcept EVENFLOW_REALTIME;
    // Adds what it brings to `to_left` and `to_right`. A change between pre- and
    // post-fader, or of its delay, fades over `fade_frames` frames.
    void add_to(double* to_left, double* to_right, std::size_t frames,
                std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Moves on as that does, while it brings no sound.
    void skip(std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Audio thread, once every track has rendered the block: where it closes a loop,
    // takes what it is to bring a block later. Where that is too loud, it takes
    // silence and is `broken`; what else the loop's sound is in is then for the graph.
    void close_loop(std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Audio thread: whether it was broken since the last call.
    [[nodiscard]] bool take_broken() noexcept EVENFLOW_REALTIME
    {
        return std::exchange(untold, false);
    }

    // Audio thread: goes on from the same Send in the graph being replaced.
    // Where one of the two closes a loop and the other does not, the old one's sound
    // stops, smoothed, and this one's fades in.
    void take_over_from(SendNode& old, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Audio thread: an edit added it to a track that plays on, so it fades in.
    void come_in() noexcept EVENFLOW_REALTIME
    {
        playing.share.set_target(0.0, 0);
        playing.waits = true;
    }
    void leave(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Audio thread: its sound cannot fade out with what it comes from, so it stops,
    // smoothed.
    void stop(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Whether an edit took it away and nothing is left of it.
    [[nodiscard]] bool has_left() const noexcept EVENFLOW_REALTIME;

private:
    // The sound of this block where it takes it: null if there is none.
    [[nodiscard]] Chain::Sound source() const noexcept EVENFLOW_REALTIME;
    void aim(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Adds what it makes of this block's sound of the track it comes from.
    void add_block(double* to_left, double* to_right, std::size_t frames,
                   std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Moves on as that does, while there is none.
    void skip_block(std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool block_sounds() const noexcept EVENFLOW_REALTIME;
};

} // namespace evenflow::engine
