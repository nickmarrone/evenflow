// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/destination_values.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

double DestinationRange::travel_of(double value) const noexcept EVENFLOW_REALTIME
{
    const double part = (value - min) / (max - min);
    if (!(part > 0.0)) {
        return 0.0; // NaN too
    }
    if (part >= 1.0) {
        return 1.0;
    }
    switch (curve) {
    case Curve::linear:
        return part;
    case Curve::volume:
    case Curve::cubic:
        return std::cbrt(part);
    case Curve::logarithmic:
        if (!(min > 0.0) || !(max > min)) {
            return part;
        }
        return std::log(value / min) / std::log(max / min);
    }
    return part;
}

double DestinationRange::value_at(double travel) const noexcept EVENFLOW_REALTIME
{
    if (steps > 1) {
        const auto gaps = static_cast<double>(steps - 1);
        travel = std::round(travel * gaps) / gaps;
    }
    switch (curve) {
    case Curve::linear:
        return min + travel * (max - min);
    case Curve::volume:
        return volume_gain_at(travel, max);
    case Curve::cubic:
        return min + (max - min) * travel * travel * travel;
    case Curve::logarithmic:
        if (!(travel > 0.0)) {
            return min; // NaN too
        }
        if (travel >= 1.0) {
            return max;
        }
        if (!(min > 0.0) || !(max > min)) {
            return min + travel * (max - min);
        }
        return min * std::pow(max / min, travel);
    }
    return min + travel * (max - min);
}

double DestinationRange::travel_of_setting(double setting) const noexcept
{
    switch (curve) {
    case Curve::linear:
        return (setting - min) / (max - min);
    case Curve::volume:
        return volume_travel(setting, max);
    case Curve::cubic:
        return std::cbrt((setting - min) / (max - min));
    case Curve::logarithmic:
        if (!(min > 0.0) || !(max > min)) {
            return (setting - min) / (max - min);
        }
        if (setting == max) {
            return 1.0;
        }
        if (!(setting > 0.0)) {
            return 0.0;
        }
        return std::log(setting / min) / std::log(max / min);
    }
    return (setting - min) / (max - min);
}

double DestinationRange::setting_at(double travel) const noexcept
{
    return curve == Curve::volume ? volume_db_at(travel, max) : value_at(travel);
}

namespace {

// Where the first item of `items` that `is_it` is, or items.size(). Two graphs hold
// mostly the same things in the same order, so the search starts at `from`,
// after the item found last.
template <typename Item, typename Test>
std::size_t find_if_from(const std::vector<Item>& items, std::size_t from,
                         const Test& is_it) noexcept EVENFLOW_REALTIME
{
    const std::size_t count = items.size();
    for (std::size_t n = 0; n < count; ++n) {
        const std::size_t place = (from + n) % count;
        if (is_it(items[place])) {
            return place;
        }
    }
    return count;
}

// The same for the one with this id.
template <typename Item, typename Id>
std::size_t find_from(const std::vector<Item>& items, const Id& id, std::size_t from) noexcept
    EVENFLOW_REALTIME
{
    return find_if_from(items, from, [&id](const Item& item) noexcept EVENFLOW_REALTIME {
        return item.id == id;
    });
}

// Clamps each of `travel` to [0, 1], a NaN to 0; whether any was beyond it.
bool clamp_travel(double* travel, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    // In numbers as wide as the travel's, and with no early end, so that it is done
    // several at a time.
    std::int64_t beyond = 0;
    for (std::size_t n = 0; n < frames; ++n) {
        beyond |= static_cast<std::int64_t>(travel[n] < 0.0)
                  | static_cast<std::int64_t>(travel[n] > 1.0);
        const double above = travel[n] > 0.0 ? travel[n] : 0.0;
        travel[n] = above < 1.0 ? above : 1.0;
    }
    return beyond != 0;
}

} // namespace

// ---- Compiling ----------------------------------------------------------------

