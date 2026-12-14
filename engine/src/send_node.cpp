// SPDX-License-Identifier: AGPL-3.0-or-later

#include "send_node.hpp"

#include "finite.hpp"
#include "render_graph.hpp"

#include <algorithm>

namespace evenflow::engine {

void SendNode::reserve_block(std::size_t frames, std::size_t device_frames)
{
    left.assign(frames, 0.0);
    right.assign(frames, 0.0);
    if (closes_loop) {
        late_left.assign(frames, 0.0);
        late_right.assign(frames, 0.0);
        loop.prepare(device_frames);
    }
}

void SendNode::clear_delays() noexcept EVENFLOW_REALTIME
{
    delay.clear();
    loop.clear();
    playing.last_left = 0.0;
    playing.last_right = 0.0;
    playing.stopped = {};
}

bool SendNode::block_sounds() const noexcept EVENFLOW_REALTIME
{
    return from->block.sounds || !delay.drained();
}

bool SendNode::sounds() const noexcept EVENFLOW_REALTIME
{
    return !playing.stopped.over() || (closes_loop ? !loop.drained() : !cut && block_sounds());
}

void SendNode::aim(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    playing.pre.set_target(pre_fader.load(std::memory_order_relaxed) ? 1.0 : 0.0, fade_frames);
    playing.waits = playing.waits && !delay.filled();
    const bool there = !playing.waits && (closes_loop || !leaving);
    playing.share.set_target(there ? 1.0 : 0.0, fade_frames);
}

void SendNode::skip(std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    playing.last_left = 0.0;
    playing.last_right = 0.0;
    if (closes_loop) {
        playing.late_share.set_target(leaving ? 0.0 : 1.0, fade_frames);
        playing.late_share.advance(frames);
    } else if (!cut) {
        skip_block(frames, fade_frames);
    }
}

void SendNode::add_to(double* to_left, double* to_right, std::size_t frames,
                      std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    if (!sounds()) {
        skip(frames, fade_frames);
        return;
    }
    const double left_before = to_left[frames - 1];
    const double right_before = to_right[frames - 1];
    if (closes_loop) {
        GainRamp& share = playing.late_share;
        share.set_target(leaving ? 0.0 : 1.0, fade_frames);
        loop.read(frames, [&](std::size_t n, double late_l, double late_r) noexcept
                              EVENFLOW_REALTIME {
            const double by = share.next();
            to_left[n] += by * late_l;
            to_right[n] += by * late_r;
        });
    } else if (!cut) {
        add_block(to_left, to_right, frames, fade_frames);
    }
    playing.stopped.add_to(to_left, to_right, frames);
    playing.last_left = to_left[frames - 1] - left_before;
    playing.last_right = to_right[frames - 1] - right_before;
}

void SendNode::close_loop(std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    broken = false;
    if (!closes_loop || from == nullptr) {
        return;
    }
    if (!block_sounds() && loop.drained()) {
        skip_block(frames, fade_frames);
        loop.skip(frames);
        return;
    }
    std::fill_n(late_left.data(), frames, 0.0);
    std::fill_n(late_right.data(), frames, 0.0);
    add_block(late_left.data(), late_right.data(), frames, fade_frames);
    broken = !all_within(late_left.data(), frames, loudest_in_loop)
             || !all_within(late_right.data(), frames, loudest_in_loop);
    if (broken) {
        untold = true;
        std::fill_n(late_left.data(), frames, 0.0);
        std::fill_n(late_right.data(), frames, 0.0);
    }
    loop.write(late_left.data(), late_right.data(), frames);
}

void SendNode::skip_block(std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    aim(fade_frames);
    playing.pre.advance(frames);
    playing.share.advance(frames);
    delay.skip(frames);
}

void SendNode::add_block(double* to_left, double* to_right, std::size_t frames,
                         std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    if (!block_sounds()) {
        skip_block(frames, fade_frames);
        return;
    }
    const TrackBlock& block = from->block;
    if (block.sounds) {
        std::copy_n(block.tap_left, frames, left.data());
        std::copy_n(block.tap_right, frames, right.data());
    } else {
        std::fill_n(left.data(), frames, 0.0);
        std::fill_n(right.data(), frames, 0.0);
    }
    aim(fade_frames); // by what the delay has heard before this block
    delay.process({left.data(), right.data()}, frames, fade_frames);

    GainRamp& pre = playing.pre;
    GainRamp& share = playing.share;
    if (block.strip == TrackBlock::Strip::silent) {
        pre.advance(frames);
        share.advance(frames);
        return;
    }
    const DestinationBlock sent = values->at(level);
    if (sent.steady && pre.settled() && share.settled()
        && block.strip == TrackBlock::Strip::steady) {
        const bool before = pre.value() == 1.0;
        const double by = sent.value * share.value();
        const double left_gain = by * (before ? block.audible : block.left_gain);
        const double right_gain = by * (before ? block.audible : block.right_gain);
        for (std::size_t n = 0; n < frames; ++n) {
            to_left[n] += left_gain * left[n];
            to_right[n] += right_gain * right[n];
        }
        return;
    }
    const bool steady = block.strip == TrackBlock::Strip::steady;
    for (std::size_t n = 0; n < frames; ++n) {
        const double by = sent.at(n) * share.next();
        const double part = pre.next();
        const double audible = block.audible_moves ? block.audibles[n] : block.audible;
        const double left_strip = steady ? block.left_gain : block.left_gains[n];
        const double right_strip = steady ? block.right_gain : block.right_gains[n];
        to_left[n] += by * (part * audible + (1.0 - part) * left_strip) * left[n];
        to_right[n] += by * (part * audible + (1.0 - part) * right_strip) * right[n];
    }
}

void SendNode::take_over_from(SendNode& old, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    playing = old.playing;
    delay.take_over_from(old.delay);
    if (closes_loop && old.closes_loop) {
        loop.take_over_from(old.loop);
    } else if (closes_loop != old.closes_loop) {
        playing.stopped.begin(playing.last_left, playing.last_right, fade_frames);
        come_in();
    }
    old.gone_on = true;
}

void SendNode::leave(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    leaving = true;
    (closes_loop ? playing.late_share : playing.share).set_target(0.0, fade_frames);
}

void SendNode::stop(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    cut = true;
    playing.stopped.begin(playing.last_left, playing.last_right, fade_frames);
}

bool SendNode::has_left() const noexcept EVENFLOW_REALTIME
{
    return leaving && playing.stopped.over()
           && (cut || (closes_loop ? playing.late_share : playing.share).settled());
}

} // namespace evenflow::engine
