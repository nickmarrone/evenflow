// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/scope_feed.hpp>

#include <algorithm>

namespace evenflow::engine {

ScopeFeed::ScopeFeed()
{
    for (std::vector<float>& ring : samples_) {
        ring.assign(capacity, 0.0F);
    }
}

bool ScopeFeed::begin(const ScopeHead& head) noexcept EVENFLOW_REALTIME
{
    head_ = head;
    head_.frame = frames_;
    head_.at = written_;
    frames_ += head.frames;
    return written_ + head.frames - read_.load(std::memory_order_acquire) <= capacity;
}

void ScopeFeed::write(std::size_t trace, std::span<const double> volts) noexcept EVENFLOW_REALTIME
{
    head_.there[trace] = true;
    std::vector<float>& ring = samples_[trace];
    const std::size_t count = std::min<std::size_t>(volts.size(), head_.frames);
    for (std::size_t n = 0; n < count; ++n) {
        ring[(head_.at + n) % capacity] = static_cast<float>(volts[n]);
    }
}

void ScopeFeed::send() noexcept EVENFLOW_REALTIME
{
    if (heads_.try_push(head_)) {
        written_ += head_.frames;
    }
}

bool ScopeFeed::read(ScopePart& into)
{
    const std::optional<ScopeHead> head = heads_.try_pop();
    if (!head) {
        return false;
    }
    into.frame = head->frame;
    into.frames = head->frames;
    into.number = head->number;
    into.sample_rate = head->sample_rate;
    into.tick = head->tick;
    into.ticks_per_frame = head->ticks_per_frame;
    into.playing = head->playing;
    for (std::size_t trace = 0; trace < scope_traces; ++trace) {
        into.volts[trace].clear();
        for (std::size_t n = 0; head->there[trace] && n < head->frames; ++n) {
            into.volts[trace].push_back(samples_[trace][(head->at + n) % capacity]);
        }
    }
    read_.store(head->at + head->frames, std::memory_order_release);
    return true;
}

} // namespace evenflow::engine