void DestinationValues::add_lfo(const Lfo& lfo, Tick ticks_per_bar)
{
    sources_.push_back({.id = lfo.id, .lfo = LfoPlayer(lfo, ticks_per_bar)});
}

DestinationValues::SourceIndex DestinationValues::add_source(const ModulationSource& source)
{
    sources_.push_back({.id = source, .unipolar = is_unipolar(source)});
    return sources_.size() - 1;
}

DestinationValues::Index DestinationValues::add(const ModulationDestination& destination,
                                                const DestinationRange& range)
{
    destinations_.push_back(
        {.id = destination, .range = range, .control = destinations_.size()});
    order_.push_back(destinations_.size() - 1);
    return order_.back();
}

DestinationValues::Index DestinationValues::add_reading(Index destination, std::uint64_t reading)
{
    // By value: adding may move the one it is made from.
    const ModulationDestination id = destinations_[destination].id;
    const DestinationRange range = destinations_[destination].range;
    const Index added = add(id, range);
    destinations_[added].control = destination;
    destinations_[added].reading = reading;
    return added;
}

DestinationValues::Index DestinationValues::find_reading(const ModulationDestination& id,
                                                         std::uint64_t reading) const noexcept
{
    return find_if_from(destinations_, 0, [&](const Destination& destination) {
        return destination.reading == reading && destination.id == id;
    });
}

void DestinationValues::set_lateness(Index destination, std::size_t frames)
{
    destinations_[destination].lateness = frames;
}

void DestinationValues::connect(const std::vector<ModulationAmount>& amounts)
{
    // Every strength first: an Amount may move that of one that comes later.
    for (const ModulationAmount& amount : amounts) {
        if (amount.mode == ModulationMode::offset) {
            Destination& strength =
                destinations_[add(AmountDestination{amount.id}, DestinationRange::strength())];
            strength.base = strength.last = amount.strength;
        }
    }
    for (const ModulationAmount& amount : amounts) {
        const Index destination = find_reading(amount.destination, 0);
        if (destination < destinations_.size()) {
            connect_to(destination, amount);
        }
    }
    // A further reading needs the strengths in its time, so connecting it adds
    // readings of those, which get their turn here too.
    for (Index n = 0; n < destinations_.size(); ++n) {
        for (const ModulationAmount& amount : amounts) {
            if (destinations_[n].reading != 0 && amount.destination == destinations_[n].id) {
                connect_to(n, amount);
            }
        }
    }
    put_in_order();
    spread_lateness();
}

void DestinationValues::connect_to(Index place, const ModulationAmount& amount)
{
    const std::size_t source = find_from(sources_, amount.source, 0);
    if (source >= sources_.size()) {
        return;
    }
    const bool unipolar = sources_[source].unipolar;
    if (amount.mode == ModulationMode::offset) {
        const std::uint64_t reading = destinations_[place].reading;
        const ModulationDestination id{AmountDestination{amount.id}};
        Index strength = find_reading(id, reading);
        if (strength == destinations_.size()) {
            strength = add_reading(find_reading(id, 0), reading);
        }
        destinations_[place].offsets.push_back(
            {.id = amount.id,
             .source = source,
             .shape = {.curve = amount.curve,
                       .unipolar = amount.unipolar,
                       .source_unipolar = unipolar},
             .strength = strength});
        return;
    }
    Destination& destination = destinations_[place];
    const DestinationRange& range = destination.range;
    destination.mapping = RangeMapping{.id = amount.id,
                                       .source = source,
                                       .shape = {.curve = amount.curve,
                                                 .unipolar = true,
                                                 .source_unipolar = unipolar},
                                       .low = range.travel_of_setting(amount.minimum),
                                       .high = range.travel_of_setting(amount.maximum)};
}

