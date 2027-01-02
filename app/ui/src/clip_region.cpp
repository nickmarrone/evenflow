// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/clip_region.hpp>

#include "plain_text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app::clip_region {

namespace {

using engine::Tick;

bool all_digits(std::string_view text)
{
    return !text.empty() && std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; });
}

// Whole numbers of a few digits: enough for any bar, and few enough that the
// ticks or frames of that many bars or minutes do not overflow.
std::optional<std::int64_t> whole_number(std::string_view text)
{
    constexpr std::size_t max_digits = 9;
    if (!all_digits(text) || text.size() > max_digits) {
        return std::nullopt;
    }
    std::int64_t value = 0;
    for (const char c : text) {
        value = value * 10 + (c - '0');
    }
    return value;
}

// "12", "1.25" or ".5", never a sign, an exponent or a decimal comma, so the
// result does not depend on the locale.
std::optional<double> decimal(std::string_view text)
{
    const auto dot = text.find('.');
    const std::string_view whole_part = text.substr(0, dot);
    const std::string_view fraction = dot == std::string_view::npos ? std::string_view{}
                                                                    : text.substr(dot + 1);
    if ((whole_part.empty() && fraction.empty()) || (!whole_part.empty() && !all_digits(whole_part))
        || (!fraction.empty() && !all_digits(fraction)) || fraction.size() > 9) {
        return std::nullopt;
    }
    double value = 0.0;
    if (!whole_part.empty()) {
        const auto number = whole_number(whole_part);
        if (!number) {
            return std::nullopt;
        }
        value = static_cast<double>(*number);
    }
    double scale = 0.1;
    for (const char c : fraction) {
        value += (c - '0') * scale;
        scale /= 10.0;
    }
    return value;
}

std::string plural(std::int64_t count, const char* one, const char* many)
{
    return std::to_string(count) + " " + (count == 1 ? one : many);
}

} // namespace

bool valid(const Region& region) noexcept
{
    const std::int64_t end = region.end_or_limit();
    if (region.start < 0 || region.start >= end || end > region.limit) {
        return false;
    }
    const std::int64_t begin = region.loop_begin();
    return begin >= region.start && begin < end && region.loop_span() > 0
           && begin + region.loop_span() <= end;
}

Region normalised(Region region) noexcept
{
    const std::int64_t end = region.end_or_limit();
    if (region.loop_start && (*region.loop_start < region.start || *region.loop_start >= end)) {
        if (*region.loop_start >= end) {
            // Left outside the clip: the loop is the whole clip again.
            region.loop_start.reset();
            region.loop_length.reset();
        } else {
            region.loop_start = region.start;
        }
    }
    if (region.loop_length && region.loop_begin() + *region.loop_length > end) {
        region.loop_length = end - region.loop_begin();
    }
    return region;
}

Outcome set_start(const Region& region, std::int64_t start)
{
    start = std::max<std::int64_t>(start, 0);
    if (start >= region.end_or_limit()) {
        return {std::nullopt, "The start must be before the end."};
    }
    Region next = region;
    next.start = start;
    return {normalised(next), {}};
}

Outcome set_end(const Region& region, std::int64_t end)
{
    if (end <= region.start) {
        return {std::nullopt, "The end must be after the start."};
    }
    Region next = region;
    // Past the material is the material's end: the clip's own, which the end
    // follows when there is none of its own.
    if (end >= region.limit) {
        next.end.reset();
    } else {
        next.end = end;
    }
    return {normalised(next), {}};
}

Outcome set_loop_start(const Region& region, std::int64_t loop_start)
{
    loop_start = std::max(loop_start, region.start);
    if (loop_start >= region.end_or_limit()) {
        return {std::nullopt, "The loop must start before the end of the clip."};
    }
    Region next = region;
    next.loop_start = loop_start;
    return {normalised(next), {}};
}

Outcome set_loop_length(const Region& region, std::int64_t loop_length)
{
    if (loop_length <= 0) {
        return {std::nullopt, "The loop must be longer than nothing."};
    }
    Region next = region;
    next.loop_length = std::min(loop_length, region.end_or_limit() - region.loop_begin());
    return {next, {}};
}

