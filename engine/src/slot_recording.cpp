// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/slot_recording.hpp>

#include "audio_player.hpp"

#include <evenflow/engine/audio_data.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::engine {
namespace {

// Longer than any recording, and still far from what a tick can count.
constexpr Tick far_away = Tick{1} << 52;

} // namespace

SlotRecording::SlotRecording(const Wanted& wanted, std::uint32_t sample_rate, std::uint64_t late,
                             std::size_t block)
    : wanted_(wanted), sample_rate_(sample_rate), late_(late), block_(block),
      anchors_(std::make_unique<Anchor[]>(most_anchors)), loop_end_(far_away)
{
    if (wanted.channels == 0) {
        return;
    }
    head_ = std::make_shared<AudioData>(
        sample_rate, std::vector<std::vector<float>>(
                         wanted.channels, std::vector<float>(seconds_in_memory * sample_rate)));
    const Anchor start{.sample = static_cast<std::size_t>(late)};
    plan_ = std::make_unique<StretchPlan>(
        StretchPlan{.stretchers = nullptr,
                    .map = AnchorMap({&start, 1}, 1.0, frames_per_tick(sample_rate, tempo())),
                    .end_tick = static_cast<double>(far_away),
                    .loop = true,
                    .loop_end_tick = static_cast<double>(far_away)});
    plan_->map.reserve(most_anchors);
}

SlotRecording::~SlotRecording() = default;

void SlotRecording::drop() noexcept EVENFLOW_REALTIME
{
    state_.store(State::dropped, std::memory_order_release);
}

void SlotRecording::add_anchor(Tick tick, std::uint64_t frame) noexcept EVENFLOW_REALTIME
{
    const std::size_t count = anchor_count_.load(std::memory_order_relaxed);
    const Anchor anchor{.sample = static_cast<std::size_t>(frame - from_frame() + late_),
                        .tick = tick};
    if (count == most_anchors
        || (count > 0
            && (anchors_[count - 1].tick >= tick || anchors_[count - 1].sample >= anchor.sample))) {
        return;
    }
    anchors_[count] = anchor;
    anchor_count_.store(count + 1, std::memory_order_release);
}

void SlotRecording::begin(std::uint64_t frame, double ticks_per_frame) noexcept EVENFLOW_REALTIME
{
    speed_ = ticks_per_frame;
    bpm_.store(ticks_per_frame * 60.0 * sample_rate_ / static_cast<double>(ticks_per_quarter_note),
               std::memory_order_relaxed);
    from_frame_.store(frame, std::memory_order_release);
    add_anchor(0, frame);
    state_.store(State::records, std::memory_order_release);
}

void SlotRecording::come_to(Tick length, std::uint64_t frame) noexcept EVENFLOW_REALTIME
{
    until_frame_.store(frame, std::memory_order_release);
    length_.store(length, std::memory_order_release);
}

void SlotRecording::go_on(Tick length, std::uint64_t frame, double ticks_per_frame) noexcept
    EVENFLOW_REALTIME
{
    const bool same = std::exchange(speed_, ticks_per_frame) == ticks_per_frame;
    const std::size_t count = anchor_count_.load(std::memory_order_relaxed);
    // In a ramp each block is at another speed. Where it is over there is one too.
    const bool now = same ? owes_anchor_
                          : steady_ || length - anchors_[count - 1].tick >= anchor_step;
    if (now && count + 1 < most_anchors) { // there is one more at the end
        add_anchor(length, frame);
    }
    owes_anchor_ = !same && !now;
    steady_ = same;
}

void SlotRecording::end(Tick length, std::uint64_t frame) noexcept EVENFLOW_REALTIME
{
    come_to(length, frame);
    add_anchor(length, frame);
    loop_end_ = length;
    if (plan_ != nullptr) {
        plan_->end_tick = static_cast<double>(length);
        plan_->loop_end_tick = static_cast<double>(length);
        plan_->map.assign(anchors(), 1.0, frames_per_tick(sample_rate_, tempo()), sample_rate_);
    }
    state_.store(length > 0 ? State::ended : State::dropped, std::memory_order_release);
}

int SlotRecording::passes_late() const noexcept EVENFLOW_REALTIME
{
    const std::uint64_t frames = until_frame() - from_frame();
    if (!has_sound() || frames == 0) {
        return 0;
    }
    // A block is rendered before it is taken in, and a frame needs those around it.
    const std::uint64_t behind = late_ + 2 * block_ + 8;
    return frames >= behind ? 0 : static_cast<int>((behind - 1) / frames);
}

void SlotRecording::take(const float* left, const float* right, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    const auto at = static_cast<std::size_t>(std::min<std::uint64_t>(taken_, head_->frames()));
    const std::size_t room = std::min(frames, head_->frames() - at);
    for (std::size_t side = 0; side < head_->channel_count(); ++side) {
        const float* const from = side == 0 ? left : right;
        const std::span<float> into = head_->samples(side).subspan(at, room);
        for (std::size_t n = 0; n < room; ++n) {
            into[n] = from != nullptr && std::isfinite(from[n]) ? from[n] : 0.0F;
        }
    }
    taken_ += frames;
}

void SlotRecording::lose(std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    const std::size_t count = gap_count_.load(std::memory_order_relaxed);
    if (count < most_gaps) {
        gaps_[count] = {.frame = static_cast<std::size_t>(taken_), .lost = frames};
        gap_count_.store(count + 1, std::memory_order_release);
    }
}

} // namespace evenflow::engine