void DestinationValues::put_in_order()
{
    // Down from each Destination to the strengths it needs, and those these need,
    // without recursion: a chain of Amounts can be of any length.
    enum class Mark : std::uint8_t { untouched, open, placed };
    struct Visit {
        Index destination = 0;
        std::size_t next = 0; // of its Offsets
    };
    std::vector<Mark> marks(destinations_.size(), Mark::untouched);
    std::vector<Visit> path;
    const auto enter = [&](Index destination) {
        marks[destination] = Mark::open;
        path.push_back({.destination = destination});
    };
    order_.clear();
    for (Index first = 0; first < destinations_.size(); ++first) {
        if (marks[first] == Mark::untouched) {
            enter(first);
        }
        while (!path.empty()) {
            Visit& visit = path.back();
            std::vector<Offset>& offsets = destinations_[visit.destination].offsets;
            if (visit.next == offsets.size()) {
                marks[visit.destination] = Mark::placed;
                order_.push_back(visit.destination);
                path.pop_back();
                continue;
            }
            Offset& offset = offsets[visit.next++];
            // One that is open needs this one, in turn.
            offset.closes_loop = marks[offset.strength] == Mark::open;
            if (marks[offset.strength] == Mark::untouched) {
                enter(offset.strength);
            }
        }
    }
}

void DestinationValues::spread_lateness()
{
    // Each Destination comes after the strengths it needs, so backwards it comes
    // before them. The strengths in a loop reach no audio, and stay at 0.
    for (auto index = order_.rbegin(); index != order_.rend(); ++index) {
        const Destination& destination = destinations_[*index];
        for (const Offset& offset : destination.offsets) {
            destinations_[offset.strength].lateness = destination.lateness;
            Source& source = sources_[offset.source];
            source.lateness = std::max(source.lateness, destination.lateness);
        }
        if (destination.mapping) {
            Source& source = sources_[destination.mapping->source];
            source.lateness = std::max(source.lateness, destination.lateness);
        }
    }
}

void DestinationValues::Source::reserve_block(std::size_t frames)
{
    if (output.size() < lateness + frames) {
        output.assign(lateness + frames, 0.0);
        position = 0;
        known = 0;
    }
}

void DestinationValues::reserve_block(std::size_t frames)
{
    for (Source& source : sources_) {
        source.reserve_block(frames);
    }
    for (Destination& destination : destinations_) {
        destination.values.resize(std::max(frames, destination.values.size()));
    }
}

// ---- The block ----------------------------------------------------------------

void DestinationValues::set_base(Index destination, double value) noexcept EVENFLOW_REALTIME
{
    destinations_[destination].base = value;
}

void DestinationValues::set_output(SourceIndex source, const double* output) noexcept
    EVENFLOW_REALTIME
{
    sources_[source].given = output;
}

void DestinationValues::Source::run(std::size_t frames, const ModulationTime& time,
                                    std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    const auto put = [this](double value) noexcept EVENFLOW_REALTIME {
        output[position] = value;
        position = position + 1 == output.size() ? 0 : position + 1;
    };
    if (lfo) {
        lfo->start_block(time, ramp_frames);
        for (std::size_t n = 0; n < frames; ++n) {
            put(lfo->next());
        }
    } else if (given != nullptr) {
        for (std::size_t n = 0; n < frames; ++n) {
            put(given[n]);
        }
        given = nullptr;
    } else {
        const double held = known > 0 ? ago(1) : 0.0;
        for (std::size_t n = 0; n < frames; ++n) {
            put(held);
        }
    }
    known = std::min(known + frames, output.size());
}

double DestinationValues::Source::ago(std::size_t frames) const noexcept EVENFLOW_REALTIME
{
    frames = std::min(frames, known);
    return output[position >= frames ? position - frames : position + output.size() - frames];
}

