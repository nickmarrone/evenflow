// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/scope_model.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace evenflow::app {
namespace {

constexpr float nothing = std::numeric_limits<float>::quiet_NaN();

// Of two, those that are there.
ScopeModel::Column joined(const ScopeModel::Column& one, const ScopeModel::Column& other) noexcept
{
    return {.low = std::fmin(one.low, other.low), .high = std::fmax(one.high, other.high)};
}

} // namespace

ScopeModel::ScopeModel(double sample_rate) : sample_rate_(sample_rate)
{
    make_room();
}

void ScopeModel::set_sample_rate(double sample_rate)
{
    if (sample_rate != sample_rate_) {
        sample_rate_ = sample_rate;
        clear();
        make_room();
    }
}

void ScopeModel::set_span(const ScopeSpan& span)
{
    span_ = span;
    if (auto* const seconds = std::get_if<ScopeSeconds>(&span_)) {
        seconds->seconds =
            std::clamp(seconds->seconds, ScopeSeconds::least, ScopeSeconds::most);
    } else {
        auto& ticks = std::get<ScopeTicks>(span_).ticks;
        ticks = std::clamp<engine::Tick>(ticks, 1, ScopeTicks::most);
    }
    make_room();
    looked_ = begin_;
    if (!holds_) {
        sweep();
    }
}

void ScopeModel::set_trigger(const std::optional<ScopeTrigger>& trigger)
{
    trigger_ = trigger;
    looked_ = begin_;
    if (!holds_) {
        sweep();
    }
}

void ScopeModel::hold(bool on)
{
    holds_ = on;
}

void ScopeModel::clear()
{
    begin_ = end_;
    looked_ = end_;
    start_ = end_;
    places_.clear();
}

void ScopeModel::forget(std::size_t trace)
{
    std::ranges::fill(traces_[trace].volts, nothing);
    std::ranges::fill(traces_[trace].ends, Column{nothing, nothing});
}

std::int64_t ScopeModel::span_frames() const noexcept
{
    double seconds = 2.0; // until it is known how fast the song goes
    if (const auto* const fixed = std::get_if<ScopeSeconds>(&span_)) {
        seconds = fixed->seconds;
    } else if (!places_.empty() && places_.back().ticks_per_frame > 0.0) {
        seconds = static_cast<double>(std::get<ScopeTicks>(span_).ticks)
                  / places_.back().ticks_per_frame / sample_rate_;
    }
    return std::max<std::int64_t>(
        1, std::llround(std::min(seconds, ScopeSeconds::most) * sample_rate_));
}

// Room for the picture and the one before it, in which a sweep looks for its start.
void ScopeModel::make_room()
{
    const std::int64_t wanted = (2 * span_frames() / block + 4) * block;
    if (wanted <= room_) {
        return;
    }
    std::array<Trace, engine::scope_traces> more;
    for (std::size_t n = 0; n < traces_.size(); ++n) {
        more[n].volts.assign(static_cast<std::size_t>(wanted), nothing);
        more[n].ends.assign(static_cast<std::size_t>(wanted / block), {nothing, nothing});
        for (std::int64_t frame = begin_; room_ > 0 && frame < end_; ++frame) {
            more[n].volts[static_cast<std::size_t>(frame % wanted)] = at(traces_[n], frame);
        }
    }
    traces_ = std::move(more);
    room_ = wanted;
    for (Trace& trace : traces_) {
        for (std::int64_t number = begin_ / block; number <= end_ / block; ++number) {
            close_block(trace, number);
        }
    }
}

float ScopeModel::at(const Trace& trace, std::int64_t frame) const noexcept
{
    return frame >= begin_ && frame < end_ ? trace.volts[static_cast<std::size_t>(frame % room_)]
                                           : nothing;
}

void ScopeModel::close_block(Trace& trace, std::int64_t number)
{
    Column all{nothing, nothing};
    for (std::int64_t frame = number * block; frame < (number + 1) * block; ++frame) {
        const float volts = at(trace, frame);
        all = joined(all, {volts, volts});
    }
    trace.ends[static_cast<std::size_t>(number % (room_ / block))] = all;
}

void ScopeModel::take(const engine::ScopePart& part)
{
    if (holds_ || part.frames == 0) {
        return;
    }
    const auto first = static_cast<std::int64_t>(part.frame);
    if (first < end_ || first - end_ >= room_) {
        end_ = first;
        clear();
    }
    const std::int64_t end = first + part.frames;
    const std::int64_t old = end_;
    end_ = end;
    begin_ = std::max(begin_, end_ - room_ + block);
    for (std::size_t n = 0; n < traces_.size(); ++n) {
        for (std::int64_t frame = std::max(old, begin_); frame < end; ++frame) {
            const std::int64_t in_part = frame - first;
            traces_[n].volts[static_cast<std::size_t>(frame % room_)] =
                in_part >= 0 && !part.volts[n].empty()
                    ? part.volts[n][static_cast<std::size_t>(in_part)]
                    : nothing;
        }
        for (std::int64_t number = std::max(old, begin_) / block; number <= (end - 1) / block;
             ++number) {
            close_block(traces_[n], number);
        }
    }
    places_.push_back({.frame = first,
                       .tick = part.tick,
                       .ticks_per_frame = part.ticks_per_frame,
                       .playing = part.playing});
    while (places_.size() > 1 && places_[1].frame <= begin_) {
        places_.pop_front();
    }
    make_room(); // a slower song has longer beats
    sweep();
}