Region dragged(Region region, Edge edge, std::int64_t to, std::int64_t least) noexcept
{
    const std::int64_t end = region.end_or_limit();
    const std::int64_t loop_begin = region.loop_begin();
    const std::int64_t loop_end = loop_begin + region.loop_span();
    // Within both, of which the first may be the later one where there is less room than `least`.
    const auto held = [to](std::int64_t low, std::int64_t high, std::int64_t now) {
        return low > high ? now : std::clamp(to, low, high);
    };
    switch (edge) {
    case Edge::start: region.start = held(0, end - least, region.start); break;
    case Edge::end: {
        const std::int64_t next = held(region.start + least, region.limit, end);
        region.end = next == region.limit ? std::nullopt : std::optional(next);
        break;
    }
    case Edge::loop_start:
        region.loop_start = held(region.start, loop_end - least, loop_begin);
        region.loop_length = loop_end - *region.loop_start;
        break;
    case Edge::loop_end:
        region.loop_start = loop_begin;
        region.loop_length = held(loop_begin + least, end, loop_end) - loop_begin;
        break;
    case Edge::loop:
        region.loop_start = held(region.start, end - (loop_end - loop_begin), loop_begin);
        region.loop_length = loop_end - loop_begin;
        break;
    }
    return normalised(region);
}

Region whole(Region region) noexcept
{
    region.start = 0;
    region.end.reset();
    region.loop_start.reset();
    region.loop_length.reset();
    return region;
}

// ---- Text -------------------------------------------------------------------

namespace {

std::string position_text(const engine::BarBeatTick& at)
{
    std::string text = std::to_string(at.bar) + "." + std::to_string(at.beat);
    if (at.tick != 0) {
        text += "." + std::to_string(at.tick);
    }
    return text;
}

// The bar and the beat, from 1 on, and the ticks after that.
std::optional<engine::BarBeatTick> parse_place(std::string_view text)
{
    text = trimmed(text);
    std::vector<std::string_view> parts;
    for (std::size_t from = 0;;) {
        const auto dot = text.find('.', from);
        parts.push_back(text.substr(from, dot == std::string_view::npos ? dot : dot - from));
        if (dot == std::string_view::npos) {
            break;
        }
        from = dot + 1;
    }
    if (parts.size() > 3) {
        return std::nullopt;
    }
    std::vector<std::int64_t> numbers;
    for (const std::string_view part : parts) {
        const auto number = whole_number(part);
        if (!number) {
            return std::nullopt;
        }
        numbers.push_back(*number);
    }
    // Bars and beats count from 1: a 0 is before the clip's start.
    if (numbers[0] < 1 || (numbers.size() > 1 && numbers[1] < 1)) {
        return std::nullopt;
    }
    return engine::BarBeatTick{
        .bar = numbers[0],
        .beat = numbers.size() > 1
                    ? static_cast<std::int32_t>(std::min<std::int64_t>(numbers[1], 1'000'000))
                    : 1,
        .tick = numbers.size() > 2 ? numbers[2] : 0};
}

Tick tick_of(const engine::BarBeatTick& at, const engine::Meter& meter)
{
    return meter.origin + (at.bar - 1 - meter.bars_before) * meter.signature.ticks_per_bar()
           + (at.beat - 1) * meter.signature.ticks_per_beat() + at.tick;
}

} // namespace

std::string format_position(Tick tick, const engine::TimeSignature& signature)
{
    return position_text(engine::bar_beat_tick(std::max<Tick>(tick, 0), signature));
}

std::string format_position(Tick tick, const engine::TempoMap& song)
{
    tick = std::max<Tick>(tick, 0);
    return position_text(engine::bar_beat_tick(tick, song.meter_at(tick)));
}

std::optional<Tick> parse_position(std::string_view text, const engine::TimeSignature& signature)
{
    const auto at = parse_place(text);
    return at ? std::optional(tick_of(*at, engine::Meter{.signature = signature})) : std::nullopt;
}

std::optional<Tick> parse_position(std::string_view text, const engine::TempoMap& song)
{
    const auto at = parse_place(text);
    if (!at) {
        return std::nullopt;
    }
    // The bar is one of those that the last change before it counts.
    engine::Meter meter = song.meter_at(0);
    for (const engine::SignatureChange& change : song.signatures()) {
        if (const engine::Meter& next = song.meter_at(change.tick); next.bars_before < at->bar) {
            meter = next;
        }
    }
    return tick_of(*at, meter);
}

