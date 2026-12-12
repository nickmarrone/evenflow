// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/destination_values.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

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
    return curve == Curve::volume ? std::cbrt(part) : part;
}

double DestinationRange::value_at(double travel) const noexcept EVENFLOW_REALTIME
{
    return curve == Curve::volume ? volume_gain_at(travel) : min + travel * (max - min);
}

double DestinationRange::travel_of_setting(double setting) const noexcept
{
    return curve == Curve::volume ? volume_travel(setting) : (setting - min) / (max - min);
}

double DestinationRange::setting_at(double travel) const noexcept
{
    return curve == Curve::volume ? volume_db_at(travel) : value_at(travel);
}

namespace {

// Where the item of `items` with this id is, or items.size(). Two graphs hold
// mostly the same things in the same order, so the search starts at `from`,
// after the item found last.
template <typename Item, typename Id>
std::size_t find_from(const std::vector<Item>& items, const Id& id, std::size_t from) noexcept
    EVENFLOW_REALTIME
{
    const std::size_t count = items.size();
    for (std::size_t n = 0; n < count; ++n) {
        const std::size_t place = (from + n) % count;
        if (items[place].id == id) {
            return place;
        }
    }
    return count;
}

} // namespace

// ---- Compiling ----------------------------------------------------------------

void DestinationValues::add_lfo(const Lfo& lfo)
{
    lfos_.push_back({.id = lfo.id, .rate_hz = lfo.rate_hz, .output = {}});
}

DestinationValues::Index DestinationValues::add(const ModulationDestination& destination,
                                                const DestinationRange& range)
{
    destinations_.push_back({.id = destination, .range = range});
    return destinations_.size() - 1;
}

void DestinationValues::connect(const ModulationAmount& amount)
{
    const std::size_t source = find_from(lfos_, amount.source, 0);
    const std::size_t place = find_from(destinations_, amount.destination, 0);
    if (source >= lfos_.size() || place >= destinations_.size()) {
        return;
    }
    Destination& destination = destinations_[place];
    if (amount.mode == ModulationMode::offset) {
        destination.offsets.push_back(
            {.id = amount.id, .source = source, .strength = amount.strength});
        return;
    }
    const DestinationRange& range = destination.range;
    destination.mapping = RangeMapping{.id = amount.id,
                                       .source = source,
                                       .low = range.travel_of_setting(amount.minimum),
                                       .high = range.travel_of_setting(amount.maximum)};
}

void DestinationValues::reserve_block(std::size_t frames)
{
    for (LfoSource& lfo : lfos_) {
        lfo.output.resize(std::max(frames, lfo.output.size()));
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

void DestinationValues::LfoSource::run(std::size_t frames, double seconds_per_frame) noexcept
    EVENFLOW_REALTIME
{
    const double step = rate_hz * seconds_per_frame;
    for (std::size_t n = 0; n < frames; ++n) {
        output[n] = std::sin(2.0 * std::numbers::pi * phase);
        phase += step;
        phase -= std::floor(phase);
    }
}

void DestinationValues::run(std::size_t frames, double seconds_per_frame,
                            std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    for (LfoSource& lfo : lfos_) {
        lfo.run(frames, seconds_per_frame);
    }
    for (Destination& destination : destinations_) {
        run(destination, frames, ramp_frames);
    }
}

void DestinationValues::run(Destination& destination, std::size_t frames,
                            std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    GainRamp& base = destination.base_ramp;
    GainRamp& leaving = destination.leaving;
    const DestinationRange& range = destination.range;
    double* const values = destination.values.data();
    base.set_target(destination.base, range.smoothed ? ramp_frames : 0);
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
        const double* const source = lfos_[mapping.source].output.data();
        mapping.low_ramp.set_target(mapping.low, ramp_frames);
        mapping.high_ramp.set_target(mapping.high, ramp_frames);
        mapping.share.set_target(1.0, ramp_frames);
        const double control = range.travel_of(base.value());
        for (std::size_t n = 0; n < frames; ++n) {
            const double low = mapping.low_ramp.next();
            const double high = mapping.high_ramp.next();
            const double part = 0.5 * (source[n] + 1.0); // a bipolar Source's, 0 to 1
            const double share = mapping.share.next();
            values[n] = (1.0 - share) * values[n] + share * (low + part * (high - low));
        }
        mapping.added = values[frames - 1] - control;
    }
    for (Offset& offset : destination.offsets) {
        const double* const source = lfos_[offset.source].output.data();
        offset.ramp.set_target(offset.strength, ramp_frames);
        for (std::size_t n = 0; n < frames; ++n) {
            values[n] += offset.ramp.next() * source[n];
        }
        offset.added = offset.ramp.value() * source[frames - 1];
    }
    if (!leaving.settled()) {
        for (std::size_t n = 0; n < frames; ++n) {
            values[n] += leaving.next();
        }
    }
    bool clamped = false;
    for (std::size_t n = 0; n < frames; ++n) {
        clamped = clamped || values[n] < 0.0 || values[n] > 1.0;
        values[n] = range.value_at(std::clamp(values[n], 0.0, 1.0));
    }
    destination.block = {.steady = false, .values = values, .clamped = clamped};
    destination.shown.publish(values[frames - 1]);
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

// ---- Across an edit -------------------------------------------------------------

void DestinationValues::take_over_from(const DestinationValues& previous) noexcept
    EVENFLOW_REALTIME
{
    std::size_t next = 0;
    for (LfoSource& lfo : lfos_) {
        const std::size_t place = find_from(previous.lfos_, lfo.id, next);
        if (place < previous.lfos_.size()) {
            lfo.phase = previous.lfos_[place].phase;
            next = place + 1;
        }
    }
    next = 0;
    for (Destination& destination : destinations_) {
        const std::size_t place = find_from(previous.destinations_, destination.id, next);
        if (place < previous.destinations_.size()) {
            destination.take_over_from(previous.destinations_[place]);
            next = place + 1;
        }
    }
}

void DestinationValues::Destination::take_over_from(const Destination& previous) noexcept
    EVENFLOW_REALTIME
{
    base_ramp = previous.base_ramp;
    shown = previous.shown;
    // Its Amounts that are here go on, the others' part is left to fade out, and
    // those that are only here start from nothing.
    for (Offset& offset : offsets) {
        offset.ramp.set_target(0.0, 0);
    }
    double left = previous.leaving.value();
    std::size_t next = 0;
    for (const Offset& old : previous.offsets) {
        const std::size_t place = find_from(offsets, old.id, next);
        if (place < offsets.size()) {
            offsets[place].ramp = old.ramp;
            offsets[place].added = old.added;
            next = place + 1;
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
            mapping->low_ramp = old.low_ramp;
            mapping->high_ramp = old.high_ramp;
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

} // namespace evenflow::engine