std::span<const double> DestinationValues::Source::since(std::size_t frames) const noexcept
    EVENFLOW_REALTIME
{
    if (frames > known) {
        frames = known;
        return {&output[position >= frames ? position - frames
                                           : position + output.size() - frames],
                1};
    }
    if (position >= frames) {
        return {output.data() + (position - frames), frames};
    }
    const std::size_t before_the_end = frames - position;
    return {output.data() + (output.size() - before_the_end), before_the_end};
}

void DestinationValues::Source::take_over_from(const Source& previous) noexcept
    EVENFLOW_REALTIME
{
    if (lfo && previous.lfo) {
        lfo->take_over_from(*previous.lfo);
    }
    // What its Destinations will ask for, and where it is now, for if it stays
    // there: no more than its room.
    known = std::min({previous.known, std::max<std::size_t>(lateness, 1), output.size()});
    position = known == output.size() ? 0 : known;
    for (std::size_t n = 0; n < known; ++n) {
        output[n] = previous.ago(known - n);
    }
}

void DestinationValues::Shape::set_targets(std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    curve_ramp.set_target(curve, ramp_frames);
    unipolar_ramp.set_target(unipolar ? 1.0 : 0.0, ramp_frames);
}

double DestinationValues::Shape::next(double output) noexcept EVENFLOW_REALTIME
{
    const double one_way = source_unipolar ? output : 0.5 * (output + 1.0);
    output += unipolar_ramp.next() * (one_way - output);
    const double bend = curve_ramp.next();
    return bend == 0.0 ? output : bent(output, bend);
}

void DestinationValues::Shape::take_over_from(const Shape& previous) noexcept EVENFLOW_REALTIME
{
    curve_ramp = previous.curve_ramp;
    unipolar_ramp = previous.unipolar_ramp;
}

void DestinationValues::retrigger(ModulatorId lfo) noexcept EVENFLOW_REALTIME
{
    const std::size_t place = find_from(sources_, ModulationSource{lfo}, 0);
    if (place < sources_.size() && sources_[place].lfo) {
        sources_[place].lfo->retrigger();
    }
}

void DestinationValues::run(std::size_t frames, const ModulationTime& time,
                            std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    for (Source& source : sources_) {
        source.run(frames, time, ramp_frames);
    }
    for (const Index index : order_) {
        Destination& destination = destinations_[index];
        run(destination, frames, ramp_frames);
        destination.last = destination.block.at(frames - 1);
    }
}

