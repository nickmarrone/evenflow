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

DestinationValues::SourceIndex DestinationValues::add_modulator(const Modulator& modulator,
                                                                Tick ticks_per_bar,
                                                                std::optional<TrackId> owner)
{
    Source source{.id = modulator.id, .unipolar = modulator.unipolar(), .on = modulator.on};
    if (const Lfo* const lfo = modulator.lfo()) {
        source.lfo = LfoPlayer(*lfo, ticks_per_bar, static_cast<std::uint64_t>(modulator.id));
        source.settings = *lfo;
    }
    if (const Envelope* const envelope = modulator.envelope()) {
        source.envelope = EnvelopePlayer(*envelope);
        source.envelope_settings = *envelope;
    }
    if (const StepSequencer* const sequencer = modulator.step_sequencer()) {
        source.sequencer = StepSequencerPlayer(*sequencer, ticks_per_bar,
                                               static_cast<std::uint64_t>(modulator.id));
        source.sequencer_settings = *sequencer;
    }
    source.trigger = modulator.trigger;
    if (!source.trigger.track) {
        source.trigger.track = owner;
    }
    const auto settings = modulator_settings(modulator.kind);
    for (std::size_t n = 0; n < settings.size(); ++n) {
        const Index index =
            add(ModulatorSettingDestination{modulator.id, n}, settings[n].range());
        destinations_[index].base = destinations_[index].last = modulator_setting(modulator, n);
        const SettingLink link{.setting = n, .destination = index};
        if (n == ModulatorSetting::level) {
            source.level = link;
        } else if (n == ModulatorSetting::bias) {
            source.bias = link;
        } else {
            source.links.push_back(link);
        }
    }
    sources_.push_back(std::move(source));
    return sources_.size() - 1;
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
    return destinations_.size() - 1;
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
    // Down from each Destination to the strengths and the Sources it needs, and
    // from each Source to its settings, without recursion: a chain of Amounts can
    // be of any length. The Destinations are numbered first, then the Sources.
    const std::size_t count = destinations_.size() + sources_.size();
    const auto is_source = [this](std::size_t node) { return node >= destinations_.size(); };
    // What the node needs, one at a time, as `next` counts them.
    const auto needs = [&](std::size_t node, std::size_t next) -> std::optional<std::size_t> {
        if (is_source(node)) {
            const Source& source = sources_[node - destinations_.size()];
            const std::size_t own = std::size_t{source.level ? 1U : 0U} + std::size_t{source.bias ? 1U : 0U};
            if (next < own) {
                return next == 0 && source.level ? source.level->destination
                                                 : source.bias->destination;
            }
            next -= own;
            return next < source.links.size()
                       ? std::optional<std::size_t>(source.links[next].destination)
                       : std::nullopt;
        }
        const Destination& destination = destinations_[node];
        const std::size_t offsets = destination.offsets.size();
        if (next < offsets) {
            return destination.offsets[next].strength;
        }
        if (next < 2 * offsets) {
            return destinations_.size() + destination.offsets[next - offsets].source;
        }
        if (next == 2 * offsets && destination.mapping) {
            return destinations_.size() + destination.mapping->source;
        }
        return std::nullopt;
    };
    // The need that closes a loop, as it is found to.
    const auto closes = [&](std::size_t node, std::size_t next) {
        if (is_source(node)) {
            Source& source = sources_[node - destinations_.size()];
            const std::size_t own = std::size_t{source.level ? 1U : 0U} + std::size_t{source.bias ? 1U : 0U};
            SettingLink& link = next < own ? (next == 0 && source.level ? *source.level
                                                                        : *source.bias)
                                           : source.links[next - own];
            link.closes_loop = true;
        } else if (next < destinations_[node].offsets.size()) {
            destinations_[node].offsets[next].closes_loop = true;
        }
        // A Source that is not run yet is read where it was a block before.
    };
    enum class Mark : std::uint8_t { untouched, open, placed };
    struct Visit {
        std::size_t node = 0;
        std::size_t next = 0; // of what it needs
    };
    std::vector<Mark> marks(count, Mark::untouched);
    std::vector<Visit> path;
    const auto enter = [&](std::size_t node) {
        marks[node] = Mark::open;
        path.push_back({.node = node});
    };
    order_.clear();
    for (Destination& destination : destinations_) {
        for (Offset& offset : destination.offsets) {
            offset.closes_loop = false;
        }
    }
    for (std::size_t first = 0; first < count; ++first) {
        if (marks[first] == Mark::untouched) {
            enter(first);
        }
        while (!path.empty()) {
            Visit& visit = path.back();
            const std::size_t node = visit.node;
            const std::size_t next = visit.next++;
            const std::optional<std::size_t> needed = needs(node, next);
            if (!needed) {
                marks[node] = Mark::placed;
                order_.push_back({.source = is_source(node),
                                  .index = is_source(node) ? node - destinations_.size() : node});
                path.pop_back();
                continue;
            }
            // One that is open needs this one, in turn.
            if (marks[*needed] == Mark::open) {
                closes(node, next);
            } else if (marks[*needed] == Mark::untouched) {
                enter(*needed); // may move `visit`
            }
        }
    }
}