std::optional<std::int64_t> ScopeModel::newest_rise(std::int64_t before,
                                                    std::int64_t after) const noexcept
{
    const Trace& trace = traces_[trigger_->trace];
    const auto level = static_cast<float>(trigger_->volts);
    for (std::int64_t frame = before - 1; frame > std::max(after, begin_); --frame) {
        const std::int64_t number = frame / block;
        if (frame % block == block - 1 && number * block > after) {
            // One that is all on one side, as its neighbour is, has none.
            const Column& ends = trace.ends[static_cast<std::size_t>(number % (room_ / block))];
            const float last = at(trace, number * block - 1);
            if (!(ends.high >= level) || (ends.low >= level && last >= level)) {
                frame = number * block;
                continue;
            }
        }
        if (at(trace, frame) >= level && at(trace, frame - 1) < level) {
            return frame;
        }
    }
    return std::nullopt;
}

// Where the song last came to the start of a picture over beats.
std::optional<std::int64_t> ScopeModel::newest_start() const noexcept
{
    const auto length = static_cast<double>(std::get<ScopeTicks>(span_).ticks);
    std::int64_t end = end_;
    for (auto place = places_.rbegin(); place != places_.rend(); ++place) {
        if (!place->playing || place->ticks_per_frame <= 0.0) {
            return std::nullopt;
        }
        const double last =
            place->tick + static_cast<double>(end - 1 - place->frame) * place->ticks_per_frame;
        const double line = std::floor(last / length) * length;
        if (line >= place->tick) {
            return place->frame
                   + static_cast<std::int64_t>(
                       std::ceil((line - place->tick) / place->ticks_per_frame - 1.0e-6));
        }
        end = place->frame;
    }
    return std::nullopt;
}

void ScopeModel::sweep()
{
    width_ = span_frames();
    if (std::holds_alternative<ScopeTicks>(span_)) {
        start_ = newest_start().value_or(end_ - width_);
        return;
    }
    if (!trigger_) {
        start_ = end_ - width_;
        return;
    }
    // The newest that has come all the way across. Until there is another, the last one stays.
    const std::int64_t whole = end_ - width_ + 1;
    if (const auto rise = newest_rise(whole, std::max(looked_ - 1, begin_))) {
        start_ = *rise;
    }
    looked_ = std::max(looked_, whole);
    if (start_ < begin_ || start_ > whole) {
        start_ = end_ - width_; // nothing has risen for so long that it runs freely
    }
}

std::int64_t ScopeModel::frame_of(std::int64_t in_picture) const noexcept
{
    const std::int64_t frame = start_ + in_picture;
    return frame < end_ ? frame : frame - width_;
}

ScopeModel::Column ScopeModel::ends(const Trace& trace, std::int64_t from,
                                    std::int64_t to) const noexcept
{
    Column all{nothing, nothing};
    for (std::int64_t frame = from; frame < to;) {
        if (frame % block == 0 && frame + block <= to && frame >= begin_
            && frame + block <= end_) {
            all = joined(all, trace.ends[static_cast<std::size_t>(frame / block
                                                                  % (room_ / block))]);
            frame += block;
        } else {
            const float volts = at(trace, frame++);
            all = joined(all, {volts, volts});
        }
    }
    return all;
}

std::vector<std::optional<ScopeModel::Column>> ScopeModel::columns(std::size_t trace,
                                                                   std::size_t width) const
{
    std::vector<std::optional<Column>> all(width);
    for (std::size_t n = 0; n < width; ++n) {
        const auto place = [&](std::size_t column) {
            return static_cast<std::int64_t>(
                static_cast<double>(column) / static_cast<double>(width)
                * static_cast<double>(width_));
        };
        const std::int64_t from = place(n);
        const std::int64_t to = std::max(place(n + 1), from + 1);
        // With the one before, but not across the front, where another sweep begins.
        const std::int64_t first = frame_of(from);
        const std::int64_t last = frame_of(to - 1);
        const bool in_one = last - first == to - 1 - from;
        const std::int64_t begin = n > 0 && frame_of(from - 1) == first - 1 ? first - 1 : first;
        const Column found = in_one ? ends(traces_[trace], begin, last + 1)
                                    : joined(ends(traces_[trace], begin, end_),
                                             ends(traces_[trace], end_ - width_, last + 1));
        if (!std::isnan(found.low)) {
            all[n] = found;
        }
    }
    return all;
}

std::optional<double> ScopeModel::volts_at(std::size_t trace, double across) const
{
    const auto in_picture = std::clamp<std::int64_t>(
        std::llround(across * static_cast<double>(width_)), 0, width_ - 1);
    const float volts = at(traces_[trace], frame_of(in_picture));
    return std::isnan(volts) ? std::nullopt : std::optional(static_cast<double>(volts));
}

double ScopeModel::seconds_at(double across) const noexcept
{
    return across * static_cast<double>(width_) / sample_rate_;
}

std::optional<ScopeModel::Column> ScopeModel::extent(std::size_t trace) const
{
    const Column found = ends(traces_[trace], end_ > start_ + width_ ? start_ : end_ - width_,
                              std::min(end_, start_ + width_));
    return std::isnan(found.low) ? std::nullopt : std::optional(found);
}

std::optional<double> ScopeModel::front() const noexcept
{
    const std::int64_t come = end_ - start_;
    return come < width_ ? std::optional(static_cast<double>(come) / static_cast<double>(width_))
                         : std::nullopt;
}

} // namespace evenflow::app
