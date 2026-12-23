// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/destination_values.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>
#include <variant>

namespace evenflow::engine {

namespace {

// Between the travel from 0 to 1 and the part of the range from 0 to 1, for
// Curve::centred_cubic.
[[nodiscard]] double centred_part_at(double travel) noexcept EVENFLOW_REALTIME
{
    const double out = 2.0 * travel - 1.0;
    return 0.5 + 0.5 * out * out * out;
}
[[nodiscard]] double centred_travel_of(double part) noexcept EVENFLOW_REALTIME
{
    return 0.5 + 0.5 * std::cbrt(2.0 * part - 1.0);
}

} // namespace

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
    case Curve::centred_cubic:
        return centred_travel_of(part);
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
    case Curve::centred_cubic:
        return min + (max - min) * centred_part_at(travel);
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
    case Curve::centred_cubic:
        return centred_travel_of((setting - min) / (max - min));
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

// What a curve differs by from one clip to the next is no step if it is less.
constexpr double least_step = 0.01;

} // namespace

// ---- Compiling ----------------------------------------------------------------

DestinationValues::SourceIndex DestinationValues::add_modulator(const Modulator& modulator,
                                                                Tick ticks_per_bar,
                                                                std::optional<TrackId> owner,
                                                                double sample_rate)
{
    Source source{.id = modulator.id, .unipolar = modulator.unipolar(), .on = modulator.on};
    // Where it is from the start: a Destination may read it before it first runs.
    source.presence.set_target(source.on ? 1.0 : 0.0, 0);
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
    if (const RandomModulator* const random = modulator.random()) {
        source.random =
            RandomPlayer(*random, ticks_per_bar, static_cast<std::uint64_t>(modulator.id));
        source.random_settings = *random;
    }
    if (const Follower* const follower = modulator.follower()) {
        source.follower = FollowerPlayer(*follower, sample_rate);
        source.follower_settings = *follower;
        source.sample_rate = sample_rate;
        source.ticks_per_bar = ticks_per_bar;
    }
    if (modulator.of_clips()) {
        source.clips.emplace(std::vector<AutomationPlayer::OfClip>{}, ClipCurve::range);
    }
    source.ticks_per_bar = ticks_per_bar;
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

void DestinationValues::set_clip_curves(SourceIndex source,
                                        const std::vector<AutomationPlayer::OfClip>& clips)
{
    sources_[source].clips.emplace(clips, ClipCurve::range);
}

DestinationValues::SourceIndex DestinationValues::add_source(const ModulationSource& source)
{
    sources_.push_back({.id = source, .unipolar = is_unipolar(source)});
    return sources_.size() - 1;
}

DestinationValues::SourceIndex
DestinationValues::source_of(const ModulationSource& source) const noexcept
{
    return find_from(sources_, source, 0);
}

bool DestinationValues::has(const ModulationSource& source) const noexcept
{
    return find_from(sources_, source, 0) < sources_.size();
}

DestinationValues::SourceIndex DestinationValues::add_note_value(const NoteValueSource& source)
{
    return add_source(source);
}

void DestinationValues::set_voices(SourceIndex index, const NoteVoices& voices)
{
    Source& source = sources_[index];
    source.notes = &voices;
    source.copies = std::vector<VoiceCopy>(NoteVoices::count);
    const auto* const modulator = std::get_if<ModulatorId>(&source.id);
    for (std::size_t n = 0; n < NoteVoices::count; ++n) {
        // Random values of its own for each.
        const std::uint64_t seed =
            (modulator != nullptr ? static_cast<std::uint64_t>(*modulator) : 0U) + (n << 48U);
        VoiceCopy& copy = source.copies[n];
        if (source.settings) {
            copy.lfo = LfoPlayer(*source.settings, source.ticks_per_bar, seed);
        } else if (source.envelope_settings) {
            copy.envelope = EnvelopePlayer(*source.envelope_settings);
        } else if (source.sequencer_settings) {
            copy.sequencer =
                StepSequencerPlayer(*source.sequencer_settings, source.ticks_per_bar, seed);
        } else if (source.random_settings) {
            copy.random = RandomPlayer(*source.random_settings, source.ticks_per_bar, seed);
        }
    }
    source.lfo.reset();
    source.envelope.reset();
    source.sequencer.reset();
    source.random.reset();
}

DestinationValues::SourceIndex DestinationValues::add_source(const ModulationSource& source,
                                                             std::span<const Index> needs,
                                                             SourceFeed& feed)
{
    const SourceIndex added = add_source(source);
    for (const Index need : needs) {
        sources_[added].links.push_back({.destination = need});
    }
    sources_[added].feed = &feed;
    return added;
}

DestinationValues::Index DestinationValues::add_macro(MacroId macro, double value)
{
    const Index own = add(MacroDestination{macro}, DestinationRange::macro());
    destinations_[own].base = destinations_[own].last = value;
    const SourceIndex added = add_source(macro);
    sources_[added].macro = true;
    sources_[added].links.push_back({.destination = own});
    return own;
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
    schedule({});
    for (bool more = true; more;) {
        more = false;
        for (Destination& destination : destinations_) {
            const bool hears =
                std::ranges::any_of(destination.offsets,
                                    [this](const Offset& offset) {
                                        return sources_[offset.source].notes != nullptr
                                               || destinations_[offset.strength].hears_voices;
                                    })
                || (destination.mapping
                    && sources_[destination.mapping->source].notes != nullptr);
            more = more || hears != destination.hears_voices;
            destination.hears_voices = hears || destination.hears_voices;
        }
    }
}

std::vector<DestinationValues::Index> DestinationValues::add_lane(const AutomationLane& lane)
{
    std::vector<Index> places;
    for (Index n = 0; n < destinations_.size(); ++n) {
        Destination& destination = destinations_[n];
        if (destination.id == lane.destination) {
            destination.lane.emplace(LanePlace{
                .player = AutomationPlayer(lane.shared_points(), destination.range)});
            places.push_back(n);
        }
    }
    return places;
}

std::vector<DestinationValues::Index>
DestinationValues::add_clip_automation(const ModulationDestination& destination,
                                       const std::vector<AutomationPlayer::OfClip>& clips)
{
    std::vector<Index> places;
    for (Index n = 0; n < destinations_.size(); ++n) {
        if (destinations_[n].id == destination) {
            destinations_[n].clips.emplace(
                LanePlace{.player = AutomationPlayer(clips, destinations_[n].range)});
            places.push_back(n);
        }
    }
    return places;
}

bool DestinationValues::inner(const Destination& destination) const noexcept
{
    return std::holds_alternative<AmountDestination>(destination.id)
           || std::holds_alternative<ModulatorSettingDestination>(destination.id)
           || std::holds_alternative<MacroDestination>(destination.id);
}

void DestinationValues::set_use(Index destination, DestinationUse use)
{
    destinations_[destination].use = use;
}

const Follower* DestinationValues::follower(SourceIndex source) const noexcept
{
    return sources_[source].follower_settings ? &*sources_[source].follower_settings : nullptr;
}

void DestinationValues::set_tap(SourceIndex source, DestinationUse where, std::size_t lateness)
{
    sources_[source].tap = where;
    sources_[source].tap_lateness = lateness;
}

std::vector<std::size_t> DestinationValues::users_reached(SourceIndex source) const
{
    // Through the Amounts: from a Source to what they move; from a strength to what its
    // Amount moves; from a Modulator's setting to that Modulator, and from a Macro's value
    // to the Macro.
    std::vector<bool> seen_sources(sources_.size(), false);
    std::vector<bool> seen(destinations_.size(), false);
    std::vector<SourceIndex> sources{source};
    std::vector<Index> reached;
    std::vector<std::size_t> users;
    seen_sources[source] = true;
    const auto reach_destination = [&](Index index) {
        if (!seen[index]) {
            seen[index] = true;
            reached.push_back(index);
        }
    };
    while (!sources.empty() || !reached.empty()) {
        if (!sources.empty()) {
            const SourceIndex from = sources.back();
            sources.pop_back();
            for (Index n = 0; n < destinations_.size(); ++n) {
                const Destination& destination = destinations_[n];
                const bool moves =
                    std::ranges::any_of(destination.offsets,
                                        [from](const Offset& offset) { return offset.source == from; })
                    || (destination.mapping && destination.mapping->source == from);
                if (moves) {
                    reach_destination(n);
                }
            }
            continue;
        }
        const Index at = reached.back();
        reached.pop_back();
        const Destination& destination = destinations_[at];
        if (std::holds_alternative<AmountDestination>(destination.id)) {
            for (Index n = 0; n < destinations_.size(); ++n) {
                if (std::ranges::any_of(destinations_[n].offsets,
                                        [at](const Offset& offset) { return offset.strength == at; })) {
                    reach_destination(n);
                }
            }
        } else if (inner(destination)) { // a Modulator's setting, or a Macro
            for (SourceIndex n = 0; n < sources_.size(); ++n) {
                const Source& owner = sources_[n];
                const bool owns =
                    (owner.level && owner.level->destination == at)
                    || (owner.bias && owner.bias->destination == at)
                    || std::ranges::any_of(owner.links, [at](const SettingLink& link) {
                           return link.destination == at;
                       });
                if (owns && !seen_sources[n]) {
                    seen_sources[n] = true;
                    sources.push_back(n);
                }
            }
        } else if (std::ranges::find(users, destination.use.user) == users.end()) {
            users.push_back(destination.use.user);
        }
    }
    return users;
}

void DestinationValues::schedule(std::span<const std::size_t> stages)
{
    constexpr std::size_t never = std::numeric_limits<std::size_t>::max();
    const auto point_at = [stages](DestinationUse use) {
        return point_of(use.user < stages.size() ? stages[use.user] : 0, use.pass);
    };
    // Backwards, from what uses a value to what it needs: by when each must be
    // worked out. What nothing uses has no such time.
    std::vector<std::size_t> needed_by(destinations_.size(), never);
    std::vector<std::size_t> source_needed_by(sources_.size(), never);
    for (Index n = 0; n < destinations_.size(); ++n) {
        if (!inner(destinations_[n])) {
            needed_by[n] = point_at(destinations_[n].use);
        }
    }
    for (Source& source : sources_) {
        source.tap_point = source.tap ? point_at(*source.tap) + 1 : 0;
    }
    const auto own_links = [](Source& source, const auto& visit) {
        if (source.level) {
            visit(*source.level);
        }
        if (source.bias) {
            visit(*source.bias);
        }
        for (SettingLink& link : source.links) {
            visit(link);
        }
    };
    for (auto step = needs_order_.rbegin(); step != needs_order_.rend(); ++step) {
        if (step->source) {
            Source& source = sources_[step->index];
            // A follower's settings are needed only once it can run.
            const std::size_t by = std::max(source_needed_by[step->index], source.tap_point);
            own_links(source, [&](const SettingLink& link) {
                if (!link.closes_loop) {
                    needed_by[link.destination] = std::min(needed_by[link.destination], by);
                }
            });
            continue;
        }
        const Destination& destination = destinations_[step->index];
        const std::size_t by = needed_by[step->index];
        for (const Offset& offset : destination.offsets) {
            if (!offset.closes_loop) {
                needed_by[offset.strength] = std::min(needed_by[offset.strength], by);
            }
            source_needed_by[offset.source] = std::min(source_needed_by[offset.source], by);
        }
        if (destination.mapping) {
            std::size_t& source = source_needed_by[destination.mapping->source];
            source = std::min(source, by);
        }
    }
    // Forwards: where each is worked out, as soon as what it needs is there. What
    // would be too late for it is read where it was a block before.
    std::vector<std::size_t> points(destinations_.size(), 0);
    std::vector<std::size_t> source_points(sources_.size(), 0);
    order_.clear();
    for (const Step& step : needs_order_) {
        std::size_t point = 0;
        if (step.source) {
            Source& source = sources_[step.index];
            point = source.tap_point;
            const std::size_t by = std::max(source_needed_by[step.index], source.tap_point);
            own_links(source, [&](SettingLink& link) {
                link.cut = !link.closes_loop && points[link.destination] > by;
                if (!link.late()) {
                    point = std::max(point, points[link.destination]);
                }
            });
            source_points[step.index] = point;
        } else {
            Destination& destination = destinations_[step.index];
            const std::size_t by = needed_by[step.index];
            const auto source_in_time = [&](std::size_t source, ModulationLateness& late,
                                            std::size_t& shift) {
                // Read as late as the audio here, less as late as the Source's own.
                shift = std::min(sources_[source].tap_lateness, destination.lateness);
                late = {.frames = sources_[source].tap_lateness - shift};
                if (source_points[source] > by) {
                    late.block = true;
                    return;
                }
                point = std::max(point, source_points[source]);
            };
            for (Offset& offset : destination.offsets) {
                offset.strength_cut = !offset.closes_loop && points[offset.strength] > by;
                if (!offset.closes_loop && !offset.strength_cut) {
                    point = std::max(point, points[offset.strength]);
                }
                source_in_time(offset.source, offset.late, offset.shift);
                offset.late.block = offset.late.block || offset.closes_loop || offset.strength_cut;
            }
            if (destination.mapping) {
                source_in_time(destination.mapping->source, destination.mapping->late,
                               destination.mapping->shift);
            }
            points[step.index] = point;
        }
        order_.push_back({.source = step.source, .index = step.index, .point = point});
    }
    std::ranges::stable_sort(order_, {}, &Step::point);
}

std::optional<ModulationLateness> DestinationValues::lateness_of(AmountId amount) const noexcept
{
    for (const Destination& destination : destinations_) {
        for (const Offset& offset : destination.offsets) {
            if (offset.id == amount) {
                return offset.late;
            }
        }
        if (destination.mapping && destination.mapping->id == amount) {
            return destination.mapping->late;
        }
    }
    return std::nullopt;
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
    needs_order_.clear();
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
                needs_order_.push_back({.source = is_source(node),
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
    for (auto step = needs_order_.rbegin(); step != needs_order_.rend(); ++step) {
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
    if (clips) {
        clips->reserve(0, frames);
    }
    if (!copies.empty() && voice_room < frames) {
        voiced.assign(copies.size() * frames, 0.0);
        voice_room = frames;
    }
}

void DestinationValues::Source::reserve_delay(bool synced_may_be, Tick bar)
{
    // A bar at the slowest tempo, or the longest delay in seconds.
    const double seconds =
        synced_may_be ? std::max(Follower::max_delay_s,
                                 static_cast<double>(bar) / static_cast<double>(ticks_per_quarter_note)
                                     * 60.0 * 100.0 / Tempo::min_hundredths_of_bpm)
                      : Follower::max_delay_s;
    const auto length = static_cast<std::size_t>(std::ceil(seconds * sample_rate)) + 1;
    if (delayed.size() < length) {
        delayed.assign(length, 0.0F);
        delayed_at = 0;
    }
}

void DestinationValues::reserve_block(std::size_t frames)
{
    for (Source& source : sources_) {
        source.reserve_block(frames);
        if (source.follower_settings) {
            const Follower& follower = *source.follower_settings;
            const auto modulated = [&](std::size_t setting) {
                return std::ranges::any_of(source.links, [&](const SettingLink& link) {
                    return link.setting == setting && !unmodulated(link.destination);
                });
            };
            const bool synced_may_be =
                follower.delay_synced || modulated(FollowerSetting::delay_synced);
            if (synced_may_be || follower.delay_s > 0.0 || modulated(FollowerSetting::delay)) {
                source.reserve_delay(synced_may_be, source.ticks_per_bar);
            }
        }
        source.present.resize(std::max(frames, source.present.size()));
    }
    raw_.resize(std::max(frames, raw_.size()));
    for (Destination& destination : destinations_) {
        destination.values.resize(std::max(frames, destination.values.size()));
        if (destination.lane) {
            destination.lane->player.reserve(destination.lateness, frames);
        }
        if (destination.clips) {
            destination.clips->player.reserve(destination.lateness, frames);
        }
        if (destination.hears_voices) {
            destination.travels.resize(std::max(frames, destination.travels.size()));
        }
    }
}

// ---- The block ----------------------------------------------------------------

void DestinationValues::set_base(Index destination, double value) noexcept EVENFLOW_REALTIME
{
    destinations_[destination].base = value;
}

void DestinationValues::set_lane_counts(Index destination, bool counts,
                                        std::optional<std::size_t> from) noexcept
    EVENFLOW_REALTIME
{
    if (destinations_[destination].lane) {
        destinations_[destination].lane->player.set_counts(counts, from);
    }
}

void DestinationValues::set_clip_parts(Index destination,
                                       std::span<const ClipPart> parts) noexcept EVENFLOW_REALTIME
{
    if (destinations_[destination].clips) {
        destinations_[destination].clips->parts = parts;
    }
}

void DestinationValues::set_source_parts(SourceIndex source,
                                         std::span<const ClipPart> parts) noexcept
    EVENFLOW_REALTIME
{
    sources_[source].parts = parts;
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
    source.leaving.set_target(0.0, ramp_frames);
    if (source.notes != nullptr) {
        run_voices(source, frames, time, ramp_frames);
    } else if (source.lfo || source.envelope || source.sequencer || source.random
               || source.follower || source.clips) {
        if (source.clips) {
            run_clips(source, raw_.data(), frames, ramp_frames);
        } else if (source.follower) {
            run_follower(source, raw_.data(), frames);
        } else if (source.sequencer) {
            ModulationTime own = time;
            own.starts = own.starts && source.trigger.kind == TriggerKind::transport;
            source.sequencer->start_block(own);
            run_sequencer(source, raw_.data(), frames);
        } else if (source.random) {
            // What is synced has no trigger but the transport.
            ModulationTime own = time;
            own.starts = own.starts
                         && (source.random_settings->synced
                             || source.trigger.kind == TriggerKind::transport);
            source.random->start_block(own, ramp_frames);
            run_random(source, raw_.data(), frames);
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
            const double output = std::clamp(raw_[n] * level_at(n) + bias_at(n), low, 1.0);
            source.put(output + source.leaving.next() * (source.left_at - output));
        }
    } else if (source.macro) {
        const SettingLink& link = source.links.front();
        const Destination& own = destinations_[link.destination];
        if (link.late()) {
            source.follow.set_target(own.last, frames);
            for (std::size_t n = 0; n < frames; ++n) {
                source.put(source.follow.next());
            }
        } else {
            for (std::size_t n = 0; n < frames; ++n) {
                source.put(own.block.at(n));
            }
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
                            lfo.run({values + from, to - from});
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
                            envelope.run({values + from, to - from});
                        });
}

void DestinationValues::run_clips(Source& source, double* values, std::size_t frames,
                                  std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    AutomationPlayer& clips = *source.clips;
    const bool edited = !clips.goes_on();
    const std::span<const ClipPart> parts = std::exchange(source.parts, {});
    clips.run(frames, parts, ramp_frames);
    // Up to where the part goes, and which clip's it is.
    std::size_t part_end = parts.empty() ? frames : 0;
    std::size_t next = 0;
    for (std::size_t n = 0; n < frames; ++n) {
        bool another = n == 0 && edited;
        while (n >= part_end && next < parts.size()) {
            const ClipPart& part = parts[next];
            another = another || part.starts || part.clip != source.by_clip;
            source.by_clip = part.clip;
            part_end += part.frames;
            ++next;
        }
        const AutomationPlayer::Moment moment = clips.ago(frames - n);
        const double value = moment.counts ? 2.0 * moment.travel - 1.0 : 0.0;
        another = another || moment.counts != source.had_curve;
        source.had_curve = moment.counts;
        if (another && std::abs(value - source.by_clips) > least_step) {
            // From one to the other in a ramp (CLM-3).
            source.clips_left = source.by_clips;
            source.clips_leaving = {};
            source.clips_leaving.set_target(1.0, 0);
            source.clips_leaving.set_target(0.0, ramp_frames);
        }
        source.by_clips = value + source.clips_leaving.next() * (source.clips_left - value);
        values[n] = source.by_clips;
    }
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

void DestinationValues::run_random(Source& source, double* values, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    RandomPlayer& random = *source.random;
    const bool moves = std::ranges::any_of(
        source.links,
        [this](const SettingLink& link) noexcept EVENFLOW_REALTIME { return setting_moves(link); });
    if (!moves) {
        random.change(*source.random_settings);
    }
    run_between_presses(source, frames, moves ? setting_frames : frames,
                        [&](std::size_t from, std::size_t to) noexcept EVENFLOW_REALTIME {
                            if (moves) {
                                RandomModulator settings = *source.random_settings;
                                for (const SettingLink& link : source.links) {
                                    set_random_setting(settings, link.setting,
                                                       setting_at(link, from));
                                }
                                random.change(settings);
                            }
                            random.run({values + from, to - from});
                        });
}

std::size_t DestinationValues::delay_frames(const Source& source, const Follower& settings) const
    noexcept EVENFLOW_REALTIME
{
    if (source.delayed.empty()) {
        return 0;
    }
    double frames = settings.delay_s * source.sample_rate;
    if (settings.delay_synced) {
        frames = time_.ticks_per_frame > 0.0
                     ? static_cast<double>(settings.delay_note.ticks(time_.ticks_per_bar))
                           / time_.ticks_per_frame
                     : 0.0;
    }
    const double most = static_cast<double>(source.delayed.size() - 1);
    return frames > 0.0 ? static_cast<std::size_t>(std::lround(std::min(frames, most))) : 0;
}

namespace {
// The time `frames` frames into the run that `time` is for.
ModulationTime later(ModulationTime time, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (time.playing) {
        const double into = time.into_tick + time.ticks_per_frame * static_cast<double>(frames);
        const double whole = std::floor(into);
        time.tick += static_cast<Tick>(whole);
        time.into_tick = into - whole;
    }
    time.starts = false;
    return time;
}

double value_of(const ModulationSource& source, std::uint8_t pitch, std::uint8_t velocity,
                double random) noexcept EVENFLOW_REALTIME
{
    const auto* const note = std::get_if<NoteValueSource>(&source);
    if (note == nullptr) {
        return 0.0;
    }
    switch (note->value) {
    case NoteValue::velocity:
        return std::clamp((static_cast<double>(velocity) - 1.0) / 126.0, 0.0, 1.0);
    case NoteValue::pitch:
        return std::clamp((static_cast<double>(pitch) - NoteValueSource::middle_pitch)
                              / (12.0 * NoteValueSource::pitch_octaves),
                          -1.0, 1.0);
    case NoteValue::random:
        break;
    }
    return random;
}
} // namespace

void DestinationValues::Source::leave() noexcept EVENFLOW_REALTIME
{
    if (known > 0) {
        left_at = ago(1);
        leaving = {};
        leaving.set_target(1.0, 0);
    }
}

void DestinationValues::follow(Source& source, std::optional<std::size_t> voice,
                               std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    // From nothing it starts at once, with the note. Of several notes on one frame only
    // the last is ever heard.
    if (source.followed && source.heard && voice) {
        source.leave();
        source.leaving.set_target(0.0, fade_frames);
    }
    source.followed = voice;
    source.heard = false;
}

double DestinationValues::setting_for(const Source& source, std::size_t voice,
                                      const SettingLink& link, std::size_t frame) const noexcept
    EVENFLOW_REALTIME
{
    return !link.late() && destinations_[link.destination].hears_voices
               ? voice_at(link.destination, source.notes->track(), voice, frame)
               : setting_at(link, frame);
}

void DestinationValues::set_copy(const Source& source, std::size_t voice, VoiceCopy& copy,
                                 std::size_t frame, bool moves) const noexcept EVENFLOW_REALTIME
{
    if (copy.lfo) {
        Lfo settings = *source.settings;
        for (const SettingLink& link : source.links) {
            if (moves) {
                set_lfo_setting(settings, link.setting, setting_for(source, voice, link, frame));
            }
        }
        copy.lfo->change(settings);
    } else if (copy.envelope) {
        Envelope settings = *source.envelope_settings;
        for (const SettingLink& link : source.links) {
            if (moves) {
                set_envelope_setting(settings, link.setting, setting_for(source, voice, link, frame));
            }
        }
        copy.envelope->change(settings);
    } else if (copy.sequencer) {
        StepSequencer settings = *source.sequencer_settings;
        for (const SettingLink& link : source.links) {
            if (moves) {
                set_step_sequencer_setting(settings, link.setting, setting_for(source, voice, link, frame));
            }
        }
        copy.sequencer->change(settings);
    } else if (copy.random) {
        RandomModulator settings = *source.random_settings;
        for (const SettingLink& link : source.links) {
            if (moves) {
                set_random_setting(settings, link.setting, setting_for(source, voice, link, frame));
            }
        }
        copy.random->change(settings);
    }
}

void DestinationValues::run_copy(Source& source, std::size_t voice, std::size_t frames,
                                 const ModulationTime& time, std::size_t ramp_frames,
                                 bool moves) noexcept EVENFLOW_REALTIME
{
    VoiceCopy& copy = source.copies[voice];
    double* const values = source.voiced.data() + voice * source.voice_room;
    const auto start_block = [&](const ModulationTime& now) noexcept EVENFLOW_REALTIME {
        if (copy.lfo) {
            copy.lfo->start_block(now, ramp_frames);
        } else if (copy.envelope) {
            copy.envelope->start_block(now);
        } else if (copy.sequencer) {
            copy.sequencer->start_block(now);
        } else if (copy.random) {
            copy.random->start_block(now, ramp_frames);
        }
    };
    // Its note starts it, never the transport.
    ModulationTime own = time;
    own.starts = false;
    start_block(own);
    const std::span<const NoteVoices::Event> events = source.notes->events();
    const auto next_event = [&](std::size_t n) noexcept EVENFLOW_REALTIME {
        while (n < events.size() && events[n].voice != voice) {
            ++n;
        }
        return n;
    };
    std::size_t next = next_event(0);
    while (next < events.size() && events[next].frame < first_) {
        next = next_event(next + 1); // in the run before
    }
    const std::size_t most = moves ? setting_frames : frames;
    for (std::size_t from = 0; from < frames;) {
        for (; next < events.size() && events[next].frame <= first_ + from;
             next = next_event(next + 1)) {
            const NoteVoices::Event& event = events[next];
            if (!event.starts) {
                if (copy.envelope) {
                    copy.envelope->let_go();
                }
                continue;
            }
            copy.running = true;
            copy.value = value_of(source.id, event.pitch, event.velocity, event.random);
            if (copy.lfo) {
                copy.lfo->restart();
            } else if (copy.envelope) {
                copy.envelope->restart();
            } else if (copy.sequencer) {
                copy.sequencer->restart();
            } else if (copy.random) {
                // Its note's own random value picks the sequence.
                copy.random->restart(std::bit_cast<std::uint64_t>(event.random));
            }
            start_block(later(time, from));
            if (copy.envelope) {
                set_copy(source, voice, copy, from, moves);
                copy.envelope->start(static_cast<double>(event.velocity) / 127.0);
            }
        }
        std::size_t to = std::min(frames, from + most);
        if (next < events.size()) {
            to = std::min<std::size_t>(to, events[next].frame - first_);
        }
        if (!copy.running) {
            std::fill(values + from, values + to, 0.0);
            from = to;
            continue;
        }
        set_copy(source, voice, copy, from, moves);
        const std::span<double> outputs{values + from, to - from};
        if (copy.lfo) {
            copy.lfo->run(outputs);
        } else if (copy.envelope) {
            copy.envelope->run(outputs);
        } else if (copy.sequencer) {
            for (double& output : outputs) {
                output = copy.sequencer->next();
            }
        } else if (copy.random) {
            copy.random->run(outputs);
        } else {
            std::ranges::fill(outputs, copy.value);
        }
        from = to;
    }
    if (source.level && source.bias) {
        const double low = source.unipolar ? 0.0 : -1.0;
        // Most of the time they stand still, for every voice.
        const auto stands = [this](const SettingLink& link) noexcept EVENFLOW_REALTIME {
            const Destination& destination = destinations_[link.destination];
            return link.late() || (!destination.hears_voices && destination.block.steady);
        };
        if (stands(*source.level) && stands(*source.bias)) {
            const double level = setting_at(*source.level, 0);
            const double bias = setting_at(*source.bias, 0);
            for (std::size_t n = 0; n < frames; ++n) {
                values[n] = std::clamp(values[n] * level + bias, low, 1.0);
            }
            copy.last = values[frames - 1];
            return;
        }
        for (std::size_t n = 0; n < frames; ++n) {
            values[n] = std::clamp(values[n] * setting_for(source, voice, *source.level, n)
                                       + setting_for(source, voice, *source.bias, n),
                                   low, 1.0);
        }
    }
    copy.last = values[frames - 1];
}

void DestinationValues::run_voices(Source& source, std::size_t frames, const ModulationTime& time,
                                   std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    const NoteVoices& notes = *source.notes;
    // Another voice is heard "in a few milliseconds" (VOX-4).
    constexpr double fade_s = 0.005;
    const std::size_t fade_frames =
        time.seconds_per_frame > 0.0
            ? static_cast<std::size_t>(std::lround(fade_s / time.seconds_per_frame))
            : 0;
    if (first_ == 0) {
        for (std::size_t n = 0; n < source.copies.size(); ++n) {
            VoiceCopy& copy = source.copies[n];
            if (notes.in_use_before()[n] && !copy.running) {
                // It was not here when the note started.
                const NoteVoices::Voice& voice = notes.voice(n);
                copy.value = value_of(source.id, voice.pitch, voice.velocity, voice.random);
            }
            copy.running = notes.in_use_before()[n];
        }
        if (source.followed != notes.followed_before()) {
            follow(source, notes.followed_before(), fade_frames);
        }
    }
    const std::span<const NoteVoices::Event> events = notes.events();
    std::bitset<NoteVoices::count> touched;
    std::size_t next = 0;
    while (next < events.size() && events[next].frame < first_) {
        ++next;
    }
    for (std::size_t n = next; n < events.size() && events[n].frame < first_ + frames; ++n) {
        touched[events[n].voice] = true;
    }
    const bool moves = std::ranges::any_of(
        source.links,
        [this](const SettingLink& link) noexcept EVENFLOW_REALTIME { return setting_moves(link); });
    for (std::size_t n = 0; n < source.copies.size(); ++n) {
        VoiceCopy& copy = source.copies[n];
        copy.ran = copy.running || touched[n];
        if (copy.ran) {
            run_copy(source, n, frames, time, ramp_frames, moves);
        }
        copy.shown.publish(copy.running ? source.voiced[n * source.voice_room + frames - 1]
                                        : std::numeric_limits<double>::quiet_NaN());
    }
    for (std::size_t n = 0; n < frames; ++n) {
        for (; next < events.size() && events[next].frame <= first_ + n; ++next) {
            if (events[next].starts) {
                follow(source, events[next].voice, fade_frames);
            }
        }
        // With no note it stays where it was.
        const double output = source.followed
                                  ? source.voiced[*source.followed * source.voice_room + n]
                              : source.known > 0 || n > 0 ? source.last_put()
                                                          : 0.0;
        source.heard = true;
        source.put(source.followed
                       ? output + source.leaving.next() * (source.left_at - output)
                       : output);
    }
}

std::bitset<NoteVoices::count> DestinationValues::sounding(const NoteVoices& voices) const noexcept
    EVENFLOW_REALTIME
{
    std::bitset<NoteVoices::count> found;
    for (const Source& source : sources_) {
        if (source.notes != &voices || !source.envelope_settings) {
            continue;
        }
        for (std::size_t n = 0; n < source.copies.size(); ++n) {
            const VoiceCopy& copy = source.copies[n];
            if (copy.running && copy.envelope->stage() != EnvelopePlayer::Stage::idle) {
                found[n] = true;
            }
        }
    }
    return found;
}

const double* DestinationValues::voice_output(SourceIndex index, std::size_t voice) const noexcept
    EVENFLOW_REALTIME
{
    const Source& source = sources_[index];
    return voice < source.copies.size() && source.copies[voice].ran
               ? source.voiced.data() + voice * source.voice_room
               : nullptr;
}

void DestinationValues::run_follower(Source& source, double* values, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    FollowerPlayer& follower = *source.follower;
    const bool moves = std::ranges::any_of(
        source.links,
        [this](const SettingLink& link) noexcept EVENFLOW_REALTIME { return setting_moves(link); });
    Follower settings = *source.follower_settings;
    if (!moves) {
        follower.change(settings);
    }
    const double* const left = source.sound_left;
    const double* const right = source.sound_right;
    std::vector<float>& line = source.delayed;
    for (std::size_t from = 0; from < frames;) {
        const std::size_t to = moves ? std::min(frames, from + setting_frames) : frames;
        if (moves) {
            settings = *source.follower_settings;
            for (const SettingLink& link : source.links) {
                set_follower_setting(settings, link.setting, setting_at(link, from));
            }
            follower.change(settings);
        }
        const std::size_t delay = delay_frames(source, settings);
        for (std::size_t n = from; n < to; ++n) {
            const double output = left != nullptr ? follower.next(left[n], right[n])
                                                  : follower.next(0.0, 0.0);
            if (line.empty()) {
                values[n] = output;
                continue;
            }
            // Through the delay line (FOL-6).
            line[source.delayed_at] = static_cast<float>(output);
            const std::size_t size = line.size();
            values[n] = static_cast<double>(
                line[source.delayed_at >= delay ? source.delayed_at - delay
                                                : source.delayed_at + size - delay]);
            source.delayed_at = source.delayed_at + 1 == size ? 0 : source.delayed_at + 1;
        }
        from = to;
    }
    source.sound_left = nullptr;
    source.sound_right = nullptr;
}

void DestinationValues::set_sound(SourceIndex source, const double* left,
                                  const double* right) noexcept EVENFLOW_REALTIME
{
    sources_[source].sound_left = left;
    sources_[source].sound_right = right != nullptr ? right : left;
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
    if (!source.lfo && !source.envelope && !source.sequencer && !source.random) {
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
    } else if (source.random) {
        source.random->retrigger();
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
    return link.late() ? destination.last : destination.block.at(frame);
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
    if (clips && previous.clips) {
        clips->take_over_from(*previous.clips);
        by_clip = previous.by_clip;
        by_clips = previous.by_clips;
        had_curve = previous.had_curve;
        clips_left = previous.clips_left;
        clips_leaving = previous.clips_leaving;
    }
    if (sequencer && previous.sequencer) {
        sequencer->take_over_from(*previous.sequencer);
    }
    if (random && previous.random) {
        random->take_over_from(*previous.random);
    }
    if (!copies.empty() && copies.size() == previous.copies.size()) {
        for (std::size_t n = 0; n < copies.size(); ++n) {
            VoiceCopy& copy = copies[n];
            const VoiceCopy& before = previous.copies[n];
            if (copy.lfo && before.lfo) {
                copy.lfo->take_over_from(*before.lfo);
            } else if (copy.envelope && before.envelope) {
                copy.envelope->take_over_from(*before.envelope);
            } else if (copy.sequencer && before.sequencer) {
                copy.sequencer->take_over_from(*before.sequencer);
            } else if (copy.random && before.random) {
                copy.random->take_over_from(*before.random);
            }
            copy.value = before.value;
            copy.last = before.last;
            copy.running = before.running;
        }
        followed = previous.followed;
        heard = previous.heard;
    }
    left_at = previous.left_at;
    leaving = previous.leaving;
    if (follower && previous.follower) {
        follower->take_over_from(*previous.follower);
    }
    // The delay line's latest, as much as both hold.
    const std::size_t kept = std::min(delayed.size(), previous.delayed.size());
    for (std::size_t n = 1; n <= kept; ++n) {
        const std::size_t size = previous.delayed.size();
        delayed[kept - n] = previous.delayed[previous.delayed_at >= n
                                                 ? previous.delayed_at - n
                                                 : previous.delayed_at + size - n];
    }
    if (!delayed.empty()) {
        delayed_at = kept == delayed.size() ? 0 : kept;
    }
    // What held it holds it still, if it has the same trigger; else it is let go.
    if (trigger == previous.trigger) {
        held = previous.held;
    } else if (envelope && previous.held > 0) {
        envelope->let_go();
    }
    presence = previous.presence;
    follow = previous.follow;
    // What its Destinations will ask for, and where it is now, for if it stays
    // there: no more than its room.
    known = std::min({previous.known, std::max<std::size_t>(lateness, 1), output.size()});
    position = known == output.size() ? 0 : known;
    for (std::size_t n = 0; n < known; ++n) {
        output[n] = previous.ago(known - n);
    }
    if (copies.empty() != previous.copies.empty()) {
        leave(); // it is per voice now, or no longer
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

double DestinationValues::Shape::now(double output) const noexcept EVENFLOW_REALTIME
{
    const double one_way = source_unipolar ? output : 0.5 * (output + 1.0);
    output += unipolar_ramp.value() * (one_way - output);
    const double bend = curve_ramp.value();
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

void DestinationValues::Hand::take(double travel) noexcept EVENFLOW_REALTIME
{
    at = travel;
    if (!holds) {
        holds = true;
        ramp = {};
        ramp.set_target(std::isnan(last) ? travel : last, 0);
        share = {};
        share.set_target(1.0, 0);
    }
}

void DestinationValues::Hand::take_over_from(const Hand& previous) noexcept EVENFLOW_REALTIME
{
    const bool held_here = holds;
    const double here = at;
    *this = previous;
    if (held_here) {
        take(here); // from where it is, if it was not held there yet
    }
}

double DestinationValues::Hand::of(double travel, std::size_t frame, std::size_t frames) const
    noexcept EVENFLOW_REALTIME
{
    const double part = static_cast<double>(frame + 1) / static_cast<double>(frames);
    const double to = ramp_before + part * (ramp.value() - ramp_before);
    const double much = share_before + part * (share.value() - share_before);
    return travel + much * (to - travel);
}

void DestinationValues::take_over(const ModulationDestination& destination,
                                  double setting) noexcept EVENFLOW_REALTIME
{
    for (Destination& each : destinations_) {
        if (each.id == destination && each.driven()) {
            each.hand.take(std::clamp(each.range.travel_of_setting(setting), 0.0, 1.0));
        }
    }
}

void DestinationValues::release(const ModulationDestination& destination,
                                std::size_t glide_frames) noexcept EVENFLOW_REALTIME
{
    for (Destination& each : destinations_) {
        if (each.id == destination) {
            each.hand.holds = false;
            each.hand.glide_frames = glide_frames;
        }
    }
}

void DestinationValues::run(std::size_t frames, const ModulationTime& time,
                            std::size_t ramp_frames, std::size_t first) noexcept
    EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    reach_all(); // what the graph did not reach in the run before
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
    frames_ = frames;
    time_ = time;
    ramp_frames_ = ramp_frames;
    first_ = first;
    next_step_ = 0;
    reach(0);
}

void DestinationValues::run_step(std::size_t step) noexcept EVENFLOW_REALTIME
{
    const Step& it = order_[step];

    if (it.source) {
        if (sources_[it.index].feed != nullptr) {
            sources_[it.index].feed->feed();
        }
        run(sources_[it.index], frames_, time_, ramp_frames_);
        return;
    }
    Destination& destination = destinations_[it.index];
    run(destination, frames_, ramp_frames_);
    destination.last = destination.block.at(frames_ - 1);
}

void DestinationValues::reach(std::size_t point) noexcept EVENFLOW_REALTIME
{

    while (frames_ > 0 && next_step_ < order_.size() && order_[next_step_].point <= point) {
        run_step(next_step_++);
    }
}

void DestinationValues::reach_all() noexcept EVENFLOW_REALTIME
{
    reach(std::numeric_limits<std::size_t>::max());
}

double DestinationValues::run_lane(Destination& destination, LanePlace& lane,
                                   std::size_t frames, std::size_t change_frames) noexcept
    EVENFLOW_REALTIME
{
    double* const values = destination.values.data();
    const std::size_t first = destination.lateness + frames;
    for (std::size_t n = 0; n < frames; ++n) {
        const AutomationPlayer::Moment moment = lane.player.ago(first - n);
        const double share_before = lane.share.value();
        lane.share.set_target(moment.counts ? 1.0 : 0.0, change_frames);
        const double before = values[n];
        values[n] += lane.share.next() * (moment.travel - before);
        lane.added = values[n] - before;
        // Of clips also where one lets go.
        if (moment.jumps && (moment.counts || share_before != 0.0) && !destination.range.smoothed
            && lane.jump_count < lane.jumps.size()) {
            lane.jumps[lane.jump_count++] = n;
        }
    }
    return 1.0 - lane.share.value();
}

DestinationValues::Part DestinationValues::part_of(LanePlace& lane, std::size_t first,
                                                   std::size_t change_frames) noexcept
    EVENFLOW_REALTIME
{
    lane.jump_count = 0;
    const AutomationPlayer::Moment now = lane.player.ago(1);
    if (!lane.player.stood_for(first)) {
        return Part::some;
    }
    if (!now.counts) {
        lane.share.set_target(0.0, change_frames);
        if (lane.share.settled() && lane.share.value() == 0.0) {
            lane.added = 0.0;
            return Part::none;
        }
    }
    return now.counts && lane.share.settled() && lane.share.value() == 1.0 ? Part::whole
                                                                           : Part::some;
}

std::span<const std::size_t> DestinationValues::jumps_of(Destination& destination) noexcept
    EVENFLOW_REALTIME
{
    if (!destination.clips) {
        return destination.lane
                   ? std::span<const std::size_t>(destination.lane->jumps)
                         .first(destination.lane->jump_count)
                   : std::span<const std::size_t>{};
    }
    LanePlace& all = *destination.clips;
    if (destination.lane) {
        const LanePlace& lane = *destination.lane;
        for (std::size_t n = 0; n < lane.jump_count && all.jump_count < all.jumps.size(); ++n) {
            all.jumps[all.jump_count++] = lane.jumps[n];
        }
        const auto end = all.jumps.begin() + static_cast<std::ptrdiff_t>(all.jump_count);
        std::sort(all.jumps.begin(), end);
        all.jump_count =
            static_cast<std::size_t>(std::unique(all.jumps.begin(), end) - all.jumps.begin());
    }
    return std::span<const std::size_t>(all.jumps).first(all.jump_count);
}

void DestinationValues::run(Destination& destination, std::size_t frames,
                            std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    // Whether the Lane and the clips have a part in it: one that rests, and has done so for as
    // long as it is heard late, leaves the control alone. From one step to another there is
    // nothing in between, and a clip takes over a value that is not smoothed at once (CLA-4).
    const std::size_t lane_frames = destination.range.steps > 1 ? 0 : ramp_frames;
    const std::size_t clip_frames = destination.range.smoothed ? lane_frames : 0;
    const std::size_t heard = destination.lateness + frames;
    Part of_lane = Part::none;
    Part of_clips = Part::none;
    if (destination.lane) {
        destination.lane->player.run(frames, time_, ramp_frames);
        of_lane = part_of(*destination.lane, heard, lane_frames);
    }
    if (destination.clips) {
        destination.clips->player.run(frames, std::exchange(destination.clips->parts, {}),
                                      ramp_frames);
        of_clips = part_of(*destination.clips, heard, clip_frames);
    }
    const bool automated = of_lane != Part::none || of_clips != Part::none;
    if ((of_clips == Part::whole || (of_clips == Part::none && of_lane == Part::whole))
        && destination.offsets.empty() && !destination.mapping && destination.hand.idle()
        && destination.leaving.settled() && destination.leaving.value() == 0.0) {
        // It stands still, and there is nothing else.
        LanePlace& set_by = of_clips == Part::whole ? *destination.clips : *destination.lane;
        const double travel = set_by.player.ago(1).travel;
        destination.base_ramp.set_target(destinations_[destination.control].base, 0);
        double before = destination.range.travel_of(destination.base_ramp.value());
        if (destination.lane && of_clips == Part::whole) {
            // Where it would be if the clip let go.
            LanePlace& lane = *destination.lane;
            const AutomationPlayer::Moment under = lane.player.ago(destination.lateness + 1);
            lane.share.set_target(under.counts ? 1.0 : 0.0, 0);
            before += lane.share.value() * (under.travel - before);
            lane.added = 0.0;
        }
        set_by.added = travel - before;
        const double value = destination.range.value_at(travel);
        destination.hand.last = travel;
        destination.base_shown.publish(value);
        destination.shown.publish(value);
        destination.block = {.value = value, .modulated = true};
        return;
    }
    GainRamp& base = destination.base_ramp;
    GainRamp& leaving = destination.leaving;
    const DestinationRange& range = destination.range;
    double* const values = destination.values.data();
    base.set_target(destinations_[destination.control].base, range.smoothed ? ramp_frames : 0);
    leaving.set_target(0.0, ramp_frames);

    Hand& hand = destination.hand;
    const bool driven = automated || destination.mapping || !hand.idle();
    if (!driven) {
        hand.last = std::numeric_limits<double>::quiet_NaN();
        hand.added = 0.0;
        destination.base_shown.publish(hand.last);
    }
    if (!driven && destination.offsets.empty() && leaving.settled()) {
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

    // How long ago the Sources were where they are for the block's first frame: as
    // late as the audio here, less as late as a Source made from audio already is.
    const auto first_of = [&](std::size_t shift) noexcept EVENFLOW_REALTIME {
        return destination.lateness - shift + frames;
    };

    // On the travel: the Base Value, from the control or the Range mapping, then
    // each Offset added to it.
    if (base.settled()) {
        std::fill_n(values, frames, range.travel_of(base.value()));
    } else {
        for (std::size_t n = 0; n < frames; ++n) {
            values[n] = range.travel_of(base.next());
        }
    }
    if (of_lane != Part::none) {
        (void)run_lane(destination, *destination.lane, frames, lane_frames);
    }
    if (of_clips != Part::none) {
        const double rest = run_lane(destination, *destination.clips, frames, clip_frames);
        if (destination.lane) {
            destination.lane->added *= rest;
        }
    }
    if (destination.hears_voices) {
        std::copy_n(values, frames, destination.travels.data());
    }
    if (destination.mapping) {
        RangeMapping& mapping = *destination.mapping;
        const Source& source = sources_[mapping.source];
        mapping.shape.set_targets(ramp_frames);
        mapping.low_ramp.set_target(mapping.low, ramp_frames);
        mapping.high_ramp.set_target(mapping.high, ramp_frames);
        mapping.share.set_target(1.0, ramp_frames);
        double rest = 1.0; // of what was there before
        const double control = values[frames - 1]; // or the Lane's
        const std::size_t first = first_of(mapping.shift);
        for (std::size_t n = 0; n < frames; ++n) {
            const double low = mapping.low_ramp.next();
            const double high = mapping.high_ramp.next();
            const double part = mapping.shape.next(source.ago(first - n));
            const double share = mapping.share.next() * source.presence_at(n);
            values[n] = (1.0 - share) * values[n] + share * (low + part * (high - low));
            rest = 1.0 - share;
        }
        mapping.added = values[frames - 1] - control;
        if (destination.lane) {
            destination.lane->added *= rest; // what of it is still heard
        }
        if (destination.clips) {
            destination.clips->added *= rest;
        }
    }
    if (driven) {
        hand.ramp_before = hand.ramp.value();
        hand.share_before = hand.share.value();
        const double others = values[frames - 1];
        if (!hand.idle()) {
            hand.ramp.set_target(hand.at, range.smoothed ? ramp_frames : 0);
            hand.share.set_target(hand.holds ? 1.0 : 0.0, hand.holds ? 0 : hand.glide_frames);
            for (std::size_t n = 0; n < frames; ++n) {
                const double share = hand.share.next();
                values[n] += share * (hand.ramp.next() - values[n]);
            }
        }
        hand.last = values[frames - 1];
        hand.added = hand.last - others;
        destination.base_shown.publish(range.value_at(std::clamp(hand.last, 0.0, 1.0)));
    }
    for (Offset& offset : destination.offsets) {
        const Source& source = sources_[offset.source];
        offset.shape.set_targets(ramp_frames);
        offset.share.set_target(1.0, ramp_frames);
        const std::size_t first = first_of(offset.shift);
        const bool strength_late = offset.closes_loop || offset.strength_cut;
        if (!strength_late && offset.share.settled() && offset.shape.settled()
            && source.steady) {
            add_settled(offset, values, frames, first);
            continue;
        }
        const Destination& strength = destinations_[offset.strength];
        if (strength_late) {
            offset.follow.set_target(strength.last, frames);
        }
        for (std::size_t n = 0; n < frames; ++n) {
            const double by = strength_late ? offset.follow.next() : strength.block.at(n);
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
    destination.block.jumps = jumps_of(destination);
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

double DestinationValues::voice_at(Index index, std::uint64_t track, std::size_t voice,
                                   std::size_t frame) const noexcept EVENFLOW_REALTIME
{
    const Destination& destination = destinations_[index];
    if (!destination.hears_voices) {
        return destination.block.at(frame);
    }
    const auto output_of = [&](std::size_t from, std::size_t shift) noexcept EVENFLOW_REALTIME {
        const Source& source = sources_[from];
        if (source.notes == nullptr || source.notes->track() != track) {
            return source.ago(destination.lateness - shift + frames_ - frame);
        }
        const VoiceCopy& copy = source.copies[voice];
        // One that has ended stays where it was.
        return copy.ran ? source.voiced[voice * source.voice_room + frame] : copy.last;
    };
    const auto left_out = [&](std::size_t from) noexcept EVENFLOW_REALTIME {
        const NoteVoices* const notes = sources_[from].notes;
        return voice == NoteVoices::count && notes != nullptr && notes->track() == track;
    };
    double travel = destination.travels[frame];
    if (destination.mapping && !left_out(destination.mapping->source)) {
        const RangeMapping& mapping = *destination.mapping;
        const double low = mapping.low_ramp.value();
        const double part = mapping.shape.now(output_of(mapping.source, mapping.shift));
        const double share =
            mapping.share.value() * sources_[mapping.source].presence_at(frame);
        travel += share * (low + part * (mapping.high_ramp.value() - low) - travel);
    }
    if (!destination.hand.idle()) {
        travel = destination.hand.of(travel, frame, frames_);
    }
    for (const Offset& offset : destination.offsets) {
        if (left_out(offset.source)) {
            continue;
        }
        const bool late = offset.closes_loop || offset.strength_cut;
        const double by = late ? destinations_[offset.strength].last
                               : voice_at(offset.strength, track, voice, frame);
        travel += offset.share.value() * sources_[offset.source].presence_at(frame) * by
                  * offset.shape.now(output_of(offset.source, offset.shift));
    }
    return destination.range.value_at(std::clamp(travel, 0.0, 1.0));
}

bool DestinationValues::unmodulated(Index destination) const noexcept EVENFLOW_REALTIME
{
    const Destination& asked = destinations_[destination];
    return asked.offsets.empty() && !asked.mapping && !asked.lane && !asked.clips
           && asked.leaving.settled()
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
    double undriven = 0.0; // what a mapping or a Lane that is gone made of it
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
            undriven += old.added;
        }
    }
    const auto go_on = [&undriven](std::optional<LanePlace>& now,
                                   const std::optional<LanePlace>& old) noexcept
        EVENFLOW_REALTIME {
            if (now) {
                now->share.set_target(0.0, 0);
            }
            if (now && old) {
                now->player.take_over_from(old->player);
                now->share = old->share;
                now->added = old->added;
            } else if (old) {
                undriven += old->added;
            }
        };
    go_on(lane, previous.lane);
    go_on(clips, previous.clips);
    if (driven() && (hand.holds || !previous.hand.holds)) {
        hand.take_over_from(previous.hand);
        base_shown = previous.base_shown;
        undriven *= 1.0 - hand.share_now(); // it hides the rest
    } else {
        undriven += previous.hand.added; // let go of, with nothing to go back to
    }
    left += undriven;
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

std::optional<double>
DestinationValues::base_setting(const ModulationDestination& destination) const noexcept
{
    const std::size_t place = find_from(destinations_, destination, 0);
    if (place == destinations_.size()) {
        return std::nullopt;
    }
    const double value = destinations_[place].base_shown.read();
    if (std::isnan(value)) {
        return std::nullopt;
    }
    return destinations_[place].range.curve == DestinationRange::Curve::volume ? gain_to_db(value)
                                                                               : value;
}

std::optional<double> DestinationValues::output_of(ModulatorId modulator) const noexcept
{
    const auto found = std::ranges::find(sources_, ModulationSource{modulator}, &Source::id);
    const double value =
        found != sources_.end() ? found->shown.read() : std::numeric_limits<double>::quiet_NaN();
    return std::isnan(value) ? std::nullopt : std::optional<double>(value);
}

std::size_t
DestinationValues::voice_outputs_of(ModulatorId modulator,
                                    std::span<double, NoteVoices::count> outputs) const noexcept
{
    const auto found = std::ranges::find(sources_, ModulationSource{modulator}, &Source::id);
    std::size_t count = 0;
    if (found != sources_.end()) {
        for (const VoiceCopy& copy : found->copies) {
            const double value = copy.shown.read();
            if (!std::isnan(value)) {
                outputs[count++] = value;
            }
        }
    }
    return count;
}

} // namespace evenflow::engine
