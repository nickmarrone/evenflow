// SPDX-License-Identifier: AGPL-3.0-or-later

#include "send_node.hpp"

#include "render_graph.hpp"

#include <algorithm>

namespace evenflow::engine {

bool SendNode::sounds() const noexcept EVENFLOW_REALTIME
{
    return from->block.sounds || !delay.drained();
}

void SendNode::aim(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    playing.pre.set_target(pre_fader.load(std::memory_order_relaxed) ? 1.0 : 0.0, fade_frames);
    playing.share.set_target(leaving ? 0.0 : 1.0, fade_frames);
}

void SendNode::skip(std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    aim(fade_frames);
    playing.pre.advance(frames);
    playing.share.advance(frames);
    delay.skip(frames);
}

void SendNode::add_to(double* to_left, double* to_right, std::size_t frames,
                      std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    if (!sounds()) {
        skip(frames, fade_frames);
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
    delay.process({left.data(), right.data()}, frames, fade_frames);

    aim(fade_frames);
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

void SendNode::take_over_from(SendNode& old) noexcept EVENFLOW_REALTIME
{
    playing = old.playing;
    delay.take_over_from(old.delay);
    old.gone_on = true;
}

void SendNode::leave(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    leaving = true;
    playing.share.set_target(0.0, fade_frames);
}

} // namespace evenflow::engine