void DestinationValues::run(Destination& destination, std::size_t frames,
                            std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    GainRamp& base = destination.base_ramp;
    GainRamp& leaving = destination.leaving;
    const DestinationRange& range = destination.range;
    double* const values = destination.values.data();
    base.set_target(destinations_[destination.control].base, range.smoothed ? ramp_frames : 0);
    leaving.set_target(0.0, ramp_frames);

    if (destination.offsets.empty() && !destination.mapping && leaving.settled()) {
        destination.shown.publish(std::numeric_limits<double>::quiet_NaN());
        if (base.settled()) {
            destination.block = {.value = base.value()};
            return;
        }
        for (std::size_t n = 0; n < frames; ++n) {
            values[n] = base.next();
        }
        destination.block = {.steady = false, .values = values};
        return;
    }

    // How long ago the Sources were where they are for the block's first frame.
    const std::size_t first = destination.lateness + frames;

    // On the travel: the Base Value, from the control or the Range mapping, then
    // each Offset added to it.
    if (base.settled()) {
        std::fill_n(values, frames, range.travel_of(base.value()));
    } else {
        for (std::size_t n = 0; n < frames; ++n) {
            values[n] = range.travel_of(base.next());
        }
    }
    if (destination.mapping) {
        RangeMapping& mapping = *destination.mapping;
        const Source& source = sources_[mapping.source];
        mapping.shape.set_targets(ramp_frames);
        mapping.low_ramp.set_target(mapping.low, ramp_frames);
        mapping.high_ramp.set_target(mapping.high, ramp_frames);
        mapping.share.set_target(1.0, ramp_frames);
        const double control = range.travel_of(base.value());
        for (std::size_t n = 0; n < frames; ++n) {
            const double low = mapping.low_ramp.next();
            const double high = mapping.high_ramp.next();
            const double part = mapping.shape.next(source.ago(first - n));
            const double share = mapping.share.next();
            values[n] = (1.0 - share) * values[n] + share * (low + part * (high - low));
        }
        mapping.added = values[frames - 1] - control;
    }
    for (Offset& offset : destination.offsets) {
        const Source& source = sources_[offset.source];
        offset.shape.set_targets(ramp_frames);
        offset.share.set_target(1.0, ramp_frames);
        if (!offset.closes_loop && offset.share.settled() && offset.shape.settled()) {
            add_settled(offset, values, frames, first);
            continue;
        }
        const Destination& strength = destinations_[offset.strength];
        if (offset.closes_loop) {
            offset.follow.set_target(strength.last, frames);
        }
        for (std::size_t n = 0; n < frames; ++n) {
            const double by = offset.closes_loop ? offset.follow.next() : strength.block.at(n);
            offset.added = offset.share.next() * by * offset.shape.next(source.ago(first - n));
            values[n] += offset.added;
        }
    }
    if (!leaving.settled()) {
        for (std::size_t n = 0; n < frames; ++n) {
            values[n] += leaving.next();
        }
    }
    const bool clamped = clamp_travel(values, frames);
    if (range.curve == DestinationRange::Curve::volume && range.steps <= 1) {
        // volume_gain_at(), which at 0 and at 1 is this too.
        for (std::size_t n = 0; n < frames; ++n) {
            values[n] = range.max * values[n] * values[n] * values[n];
        }
    } else {
        for (std::size_t n = 0; n < frames; ++n) {
            values[n] = range.value_at(values[n]);
        }
    }
    destination.block = {
        .steady = false, .values = values, .clamped = clamped, .modulated = true};
    destination.shown.publish(values[frames - 1]);
}

void DestinationValues::add_settled(Offset& offset, double* values, std::size_t frames,
                                    std::size_t first) const noexcept EVENFLOW_REALTIME
{
    const Source& source = sources_[offset.source];
    const DestinationBlock& strength = destinations_[offset.strength].block;
    const double share = offset.share.value();
    // What Shape::next() does, here for a whole stretch at a time.
    const double unipolar = offset.shape.unipolar_ramp.value();
    const double bend = offset.shape.curve_ramp.value();
    const double scale = offset.shape.source_unipolar ? 1.0 : 0.5;
    const double lift = offset.shape.source_unipolar ? 0.0 : 1.0;
    for (std::size_t from = 0; from < frames;) {
        const std::span<const double> stretch = source.since(first - from);
        const std::size_t count = std::min(stretch.size(), frames - from);
        const double* const outputs = stretch.data();
        double* const sums = values + from;
        if (strength.steady && bend == 0.0) {
            const double by = share * strength.value;
            for (std::size_t n = 0; n < count; ++n) {
                const double one_way = scale * (outputs[n] + lift);
                sums[n] += by * (outputs[n] + unipolar * (one_way - outputs[n]));
            }
        } else {
            for (std::size_t n = 0; n < count; ++n) {
                const double one_way = scale * (outputs[n] + lift);
                const double output = outputs[n] + unipolar * (one_way - outputs[n]);
                sums[n] += share * strength.at(from + n)
                           * (bend == 0.0 ? output : bent(output, bend));
            }
        }
        from += count;
    }
    offset.added = share * strength.at(frames - 1)
                   * offset.shape.next(source.ago(first - (frames - 1)));
}

bool DestinationValues::unmodulated(Index destination) const noexcept EVENFLOW_REALTIME
{
    const Destination& asked = destinations_[destination];
    return asked.offsets.empty() && !asked.mapping && asked.leaving.settled()
           && asked.leaving.value() == 0.0;
}