void DestinationValues::spread_lateness()
{
    // Each Destination comes after the strengths it needs, so backwards it comes
    // before them. The strengths in a loop reach no audio, and stay at 0.
    for (auto step = order_.rbegin(); step != order_.rend(); ++step) {
        if (step->source) {
            continue;
        }
        const Destination& destination = destinations_[step->index];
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
        source.present.resize(std::max(frames, source.present.size()));
    }
    raw_.resize(std::max(frames, raw_.size()));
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

void DestinationValues::run(Source& source, std::size_t frames, const ModulationTime& time,
                            std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    source.presence.set_target(source.on ? 1.0 : 0.0, ramp_frames);
    source.steady = source.presence.settled();
    if (!source.steady) {
        for (std::size_t n = 0; n < frames; ++n) {
            source.present[n] = source.presence.next();
        }
    }
    if (source.lfo || source.envelope || source.sequencer) {
        if (source.sequencer) {
            ModulationTime own = time;
            own.starts = own.starts && source.trigger.kind == TriggerKind::transport;
            source.sequencer->start_block(own);
            run_sequencer(source, raw_.data(), frames);
        } else if (source.lfo) {
            // Only the transport starts it from where it would be if it had not
            // run before (MOD-21).
            ModulationTime own = time;
            own.starts = own.starts && source.trigger.kind == TriggerKind::transport;
            source.lfo->start_block(own, ramp_frames);
            run_lfo(source, raw_.data(), frames);
        } else {
            source.envelope->start_block(time);
            run_envelope(source, raw_.data(), frames);
        }
        const double low = source.unipolar ? 0.0 : -1.0;
        const auto level_at = [&](std::size_t n) noexcept EVENFLOW_REALTIME {
            return source.level ? setting_at(*source.level, n) : 1.0;
        };
        const auto bias_at = [&](std::size_t n) noexcept EVENFLOW_REALTIME {
            return source.bias ? setting_at(*source.bias, n) : 0.0;
        };
        for (std::size_t n = 0; n < frames; ++n) {
            source.put(std::clamp(raw_[n] * level_at(n) + bias_at(n), low, 1.0));
        }
    } else if (source.given != nullptr) {
        for (std::size_t n = 0; n < frames; ++n) {
            source.put(source.given[n]);
        }
        source.given = nullptr;
    } else {
        const double held = source.known > 0 ? source.ago(1) : 0.0;
        for (std::size_t n = 0; n < frames; ++n) {
            source.put(held);
        }
    }
    source.known = std::min(source.known + frames, source.output.size());
    source.shown.publish(source.ago(1));
}

template <typename Run>
void DestinationValues::run_between_presses(Source& source, std::size_t frames,
                                            std::size_t most, const Run& run) noexcept
    EVENFLOW_REALTIME
{
    std::size_t next = 0;
    for (std::size_t from = 0; from < frames;) {
        while (next < source.press_count && source.presses[next].frame <= from) {
            carry_out(source, source.presses[next++]);
        }
        std::size_t to = std::min(frames, from + most);
        if (next < source.press_count) {
            to = std::min(to, source.presses[next].frame);
        }
        run(from, to);
        from = to;
    }
    // Those on a frame past the run's end.
    while (next < source.press_count) {
        carry_out(source, source.presses[next++]);
    }
    source.press_count = 0;
}

void DestinationValues::run_lfo(Source& source, double* values, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    LfoPlayer& lfo = *source.lfo;
    const bool moves = std::ranges::any_of(
        source.links,
        [this](const SettingLink& link) noexcept EVENFLOW_REALTIME { return setting_moves(link); });
    if (!moves) {
        lfo.change(*source.settings); // back to its own, where modulation stopped
    }
    run_between_presses(source, frames, moves ? setting_frames : frames,
                        [&](std::size_t from, std::size_t to) noexcept EVENFLOW_REALTIME {
                            if (moves) {
                                Lfo settings = *source.settings;
                                for (const SettingLink& link : source.links) {
                                    set_lfo_setting(settings, link.setting,
                                                    setting_at(link, from));
                                }
                                lfo.change(settings);
                            }
                            for (std::size_t n = from; n < to; ++n) {
                                values[n] = lfo.next();
                            }
                        });
}

void DestinationValues::run_envelope(Source& source, double* values, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    EnvelopePlayer& envelope = *source.envelope;
    const bool moves = std::ranges::any_of(
        source.links,
        [this](const SettingLink& link) noexcept EVENFLOW_REALTIME { return setting_moves(link); });
    if (!moves) {
        envelope.change(*source.envelope_settings);
    }
    run_between_presses(source, frames, moves ? setting_frames : frames,
                        [&](std::size_t from, std::size_t to) noexcept EVENFLOW_REALTIME {
                            if (moves) {
                                Envelope settings = *source.envelope_settings;
                                for (const SettingLink& link : source.links) {
                                    set_envelope_setting(settings, link.setting,
                                                         setting_at(link, from));
                                }
                                envelope.change(settings);
                            }
                            for (std::size_t n = from; n < to; ++n) {
                                values[n] = envelope.next();
                            }
                        });
}

void DestinationValues::run_sequencer(Source& source, double* values, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    StepSequencerPlayer& sequencer = *source.sequencer;
    const bool moves = std::ranges::any_of(
        source.links,
        [this](const SettingLink& link) noexcept EVENFLOW_REALTIME { return setting_moves(link); });
    if (!moves) {
        sequencer.change(*source.sequencer_settings);
    }
    run_between_presses(source, frames, moves ? setting_frames : frames,
                        [&](std::size_t from, std::size_t to) noexcept EVENFLOW_REALTIME {
                            if (moves) {
                                StepSequencer settings = *source.sequencer_settings;
                                for (const SettingLink& link : source.links) {
                                    set_step_sequencer_setting(settings, link.setting,
                                                               setting_at(link, from));
                                }
                                sequencer.change(settings);
                            }
                            for (std::size_t n = from; n < to; ++n) {
                                values[n] = sequencer.next();
                            }
                        });
}

void DestinationValues::press(SourceIndex source, std::size_t frame, double velocity) noexcept
    EVENFLOW_REALTIME
{
    add_press(sources_[source], {.frame = frame, .velocity = velocity, .down = true});
}

void DestinationValues::let_go(SourceIndex source, std::size_t frame) noexcept EVENFLOW_REALTIME
{
    add_press(sources_[source], {.frame = frame, .down = false});
}

void DestinationValues::add_press(Source& source, const Press& press) noexcept EVENFLOW_REALTIME
{
    if (!source.lfo && !source.envelope && !source.sequencer) {
        return;
    }
    if (source.press_count == source.presses.size()) {
        // No room: what it does at once, so that a note's end is never lost.
        carry_out(source, press);
        return;
    }
    // After those of the same frame or before.
    std::size_t place = source.press_count;
    while (place > 0 && source.presses[place - 1].frame > press.frame) {
        source.presses[place] = source.presses[place - 1];
        --place;
    }
    source.presses[place] = press;
    ++source.press_count;
}

void DestinationValues::carry_out(Source& source, const Press& press) noexcept EVENFLOW_REALTIME
{
    if (!press.down) {
        if (source.held == 0) {
            return;
        }
        --source.held;
        if (source.held == 0 && source.envelope) {
            source.envelope->let_go();
        }
        return;
    }
    const bool already = source.held > 0;
    ++source.held;
    if (source.lfo) {
        source.lfo->retrigger();
    } else if (source.sequencer) {
        source.sequencer->retrigger();
    } else if (source.envelope && !(already && source.envelope->envelope().legato)) {
        source.envelope->start(press.velocity);
    }
}

bool DestinationValues::setting_moves(const SettingLink& link) const noexcept EVENFLOW_REALTIME
{
    // Only modulation: an edit of the setting itself reaches the waveform as the
    // compiled settings, which the LFO crosses over to in the ramp (LfoPlayer), rather
    // than as a value that ramps through every waveform on the way.
    return !unmodulated(link.destination);
}

double DestinationValues::setting_at(const SettingLink& link, std::size_t frame) const noexcept
    EVENFLOW_REALTIME
{
    const Destination& destination = destinations_[link.destination];
    return link.closes_loop ? destination.last : destination.block.at(frame);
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
    if (envelope && previous.envelope) {
        envelope->take_over_from(*previous.envelope);
    }
    if (sequencer && previous.sequencer) {
        sequencer->take_over_from(*previous.sequencer);
    }
    // What held it holds it still, if it has the same trigger; else it is let go.
    if (trigger == previous.trigger) {
        held = previous.held;
    } else if (envelope && previous.held > 0) {
        envelope->let_go();
    }
    presence = previous.presence;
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

void DestinationValues::retrigger(ModulatorId modulator, bool held) noexcept EVENFLOW_REALTIME
{
    const std::size_t place = find_from(sources_, ModulationSource{modulator}, 0);
    if (place < sources_.size()) {
        add_press(sources_[place], {.frame = 0, .down = held});
    }
}

void DestinationValues::run(std::size_t frames, const ModulationTime& time,
                            std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    // The transport presses an envelope it triggers as it starts, and lets it go
    // as it stops; starting again somewhere else, it does both. It starts an LFO
    // as it did before triggers (LfoPlayer::start_block()).
    const bool stops = was_playing_ && (!time.playing || time.starts);
    for (Source& source : sources_) {
        if (source.envelope && source.trigger.kind == TriggerKind::transport) {
            if (stops) {
                add_press(source, {.frame = 0, .down = false});
            }
            if (time.starts) {
                add_press(source, {.frame = 0, .down = true});
            }
        }
    }
    was_playing_ = time.playing;
    for (const Step step : order_) {
        if (step.source) {
            run(sources_[step.index], frames, time, ramp_frames);
            continue;
        }
        Destination& destination = destinations_[step.index];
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
            const double share = mapping.share.next() * source.presence_at(n);
            values[n] = (1.0 - share) * values[n] + share * (low + part * (high - low));
        }
        mapping.added = values[frames - 1] - control;
    }
    for (Offset& offset : destination.offsets) {
        const Source& source = sources_[offset.source];
        offset.shape.set_targets(ramp_frames);
        offset.share.set_target(1.0, ramp_frames);
        if (!offset.closes_loop && offset.share.settled() && offset.shape.settled()
            && source.steady) {
            add_settled(offset, values, frames, first);
            continue;
        }
        const Destination& strength = destinations_[offset.strength];
        if (offset.closes_loop) {
            offset.follow.set_target(strength.last, frames);
        }
        for (std::size_t n = 0; n < frames; ++n) {
            const double by = offset.closes_loop ? offset.follow.next() : strength.block.at(n);
            offset.added = offset.share.next() * source.presence_at(n) * by
                           * offset.shape.next(source.ago(first - n));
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
    const double share = offset.share.value() * source.presence.value();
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
    was_playing_ = previous.was_playing_;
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

std::optional<double> DestinationValues::output_of(ModulatorId modulator) const noexcept
{
    const auto found = std::ranges::find(sources_, ModulationSource{modulator}, &Source::id);
    const double value =
        found != sources_.end() ? found->shown.read() : std::numeric_limits<double>::quiet_NaN();
    return std::isnan(value) ? std::nullopt : std::optional<double>(value);
}

} // namespace evenflow::engine