std::string format_length(Tick ticks, const engine::TimeSignature& signature)
{
    ticks = std::max<Tick>(ticks, 0);
    const Tick bars = ticks / signature.ticks_per_bar();
    ticks %= signature.ticks_per_bar();
    const Tick beats = ticks / signature.ticks_per_beat();
    ticks %= signature.ticks_per_beat();
    std::string text;
    const auto add = [&text](std::string part) {
        text += (text.empty() ? "" : " ") + std::move(part);
    };
    if (bars != 0) {
        add(plural(bars, "bar", "bars"));
    }
    if (beats != 0) {
        add(plural(beats, "beat", "beats"));
    }
    if (ticks != 0) {
        add(plural(ticks, "tick", "ticks"));
    }
    return text.empty() ? "0 beats" : text;
}

std::optional<Tick> parse_length(std::string_view text, const engine::TimeSignature& signature)
{
    text = trimmed(text);
    if (text.empty()) {
        return std::nullopt;
    }
    // A bare number is beats.
    if (const auto bare = decimal(text)) {
        return static_cast<Tick>(std::llround(*bare * static_cast<double>(signature.ticks_per_beat())));
    }
    double total = 0.0;
    bool any = false;
    while (!text.empty()) {
        std::size_t digits = 0;
        while (digits < text.size() && ((text[digits] >= '0' && text[digits] <= '9') || text[digits] == '.')) {
            ++digits;
        }
        const auto number = decimal(text.substr(0, digits));
        if (!number) {
            return std::nullopt;
        }
        text.remove_prefix(digits);
        text = trimmed(text);
        std::size_t letters = 0;
        while (letters < text.size() && text[letters] >= 'a' && text[letters] <= 'z') {
            ++letters;
        }
        const std::string_view unit = text.substr(0, letters);
        text.remove_prefix(letters);
        text = trimmed(text);
        if (unit == "bar" || unit == "bars") {
            total += *number * static_cast<double>(signature.ticks_per_bar());
        } else if (unit == "beat" || unit == "beats") {
            total += *number * static_cast<double>(signature.ticks_per_beat());
        } else if (unit == "tick" || unit == "ticks") {
            total += *number;
        } else {
            return std::nullopt;
        }
        any = true;
    }
    constexpr double most = 1e17; // fits a Tick, however many parts were added
    if (!any || total > most) {
        return std::nullopt;
    }
    return static_cast<Tick>(std::llround(total));
}

std::string format_seconds(std::int64_t frames, std::uint32_t sample_rate)
{
    const double seconds = static_cast<double>(std::max<std::int64_t>(frames, 0))
                           / static_cast<double>(sample_rate);
    // Whole milliseconds, taken first so 59.9996 s is not shown as "60.000".
    const auto milliseconds = static_cast<std::int64_t>(std::llround(seconds * 1000.0));
    char buffer[64];
    if (milliseconds < 60'000) {
        std::snprintf(buffer, sizeof buffer, "%lld.%03lld s",
                      static_cast<long long>(milliseconds / 1000),
                      static_cast<long long>(milliseconds % 1000));
    } else {
        const std::int64_t minutes = milliseconds / 60'000;
        const std::int64_t rest = milliseconds % 60'000;
        std::snprintf(buffer, sizeof buffer, "%lld:%02lld.%03lld", static_cast<long long>(minutes),
                      static_cast<long long>(rest / 1000), static_cast<long long>(rest % 1000));
    }
    return buffer;
}

std::optional<std::int64_t> parse_seconds(std::string_view text, std::uint32_t sample_rate)
{
    text = trimmed(text);
    double scale = 1.0; // of the unit, in seconds
    if (text.ends_with("ms")) {
        scale = 0.001;
        text = trimmed(text.substr(0, text.size() - 2));
    } else if (text.ends_with("s")) {
        text = trimmed(text.substr(0, text.size() - 1));
    }
    double seconds = 0.0;
    if (const auto colon = text.find(':'); colon != std::string_view::npos) {
        if (scale != 1.0) {
            return std::nullopt;
        }
        const auto minutes = whole_number(text.substr(0, colon));
        const auto rest = decimal(text.substr(colon + 1));
        if (!minutes || !rest) {
            return std::nullopt;
        }
        seconds = static_cast<double>(*minutes) * 60.0 + *rest;
    } else {
        const auto number = decimal(text);
        if (!number) {
            return std::nullopt;
        }
        seconds = *number * scale;
    }
    return static_cast<std::int64_t>(std::llround(seconds * static_cast<double>(sample_rate)));
}

} // namespace evenflow::app::clip_region
