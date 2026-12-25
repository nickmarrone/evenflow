// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/tempo_map.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <utility>

namespace evenflow::engine {

namespace {

// The seconds that so many ticks take at hundredths of a BPM.
double seconds_of(double ticks, std::int32_t hundredths) noexcept EVENFLOW_REALTIME
{
    return ticks * 6'000.0
           / (static_cast<double>(ticks_per_quarter_note) * static_cast<double>(hundredths));
}

double ticks_of(double seconds, std::int32_t hundredths) noexcept EVENFLOW_REALTIME
{
    return seconds * static_cast<double>(ticks_per_quarter_note) * static_cast<double>(hundredths)
           / 6'000.0;
}

template <class Change>
std::optional<std::string> order_refusal(std::span<const Change> changes)
{
    if (changes.empty() || changes.front().tick != 0) {
        return "The first change must be at the start of the song";
    }
    for (std::size_t n = 1; n < changes.size(); ++n) {
        if (changes[n].tick <= changes[n - 1].tick) {
            return "Each change must be after the one before";
        }
    }
    if (changes.back().tick > last_tempo_tick) {
        return "A change cannot be that late";
    }
    return std::nullopt;
}

} // namespace

std::optional<std::string> changes_refusal(std::span<const TempoChange> changes)
{
    return order_refusal(changes);
}

std::optional<std::string> changes_refusal(std::span<const SignatureChange> changes)
{
    if (auto refused = order_refusal(changes)) {
        return refused;
    }
    return std::ranges::all_of(changes,
                               [](const SignatureChange& each) { return each.signature.valid(); })
               ? std::nullopt
               : std::optional<std::string>("That is not a time signature");
}

TempoMap::TempoMap(Tempo tempo, const TimeSignature& signature)
    : TempoMap(std::vector{TempoChange{.tick = 0, .tempo = tempo}},
               std::vector{SignatureChange{.tick = 0, .signature = signature}})
{
}

TempoMap::TempoMap(std::vector<TempoChange> tempos, std::vector<SignatureChange> signatures)
{
    Table table{.tempos = std::move(tempos), .signatures = std::move(signatures), .parts = {},
                .meters = {},
                .fastest = {}};
    if (!table.tempos.empty()) {
        table.fastest = std::ranges::max(table.tempos, {}, [](const TempoChange& each) {
                            return each.tempo.hundredths_of_bpm();
                        }).tempo;
    }
    double seconds = 0.0;
    for (std::size_t n = 0; n < table.tempos.size(); ++n) {
        const TempoChange& from = table.tempos[n];
        const std::int32_t first = from.tempo.hundredths_of_bpm();
        Part part{.from = from.tick, .to = from.tick, .first = first, .last = first,
                  .seconds = seconds};
        if (n + 1 < table.tempos.size()) {
            const TempoChange& next = table.tempos[n + 1];
            part.to = next.tick;
            if (from.ramps && next.tempo != from.tempo) {
                part.last = next.tempo.hundredths_of_bpm();
                const Tick length = part.to - part.from;
                double in_ramp = 0.0;
                for (Tick k = 0; k * step < length; ++k) {
                    if (static_cast<std::size_t>(k) % summed == 0) {
                        part.sums.push_back(in_ramp);
                    }
                    in_ramp += seconds_of(static_cast<double>(std::min(step, length - k * step)),
                                          part.hundredths_at(k));
                }
                seconds += in_ramp;
            } else {
                seconds += seconds_of(static_cast<double>(part.to - part.from), first);
            }
        }
        table.parts.push_back(std::move(part));
    }
    for (const SignatureChange& change : table.signatures) {
        table.meters.push_back(table.meters.empty()
                                   ? Meter{.signature = change.signature}
                                   : table.meters.back().changed(change.signature, change.tick));
    }
    table_ = std::make_shared<const Table>(std::move(table));
}

std::int32_t TempoMap::Part::hundredths_at(Tick step_number) const noexcept EVENFLOW_REALTIME
{
    if (first == last) {
        return first;
    }
    // To the nearest whole number, up from halfway.
    const Tick length = 2 * (to - from);
    const Tick up = 2 * step_number * step * (last - first) + (to - from);
    const Tick whole = up >= 0 ? up / length : -((-up + length - 1) / length);
    return first + static_cast<std::int32_t>(whole);
}

std::size_t TempoMap::part_at(Tick tick) const noexcept EVENFLOW_REALTIME
{
    const auto& parts = table_->parts;
    const auto after =
        std::upper_bound(parts.begin() + 1, parts.end(), tick,
                         [](Tick t, const Part& part) noexcept { return t < part.from; });
    return static_cast<std::size_t>(after - parts.begin()) - 1;
}

Tempo TempoMap::tempo_at(Tick tick) const noexcept EVENFLOW_REALTIME
{
    const Part& part = table_->parts[part_at(tick)];
    return Tempo::from_hundredths_of_bpm(
        part.hundredths_at(std::max<Tick>(tick - part.from, 0) / step));
}

std::optional<Tick> TempoMap::next_step(Tick after) const noexcept EVENFLOW_REALTIME
{
    const auto& parts = table_->parts;
    const std::size_t n = part_at(after);
    const Part& part = parts[n];
    if (after < 0) {
        return parts.size() > 1 ? std::optional<Tick>(0) : std::nullopt;
    }
    if (n + 1 == parts.size()) {
        return std::nullopt;
    }
    return part.ramps() ? std::min(part.from + ((after - part.from) / step + 1) * step, part.to)
                        : part.to;
}

double TempoMap::seconds_at(double tick) const noexcept EVENFLOW_REALTIME
{
    const Part& part = table_->parts[part_at(static_cast<Tick>(std::floor(tick)))];
    const double into = tick - static_cast<double>(part.from);
    if (!part.ramps() || into <= 0.0) {
        return part.seconds + seconds_of(into, part.first);
    }
    const auto here = static_cast<Tick>(into) / step;
    const std::size_t sum = static_cast<std::size_t>(here) / summed;
    double seconds = part.seconds + part.sums[sum];
    for (auto k = static_cast<Tick>(sum * summed); k < here; ++k) {
        seconds += seconds_of(static_cast<double>(step), part.hundredths_at(k));
    }
    return seconds + seconds_of(into - static_cast<double>(here * step), part.hundredths_at(here));
}

double TempoMap::tick_at(double seconds) const noexcept EVENFLOW_REALTIME
{
    const auto& parts = table_->parts;
    const auto after = std::upper_bound(
        parts.begin() + 1, parts.end(), seconds,
        [](double s, const Part& part) noexcept { return s < part.seconds; });
    const Part& part = *std::prev(after);
    double left = seconds - part.seconds;
    if (!part.ramps() || left <= 0.0) {
        return static_cast<double>(part.from) + ticks_of(left, part.first);
    }
    const auto sum = static_cast<std::size_t>(
                         std::upper_bound(part.sums.begin() + 1, part.sums.end(), left)
                         - part.sums.begin())
                     - 1;
    left -= part.sums[sum];
    const Tick steps = (part.to - part.from + step - 1) / step;
    auto k = static_cast<Tick>(sum * summed);
    for (; k + 1 < steps; ++k) {
        const double takes = seconds_of(static_cast<double>(step), part.hundredths_at(k));
        if (left < takes) {
            break;
        }
        left -= takes;
    }
    return static_cast<double>(part.from + k * step) + ticks_of(left, part.hundredths_at(k));
}

TempoMap TempoMap::with_time_inserted(Tick at, Tick length) const
{
    std::vector<TempoChange> tempos;
    const auto& before = this->tempos();
    // The first change is before any time: at tick 0 it stays, and holds.
    const auto next = std::ranges::lower_bound(before, std::max<Tick>(at, 1), {},
                                               &TempoChange::tick);
    tempos.assign(before.begin(), next);
    if (tempos.back().ramps && next != before.end()) {
        // A ramp stops there, and goes on behind it from where it was.
        const Tempo there = tempo_at(at);
        if (at == 0) {
            tempos.back().ramps = false;
        } else {
            tempos.push_back({.tick = at, .tempo = there});
        }
        if (next->tick > at) {
            tempos.push_back({.tick = at + length, .tempo = there, .ramps = true});
        }
    }
    for (auto change = next; change != before.end(); ++change) {
        tempos.push_back(*change);
        tempos.back().tick += length;
    }
    std::vector<SignatureChange> signatures = this->signatures();
    for (SignatureChange& change : signatures) {
        if (change.tick >= at && change.tick > 0) {
            change.tick += length;
        }
    }
    return {std::move(tempos), std::move(signatures)};
}

TempoMap TempoMap::with_time_removed(Tick from, Tick to) const
{
    // Of what begins in the time that goes, the last counts from there on.
    const auto cut = [from, to](const auto& changes, const auto& at_the_end) {
        auto left = changes;
        std::erase_if(left, [&](const auto& change) {
            return change.tick >= from && change.tick <= to;
        });
        const auto next = std::ranges::upper_bound(left, from, {}, [](const auto& change) {
            return change.tick;
        });
        for (auto change = next; change != left.end(); ++change) {
            change->tick -= to - from;
        }
        if (left.size() != changes.size() || at_the_end.second) {
            left.insert(next, at_the_end.first);
        }
        return left;
    };
    const auto& before = tempos();
    const auto next = std::ranges::upper_bound(before, to, {}, &TempoChange::tick);
    const bool in_ramp = std::prev(next)->ramps && next != before.end();
    return {cut(before, std::pair(TempoChange{.tick = from, .tempo = tempo_at(to),
                                              .ramps = in_ramp},
                                  in_ramp)),
            cut(signatures(), std::pair(SignatureChange{.tick = from,
                                                        .signature = meter_at(to).signature},
                                        false))};
}

const Meter& TempoMap::meter_at(Tick tick) const noexcept EVENFLOW_REALTIME
{
    const auto& changes = table_->signatures;
    const auto after = std::upper_bound(
        changes.begin() + 1, changes.end(), tick,
        [](Tick t, const SignatureChange& change) noexcept { return t < change.tick; });
    return table_->meters[static_cast<std::size_t>(after - changes.begin()) - 1];
}

std::optional<Tick> TempoMap::next_signature(Tick after) const noexcept EVENFLOW_REALTIME
{
    const auto& changes = table_->signatures;
    const auto next = std::upper_bound(
        changes.begin(), changes.end(), after,
        [](Tick t, const SignatureChange& change) noexcept { return t < change.tick; });
    return next != changes.end() ? std::optional(next->tick) : std::nullopt;
}

// ---- Along the song ------------------------------------------------------------------------

TickRate SongRate::at(Tick tick) const noexcept EVENFLOW_REALTIME
{
    return map_ == nullptr ? rate_ : TickRate(rate_.sample_rate(), map_->tempo_at(tick));
}

TickPosition SongRate::advance(TickPosition from, std::int64_t samples) const noexcept
    EVENFLOW_REALTIME
{
    if (map_ == nullptr) {
        return rate_.advance(from, samples);
    }
    for (int n = 0;; ++n) {
        const TickRate rate = at(from.tick);
        const std::optional<Tick> next = map_->next_step(from.tick);
        const std::int64_t until = next ? rate.samples_until(from, *next) : samples;
        if (until >= samples) {
            return rate.advance(from, samples);
        }
        if (n == most_steps) {
            break;
        }
        from = rate.advance(from, until);
        samples -= until;
    }
    const auto denominator = static_cast<double>(rate_.fraction_denominator());
    const double there = map_->tick_at(
        map_->seconds_at(static_cast<double>(from.tick)
                         + static_cast<double>(from.fraction) / denominator)
        + static_cast<double>(samples) / static_cast<double>(rate_.sample_rate()));
    const double whole = std::floor(there);
    return {.tick = static_cast<Tick>(whole),
            .fraction = std::min(static_cast<std::int64_t>((there - whole) * denominator),
                                 rate_.fraction_denominator() - 1)};
}

std::int64_t SongRate::samples_until(TickPosition from, Tick t, std::int64_t enough) const noexcept
    EVENFLOW_REALTIME
{
    if (map_ == nullptr) {
        return rate_.samples_until(from, t);
    }
    // At the highest tempo it would take no longer: that is enough to know of what is far off.
    if (enough < std::numeric_limits<std::int64_t>::max()) {
        const std::int64_t least =
            TickRate(rate_.sample_rate(), map_->fastest()).samples_until(from, t);
        if (least >= enough) {
            return least;
        }
    }
    std::int64_t samples = 0;
    for (int n = 0; from.tick < t && samples < enough; ++n) {
        const TickRate rate = at(from.tick);
        const std::optional<Tick> next = map_->next_step(from.tick);
        if (!next || *next >= t) {
            return samples + rate.samples_until(from, t);
        }
        if (n == most_steps) {
            const double left =
                map_->seconds_at(static_cast<double>(t))
                - map_->seconds_at(static_cast<double>(from.tick)
                                   + static_cast<double>(from.fraction)
                                         / static_cast<double>(rate_.fraction_denominator()));
            return samples
                   + std::llround(std::ceil(left * static_cast<double>(rate_.sample_rate())
                                            - 1.0e-6));
        }
        const std::int64_t until = rate.samples_until(from, *next);
        from = rate.advance(from, until);
        samples += until;
    }
    return samples;
}

std::int64_t SongRate::samples_since(Tick t, TickPosition at) const noexcept EVENFLOW_REALTIME
{
    if (map_ == nullptr || t >= at.tick) {
        return t >= at.tick ? 0 : rate_.samples_since(t, at);
    }
    if (const std::optional<Tick> next = map_->next_step(t); !next || *next > at.tick) {
        return this->at(t).samples_since(t, at);
    }
    const double here = static_cast<double>(at.tick)
                        + static_cast<double>(at.fraction)
                              / static_cast<double>(rate_.fraction_denominator());
    const double seconds = map_->seconds_at(here) - map_->seconds_at(static_cast<double>(t));
    return std::max<std::int64_t>(
        std::llround(std::floor(seconds * static_cast<double>(rate_.sample_rate()) + 1.0e-6)), 0);
}

double SongRate::ticks_since(Tick t, TickPosition at) const noexcept EVENFLOW_REALTIME
{
    const std::int64_t samples = samples_since(t, at);
    if (map_ == nullptr) {
        return static_cast<double>(samples) * rate_.ticks_per_sample();
    }
    const double here = static_cast<double>(at.tick)
                        + static_cast<double>(at.fraction)
                              / static_cast<double>(rate_.fraction_denominator());
    return here
           - map_->tick_at(map_->seconds_at(here)
                           - static_cast<double>(samples)
                                 / static_cast<double>(rate_.sample_rate()));
}

} // namespace evenflow::engine
