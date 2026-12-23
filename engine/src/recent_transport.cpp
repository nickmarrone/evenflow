// SPDX-License-Identifier: AGPL-3.0-or-later

#include "recent_transport.hpp"

#include <algorithm>

namespace evenflow::engine {

void RecentTransport::add(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    const TickPosition start = block.start();
    const TickPosition end =
        block.playing() ? block.rate().advance(start, block.frames()) : start;
    const std::optional<double> seconds =
        block.song() != nullptr
            ? std::optional(block.song()->seconds_at(static_cast<double>(start.tick)))
            : std::nullopt;
    if (count_ == 0) {
        // Until now it stood there.
        stretches_[next_] = {.start = start,
                             .rate = block.rate(),
                             .frames = always,
                             .end = start,
                             .playing = false,
                             .meter = block.meter(),
                             .loop = block.loop(),
                             .seconds = seconds};
        next_ = (next_ + 1) % capacity;
        count_ = 1;
    } else {
        Stretch& last = stretches_[(next_ + capacity - 1) % capacity];
        if (last.playing == block.playing() && last.end.tick == start.tick
            && last.end.fraction == start.fraction && last.meter == block.meter()
            && last.loop == block.loop() && last.rate.tempo() == block.rate().tempo()
            && last.rate.sample_rate() == block.rate().sample_rate()
            && last.seconds.has_value() == seconds.has_value() && last.frames < longest) {
            last.frames += block.frames();
            last.end = end;
            return;
        }
    }
    stretches_[next_] = {.start = start,
                         .rate = block.rate(),
                         .frames = block.frames(),
                         .end = end,
                         .playing = block.playing(),
                         .meter = block.meter(),
                         .loop = block.loop(),
                         .seconds = seconds};
    next_ = (next_ + 1) % capacity;
    count_ = std::min(count_ + 1, capacity);
}

std::size_t RecentTransport::tell(std::int64_t ago, std::uint32_t frames,
                                  std::span<PluginTransport> into) const noexcept
    EVENFLOW_REALTIME
{
    if (count_ == 0 || into.empty()) {
        return 0;
    }
    // From the last one back to the one that the first frame is in.
    std::int64_t begins = 0; // how long before the end
    std::size_t n = 0;
    while (true) {
        begins += before_last(n).frames;
        if (begins >= ago || n + 1 == count_) {
            break;
        }
        ++n;
    }
    std::size_t told_of = 0;
    for (bool first = true;; --n, first = false) {
        const Stretch& stretch = before_last(n);
        // Where it begins in the plugin's frames.
        const std::int64_t frame = first ? 0 : ago - begins;
        if (frame >= static_cast<std::int64_t>(frames)) {
            break;
        }
        const std::int64_t at = first ? std::max<std::int64_t>(begins - ago, 0) : 0;
        if (stretch.frames > at || (first && n == 0)) {
            if (told_of == into.size()) {
                --told_of; // what counts longest is the last
            }
            into[told_of++] = told(stretch, at, static_cast<std::uint32_t>(frame));
        }
        if (n == 0) {
            break;
        }
        begins -= stretch.frames;
    }
    if (told_of > 0) {
        into[0].frame = 0;
    }
    return told_of;
}

PluginTransport RecentTransport::told(const Stretch& stretch, std::int64_t at,
                                      std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    const auto quarters = [](double ticks) noexcept {
        return ticks / static_cast<double>(ticks_per_quarter_note);
    };
    const TickPosition place =
        stretch.playing ? stretch.rate.advance(stretch.start, at) : stretch.start;
    const Meter& meter = stretch.meter;
    const Tick bar = meter.signature.ticks_per_bar();
    const Tick into = std::max<Tick>(place.tick - meter.origin, 0) / bar;
    const double beats = quarters(static_cast<double>(place.tick)
                                  + static_cast<double>(place.fraction)
                                        / static_cast<double>(stretch.rate.fraction_denominator()));
    const double bpm = stretch.rate.tempo().bpm();
    return {.frame = frame,
            .playing = stretch.playing,
            .loops = stretch.loop.has_value(),
            .numerator = static_cast<std::uint16_t>(meter.signature.numerator),
            .denominator = static_cast<std::uint16_t>(meter.signature.denominator),
            .bar = static_cast<std::int32_t>(meter.bars_before + into),
            .bpm = bpm,
            .quarters = beats,
            .seconds = stretch.seconds
                           ? *stretch.seconds
                                 + (stretch.playing ? static_cast<double>(at) : 0.0)
                                       / static_cast<double>(stretch.rate.sample_rate())
                           : beats * 60.0 / bpm,
            .bar_start = quarters(static_cast<double>(meter.origin + into * bar)),
            .loop_start = stretch.loop ? quarters(static_cast<double>(stretch.loop->start)) : 0.0,
            .loop_end = stretch.loop ? quarters(static_cast<double>(stretch.loop->end)) : 0.0};
}

} // namespace evenflow::engine
