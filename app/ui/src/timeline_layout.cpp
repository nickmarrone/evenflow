// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/timeline_layout.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <utility>

namespace evenflow::app::timeline_layout {

using engine::Tick;

namespace {

constexpr auto quarter = static_cast<double>(engine::ticks_per_quarter_note);
constexpr double label_room = 60.0; // the least between two numbers
constexpr double line_room = 12.0;  // and between two lines

double seconds_per_tick(engine::Tempo tempo)
{
    return 60.0 / (tempo.bpm() * quarter);
}

// The marks at every `step` ticks from the one before the left edge on.
template <class Label>
std::vector<Mark> marks_every(const Sight& sight, double width, double step, const Label& label)
{
    std::vector<Mark> marks;
    const auto last = sight.tick_at(width);
    for (auto n = std::max<std::int64_t>(
             static_cast<std::int64_t>(std::floor(sight.first / step)), 0);
         static_cast<double>(n) * step <= last; ++n) {
        Mark mark = label(n);
        mark.x = sight.x_of(static_cast<double>(n) * step);
        marks.push_back(std::move(mark));
    }
    return marks;
}

// Between two lines of the bars: a beat, a bar, or 2, 4, 8 and so on.
Tick bar_step(const Sight& sight, const engine::TimeSignature& signature) noexcept
{
    const auto points = [&sight](Tick ticks) {
        return static_cast<double>(ticks) / quarter * sight.zoom;
    };
    if (points(signature.ticks_per_beat()) >= line_room) {
        // Down to 1/64 notes, further in.
        Tick step = signature.ticks_per_beat();
        while (points(step / 2) >= line_room && step / 2 >= engine::ticks_per_quarter_note / 16) {
            step /= 2;
        }
        return step;
    }
    Tick step = signature.ticks_per_bar();
    while (points(step) < line_room) {
        step *= 2;
    }
    return step;
}

} // namespace

double Sight::x_of(double tick) const noexcept
{
    return (tick - first) / quarter * zoom;
}

double Sight::tick_at(double x) const noexcept
{
    return first + ticks_in(x);
}

double Sight::ticks_in(double points) const noexcept
{
    return points / zoom * quarter;
}

Sight zoomed(const Sight& sight, double factor, double x) noexcept
{
    const double kept = sight.tick_at(x);
    Sight now{.first = 0.0, .zoom = std::clamp(sight.zoom * factor, least_zoom, most_zoom)};
    now.first = std::max(0.0, kept - now.ticks_in(x));
    return now;
}

Sight scrolled(const Sight& sight, double points) noexcept
{
    return {.first = std::max(0.0, sight.first + sight.ticks_in(points)), .zoom = sight.zoom};
}

Sight showing(Tick from, Tick to, double width) noexcept
{
    const double margin = std::min(12.0, width / 10.0);
    const double quarters = static_cast<double>(std::max<Tick>(to - from, 1)) / quarter;
    Sight now{.first = 0.0,
              .zoom = std::clamp((width - 2.0 * margin) / quarters, least_zoom, most_zoom)};
    now.first = std::max(0.0, static_cast<double>(from) - now.ticks_in(margin));
    return now;
}

Sight following(const Sight& sight, Tick position, double width) noexcept
{
    const double x = sight.x_of(static_cast<double>(position));
    if (x >= 0.0 && x < width) {
        return sight;
    }
    return {.first = std::max(0.0, static_cast<double>(position) - sight.ticks_in(width / 10.0)),
            .zoom = sight.zoom};
}

namespace {

// The bars of one time signature, `sight` counting from where it begins.
std::vector<Mark> bars_from(const Sight& sight, double width, const engine::Meter& meter)
{
    const engine::TimeSignature& signature = meter.signature;
    const std::int64_t before = meter.bars_before;
    const auto step = static_cast<double>(bar_step(sight, signature));
    if (step < static_cast<double>(signature.ticks_per_bar())) {
        const auto beat = static_cast<double>(signature.ticks_per_beat());
        const bool numbered = beat / quarter * sight.zoom >= label_room;
        const auto in_beat = static_cast<std::int64_t>(std::llround(beat / step));
        const std::int64_t in_bar = signature.numerator * in_beat;
        return marks_every(sight, width, step, [&](std::int64_t n) {
            const bool first = n % in_bar == 0;
            Mark mark{.label = std::to_string(before + n / in_bar + 1), .strong = first};
            if (!first) {
                mark.label = numbered && n % in_beat == 0
                                 ? mark.label + "." + std::to_string(n % in_bar / in_beat + 1)
                                 : "";
            }
            return mark;
        });
    }
    const std::int64_t every = std::llround(step) / signature.ticks_per_bar();
    std::int64_t numbered = 1; // one line in so many
    while (static_cast<double>(numbered) * step / quarter * sight.zoom < label_room) {
        numbered *= 2;
    }
    return marks_every(sight, width, step, [every, numbered, before](std::int64_t n) {
        return n % numbered == 0 ? Mark{.label = std::to_string(before + n * every + 1),
                                        .strong = n / numbered % 2 == 0}
                                 : Mark{};
    });
}

} // namespace

std::vector<Mark> bar_marks(const Sight& sight, double width,
                            const engine::TimeSignature& signature)
{
    return bars_from(sight, width, engine::Meter{.signature = signature});
}

std::vector<Mark> time_marks(const Sight& sight, double width, const engine::TempoMap& song)
{
    constexpr std::array<double, 14> steps{0.1, 0.2, 0.5, 1,  2,   5,   10,
                                           15,  30,  60,  120, 300, 600, 1800};
    // Where it is slowest, as the lines are closest there.
    const engine::Tempo slowest = engine::Tempo::from_hundredths_of_bpm(
        std::min(song.tempo_at(static_cast<Tick>(sight.first)).hundredths_of_bpm(),
                 song.tempo_at(static_cast<Tick>(sight.tick_at(width))).hundredths_of_bpm()));
    const double tick = seconds_per_tick(slowest);
    const auto roomy = std::ranges::find_if(steps, [&](double seconds) {
        return seconds / tick / quarter * sight.zoom >= label_room;
    });
    const double every = roomy != steps.end() ? *roomy : 3600.0 * 4;
    const auto label = [every](std::int64_t n) {
        const auto tenths = static_cast<std::int64_t>(std::llround(static_cast<double>(n) * every * 10));
        std::array<char, 32> text{};
        std::snprintf(text.data(), text.size(), every < 1.0 ? "%lld:%02lld.%lld" : "%lld:%02lld",
                      static_cast<long long>(tenths / 600),
                      static_cast<long long>(tenths / 10 % 60),
                      static_cast<long long>(tenths % 10));
        return Mark{.label = text.data(), .strong = n % 2 == 0};
    };
    if (!song.changes_tempo()) {
        return marks_every(sight, width, every / tick, label);
    }
    std::vector<Mark> marks;
    for (auto n = static_cast<std::int64_t>(std::floor(song.seconds_at(sight.first) / every));;
         ++n) {
        Mark mark = label(n);
        mark.x = sight.x_of(song.tick_at(static_cast<double>(n) * every));
        if (mark.x > width) {
            return marks;
        }
        marks.push_back(std::move(mark));
    }
}

std::vector<Mark> song_marks(const Sight& sight, double width, const engine::TempoMap& song)
{
    std::vector<Mark> marks;
    std::optional<Tick> from = std::max<Tick>(static_cast<Tick>(sight.first), 0);
    from = song.meter_at(*from).origin;
    while (from && sight.x_of(static_cast<double>(*from)) <= width) {
        const engine::Meter& meter = song.meter_at(*from);
        const std::optional<Tick> next = song.next_signature(*from);
        const double to =
            next ? std::min(width, sight.x_of(static_cast<double>(*next)) - 1.0) : width;
        Sight from_here = sight;
        from_here.first -= static_cast<double>(meter.origin);
        for (Mark& mark : bars_from(from_here, to, meter)) {
            // The number of the bar that a change begins has the room.
            if (next && mark.x + label_room / 2 > sight.x_of(static_cast<double>(*next))) {
                mark.label.clear();
            }
            marks.push_back(std::move(mark));
        }
        from = next;
    }
    return marks;
}

Tick finest_step(const Sight& sight, const engine::TimeSignature& signature) noexcept
{
    return bar_step(sight, signature);
}

Tick snapped(Tick tick, const Sight& sight, const engine::TimeSignature& signature) noexcept
{
    const Tick step = bar_step(sight, signature);
    return std::max<Tick>(tick + step / 2, 0) / step * step;
}

Tick to_line(Tick tick, Tick step, const engine::TempoMap& song) noexcept
{
    tick = std::max<Tick>(tick, 0);
    const Tick origin = song.meter_at(tick).origin;
    const Tick line = origin + (tick - origin + step / 2) / step * step;
    // A bar begins there, whatever is left of the one before.
    const std::optional<Tick> next = song.next_signature(tick);
    return next && (line > *next || *next - tick < std::abs(line - tick)) ? *next : line;
}

std::string time_text(Tick tick, engine::Tempo tempo)
{
    const auto thousandths = static_cast<long long>(
        std::floor(static_cast<double>(tick) * seconds_per_tick(tempo) * 1000.0 + 1.0e-6));
    std::array<char, 40> text{};
    std::snprintf(text.data(), text.size(), "%lld:%02lld.%03lld", thousandths / 60'000,
                  thousandths / 1000 % 60, thousandths % 1000);
    return text.data();
}

Rows::Rows(std::vector<int> heights, const std::vector<int>& under) : heights_(std::move(heights))
{
    int y = 0;
    for (std::size_t n = 0; n < heights_.size(); ++n) {
        starts_.push_back(y);
        y += heights_[n] + row_gap + (n < under.size() ? under[n] : 0);
    }
    starts_.push_back(y);
}

std::optional<std::size_t> Rows::at(int offset) const noexcept
{
    if (offset < 0 || offset >= content_height()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(std::ranges::upper_bound(starts_, offset) - starts_.begin()) - 1;
}

} // namespace evenflow::app::timeline_layout