DestinationBlock DestinationValues::at(Index destination) const noexcept EVENFLOW_REALTIME
{
    return destinations_[destination].block;
}

double DestinationValues::last(Index destination) const noexcept EVENFLOW_REALTIME
{
    return destinations_[destination].last;
}

// ---- Across an edit -------------------------------------------------------------

void DestinationValues::take_over_from(const DestinationValues& previous) noexcept
    EVENFLOW_REALTIME
{
    std::size_t next = 0;
    for (Source& source : sources_) {
        const std::size_t place = find_from(previous.sources_, source.id, next);
        if (place < previous.sources_.size()) {
            source.take_over_from(previous.sources_[place]);
            next = place + 1;
        }
    }
    next = 0;
    for (Destination& destination : destinations_) {
        const std::size_t place = find_if_from(
            previous.destinations_, next,
            [&destination](const Destination& old) noexcept EVENFLOW_REALTIME {
                return old.reading == destination.reading && old.id == destination.id;
            });
        if (place < previous.destinations_.size()) {
            destination.take_over_from(previous.destinations_[place]);
            next = place + 1;
        } else if (destination.reading != 0) {
            // Its Destination took over before it, with all that it needs.
            const std::size_t own = find_from(previous.destinations_, destination.id, 0);
            if (own < previous.destinations_.size()) {
                destination.take_over_from(previous.destinations_[own]);
            }
        }
    }
}

void DestinationValues::Destination::take_over_from(const Destination& previous) noexcept
    EVENFLOW_REALTIME
{
    base_ramp = previous.base_ramp;
    last = previous.last;
    shown = previous.shown;
    // Its Amounts that are here go on, the others' part is left to fade out, and
    // those that are only here start from nothing. Where the audio is now earlier
    // or later (LAT-2), each is another Amount, in its own time.
    const bool in_time = lateness == previous.lateness;
    for (Offset& offset : offsets) {
        offset.share.set_target(0.0, 0);
    }
    double left = previous.leaving.value();
    std::size_t next = 0;
    for (const Offset& old : previous.offsets) {
        const std::size_t place = find_from(offsets, old.id, next);
        if (place < offsets.size()) {
            offsets[place].shape.take_over_from(old.shape);
            offsets[place].follow = old.follow;
            next = place + 1;
        }
        if (place < offsets.size() && in_time) {
            offsets[place].share = old.share;
            offsets[place].added = old.added;
        } else {
            left += old.added;
        }
    }
    if (mapping) {
        mapping->share.set_target(0.0, 0);
    }
    if (previous.mapping) {
        const RangeMapping& old = *previous.mapping;
        if (mapping && mapping->id == old.id) {
            mapping->shape.take_over_from(old.shape);
            mapping->low_ramp = old.low_ramp;
            mapping->high_ramp = old.high_ramp;
        }
        if (mapping && mapping->id == old.id && in_time) {
            mapping->share = old.share;
            mapping->added = old.added;
        } else {
            left += old.added;
        }
    }
    leaving = {};
    leaving.set_target(left, 0);
}

std::optional<double>
DestinationValues::modulated(const ModulationDestination& destination) const noexcept
{
    const std::size_t place = find_from(destinations_, destination, 0);
    const double value = place < destinations_.size()
                             ? destinations_[place].shown.read()
                             : std::numeric_limits<double>::quiet_NaN();
    return std::isnan(value) ? std::nullopt : std::optional<double>(value);
}

std::optional<double>
DestinationValues::modulated_setting(const ModulationDestination& destination) const noexcept
{
    const std::size_t place = find_from(destinations_, destination, 0);
    if (place == destinations_.size()) {
        return std::nullopt;
    }
    const double value = destinations_[place].shown.read();
    if (std::isnan(value)) {
        return std::nullopt;
    }
    return destinations_[place].range.curve == DestinationRange::Curve::volume
               ? gain_to_db(value)
               : value;
}

} // namespace evenflow::engine
