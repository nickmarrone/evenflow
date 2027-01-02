// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/destination_values.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <type_traits>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <variant>

namespace evenflow::engine {

namespace {

constexpr std::size_t output_for(NoteValue value) noexcept
{
    switch (value) {
    case NoteValue::velocity: return CvVoiceNote::velocity;
    case NoteValue::pitch: return CvVoiceNote::pitch;
    case NoteValue::gate: return CvVoiceNote::gate;
    case NoteValue::bend: return CvVoiceNote::bend;
    case NoteValue::pressure: return CvVoiceNote::pressure;
    case NoteValue::slide: return CvVoiceNote::slide;
    case NoteValue::release: return CvVoiceNote::release;
    case NoteValue::random: break;
    }
    return CvVoiceNote::random;
}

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

double DestinationRange::octave() const noexcept
{
    if (!pitched) {
        return 0.0;
    }
    constexpr double semitones = 12.0;
    return curve == Curve::logarithmic ? std::numbers::ln2 / std::log(max / min)
                                       : semitones / (max - min);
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

// The full swing of what a Source puts out, in volts (TOOL-43).
CvRange range_of(const ModulationSource& source, const std::optional<Modulator>& modulator)
{
    if (std::holds_alternative<MacroId>(source)) {
        return {.low = 0.0, .high = 1.0}; // it is a control, on its travel
    }
    if (modulator) {
        const auto* const output = std::get_if<ModuleOutput>(&source);
        return modulator->range(output != nullptr ? output->output : 0);
    }
    return is_unipolar(source) ? cv_unipolar : cv_bipolar;
}

// The input of its module that a setting of a Modulator goes to.
std::size_t input_of(const Modulator& modulator, std::size_t setting, std::size_t inputs)
{
    return std::visit(
        [&]<typename Kind>(const Kind&) { return cv_input_for<Kind>(setting, inputs); },
        modulator.kind);
}

// Marks it, and says whether it was.
bool was_marked(std::vector<bool>& all, std::size_t at)
{
    const bool was = all[at];
    all[at] = true;
    return was;
}

// What a module of the patch is, for its id, so that it is the same one after an edit.
enum class Part : std::uint64_t {
    source, starts, followed, note, control, lane, clips, shape, plain_shape, made, // modules
    watched,
    gate, velocity, draw, setting, into_voice, travel, counts,   // cables
    offset, range, strength, signal, plain_signal,
};

// Ids made of what tells one from another. They are 64 bits of a hash: two that meet are not
// to be expected in as many modules as a Project has.
class Id {
public:
    explicit Id(Part part) { add(static_cast<std::uint64_t>(part)); }

    // That of a Destination alone.
    static std::uint64_t of(const ModulationDestination& destination)
    {
        Id id;
        return id.add(destination).value();
    }

    Id& add(std::uint64_t value)
    {
        hash_ = (hash_ ^ value) * 0x9e3779b97f4a7c15U;
        hash_ ^= hash_ >> 32U;
        return *this;
    }
    template <typename... Kinds>
    Id& add(const std::variant<Kinds...>& any)
    {
        add(static_cast<std::uint64_t>(any.index()));
        std::visit([&](const auto& each) { add_fields(each); }, any);
        return *this;
    }
    [[nodiscard]] std::uint64_t value() const { return hash_; }

private:
    Id() = default;

    template <typename Number>
        requires std::is_enum_v<Number>
    void add_fields(Number id)
    {
        add(static_cast<std::uint64_t>(id));
    }
    void add_fields(const ModuleOutput& of)
    {
        add_fields(of.module);
        add(of.output);
    }
    void add_fields(const VoiceSource& of)
    {
        add(static_cast<std::uint64_t>(of.device)).add(of.voice).add(
            static_cast<std::uint64_t>(of.output));
    }
    void add_fields(const LaunchSource& of) { add_fields(of.track); }
    void add_fields(const TransportSource&) {}
    void add_fields(const OpenGateSource& of) { add_fields(of.device); }
    void add_fields(const NoteValueSource& of)
    {
        add(static_cast<std::uint64_t>(of.track)).add(static_cast<std::uint64_t>(of.value));
    }
    void add_fields(const TrackVolumeDestination& of) { add_fields(of.track); }
    void add_fields(const TrackPanDestination& of) { add_fields(of.track); }
    void add_fields(const TrackMuteDestination& of) { add_fields(of.track); }
    void add_fields(const SendLevelDestination& of)
    {
        add_fields(of.track);
        add_fields(of.to);
    }
    void add_fields(const CvLevelDestination& of) { add_fields(of.device); }
    void add_fields(const AmountDestination& of) { add_fields(of.amount); }
    void add_fields(const PluginParameterDestination& of)
    {
        add_fields(of.device);
        add(of.parameter);
    }
    void add_fields(const VoicePitchDestination& of)
    {
        add_fields(of.device);
        add(of.voice);
    }
    void add_fields(const EffectSettingDestination& of)
    {
        add_fields(of.device);
        add(of.setting);
    }
    void add_fields(const ModulatorSettingDestination& of)
    {
        add_fields(of.modulator);
        add(of.setting);
    }
    void add_fields(const LayerSettingDestination& of)
    {
        add_fields(of.layer);
        add_fields(of.setting);
    }
    void add_fields(const LayerSelectorDestination& of) { add_fields(of.stack); }
    void add_fields(const MacroDestination& of) { add_fields(of.macro); }
    void add_fields(const MainVolumeDestination&) {}
    void add_fields(const CrossfaderDestination&) {}
    void add_fields(const GrooveAmountDestination&) {}
    void add_fields(const NotesJackDestination& of)
    {
        add(of.to.index());
        std::visit([this](const auto& to) { add_fields(to); }, of.to);
        add_fields(of.jack);
    }

    std::uint64_t hash_ = 0xcbf29ce484222325U;
};

// The voice that a module has that is not for one.
constexpr std::size_t no_voice = NoteVoices::count + 1;

constexpr double nothing = std::numeric_limits<double>::quiet_NaN();

} // namespace

// ---- Compiling ----------------------------------------------------------------

DestinationValues::SourceIndex DestinationValues::add_modulator(const Modulator& modulator)
{
    Source source{.id = modulator.id, .modulator = modulator,
                  .switched_on = modulator.on};
    source.range = range_of(source.id, source.modulator);
    const auto settings = modulator_settings(modulator.kind);
    for (std::size_t n = 0; n < settings.size(); ++n) {
        const Index index =
            add(ModulatorSettingDestination{modulator.id, n}, settings[n].range());
        controls_[index].base = destinations_[index].last = modulator_setting(modulator, n);
        source.settings.push_back(index);
    }
    const SourceIndex first = sources_.size();
    sources_.push_back(std::move(source));
    for (std::size_t n = 1; n < output_count(modulator.kind); ++n) {
        // It has the settings too, which are needed before it and lead to it.
        Source further{.id = ModuleOutput(modulator.id, n),
                       .settings = sources_[first].settings,
                       .switched_on = modulator.on,
                       .output = n,
                       .first = first};
        further.range = modulator.range(n);
        sources_.push_back(std::move(further));
    }
    return first;
}

void DestinationValues::set_clip_curves(SourceIndex source,
                                        const std::vector<CurveOfClip>& clips)
{
    sources_[source].clips = clips;
}

DestinationValues::SourceIndex DestinationValues::add_source(const ModulationSource& source)
{
    sources_.push_back({.id = source, .range = range_of(source, std::nullopt)});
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

DestinationValues::SourceIndex DestinationValues::add_note_value(const NoteValueSource& source,
                                                                 const Needs& needs,
                                                                 SourceFeed& feed)
{
    return add_source(source, needs, feed);
}

DestinationValues::NotesIndex DestinationValues::add_notes(const NotesInput& input)
{
    Made made{.input = input};
    for (const NotesJack jack : {NotesJack::pitch, NotesJack::gate, NotesJack::velocity}) {
        made.jacks[static_cast<std::size_t>(jack)] =
            add(NotesJackDestination{.to = input, .jack = jack},
                DestinationRange::notes_jack(jack));
    }
    made_.push_back(made);
    return made_.size() - 1;
}

DestinationValues::NotesIndex DestinationValues::add_notes(ModulatorId module,
                                                           std::uint64_t reader)
{
    made_.push_back({.module = module, .reader = reader});
    return made_.size() - 1;
}

void DestinationValues::set_notes_lateness(NotesIndex index, std::size_t frames)
{
    made_[index].lateness = frames;
    if (!made_[index].module) {
        for (const Index jack : made_[index].jacks) {
            set_lateness(jack, frames);
        }
    }
}

void DestinationValues::set_voices(SourceIndex index, const NoteVoices& voices)
{
    sources_[index].notes = &voices;
    for (Source& source : sources_) {
        if (source.first == index) {
            source.notes = &voices;
        }
    }
}

DestinationValues::SourceIndex DestinationValues::add_source(const ModulationSource& source,
                                                             const Needs& needs,
                                                             SourceFeed& feed)
{
    const SourceIndex added = add_source(source);
    sources_[added].needs = needs;
    sources_[added].feed = &feed;
    return added;
}

void DestinationValues::set_feed(SourceIndex source, const Needs& needs, SourceFeed& feed)
{
    for (SourceIndex n = source; n < sources_.size(); ++n) {
        if (n == source || sources_[n].first == source) {
            sources_[n].needs = needs;
            sources_[n].feed = &feed;
        }
    }
}

DestinationValues::Index DestinationValues::add_macro(MacroId macro, double value)
{
    const Index own = add(MacroDestination{macro}, DestinationRange::macro());
    controls_[own].base = destinations_[own].last = value;
    destinations_[own].macro = true;
    sources_[add_source(macro)].macro = own;
    return own;
}

DestinationValues::Index DestinationValues::add(const ModulationDestination& destination,
                                                const DestinationRange& range)
{
    const Index added = destinations_.size();
    controls_.push_back({.of = added});
    destinations_.push_back({.id = destination, .range = range});
    next_reading_.push_back(none);
    const auto [first, is_first] = places_.try_emplace(Id::of(destination), added);
    if (!is_first) {
        Index last = first->second;
        while (next_reading_[last] != none) {
            last = next_reading_[last];
        }
        next_reading_[last] = added;
    }
    return added;
}

DestinationValues::Index DestinationValues::add_reading(Index destination, std::uint64_t reading)
{
    // By value: adding may move the one it is made from.
    const ModulationDestination id = destinations_[destination].id;
    const DestinationRange range = destinations_[destination].range;
    const Index added = add(id, range);
    controls_[added].of = destination;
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
            const Index strength =
                add(AmountDestination{amount.id}, DestinationRange::strength());
            controls_[strength].base = destinations_[strength].last = amount.strength;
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
    spread_lateness();
    spread_gate_lateness();
    schedule({});
    find_voices();
}

bool DestinationValues::is_gate(Index destination) const noexcept
{
    const auto* const id =
        std::get_if<ModulatorSettingDestination>(&destinations_[destination].id);
    if (id == nullptr) {
        return false;
    }
    const std::size_t source = find_from(sources_, ModulationSource{id->modulator}, 0);
    return source < sources_.size() && sources_[source].modulator
           && (id->setting == gate_setting(sources_[source].modulator->kind)
               || id->setting == gate_velocity_setting(sources_[source].modulator->kind));
}

void DestinationValues::spread_gate_lateness()
{
    for (bool more = true; more;) {
        more = false;
        for (const Connection& connection : connections_) {
            const auto* const id = std::get_if<ModulatorSettingDestination>(
                &destinations_[connection.destination].id);
            if (id == nullptr || !is_gate(connection.destination)) {
                continue;
            }
            const std::size_t late = sources_[connection.source].tap_lateness;
            const SourceIndex starts = find_from(sources_, ModulationSource{id->modulator}, 0);
            if (sources_[starts].notes == nullptr && sources_[starts].tap_lateness < late) {
                set_source_lateness(starts, late);
                more = true;
            }
        }
    }
}

void DestinationValues::connect_to(Index place, const ModulationAmount& amount)
{
    const std::size_t source = find_from(sources_, amount.source, 0);
    if (source >= sources_.size()) {
        return;
    }
    Connection connection{.amount = amount, .source = source, .destination = place};
    sources_[sources_[source].first.value_or(source)].patched.push_back(sources_[source].output);
    if (amount.mode == ModulationMode::offset) {
        const std::uint64_t reading = destinations_[place].reading;
        const ModulationDestination id{AmountDestination{amount.id}};
        Index strength = find_reading(id, reading);
        if (strength == destinations_.size()) {
            strength = add_reading(find_reading(id, 0), reading);
        }
        connection.strength = strength;
    } else if (amount.mode == ModulationMode::range) {
        destinations_[place].mapped = true;
    }
    destinations_[place].connections.push_back(connections_.size());
    connections_.push_back(std::move(connection));
}

void DestinationValues::spread_lateness()
{
    // On from each control to the strengths of what moves it, and to theirs. A loop of
    // strengths that reaches no audio stays at 0.
    std::vector<Index> next;
    for (Index n = 0; n < destinations_.size(); ++n) {
        if (!inner(destinations_[n]) && destinations_[n].lateness > 0) {
            next.push_back(n);
        }
    }
    while (!next.empty()) {
        const Destination& destination = destinations_[next.back()];
        next.pop_back();
        for (const std::size_t n : destination.connections) {
            if (connections_[n].strength == none) {
                continue;
            }
            Destination& strength = destinations_[connections_[n].strength];
            if (strength.lateness < destination.lateness) {
                strength.lateness = destination.lateness;
                next.push_back(connections_[n].strength);
            }
        }
    }
}

void DestinationValues::find_voices()
{
    for (bool more = true; more;) {
        more = false;
        for (Destination& destination : destinations_) {
            const bool hears =
                std::ranges::any_of(destination.connections, [this](std::size_t n) {
                    const Connection& connection = connections_[n];
                    return sources_[connection.source].notes != nullptr
                           || (connection.strength != none
                               && destinations_[connection.strength].hears_voices);
                });
            more = more || (hears && !destination.hears_voices);
            destination.hears_voices = hears || destination.hears_voices;
            const bool outlasts = destination.outlasts_notes
                                  || std::holds_alternative<VoicePitchDestination>(destination.id);
            more = more || outlasts != destination.outlasts_notes;
            destination.outlasts_notes = outlasts;
            if (!outlasts) {
                continue;
            }
            // And so do the strengths of what moves it.
            for (const std::size_t n : destination.connections) {
                if (connections_[n].strength != none
                    && !destinations_[connections_[n].strength].outlasts_notes) {
                    destinations_[connections_[n].strength].outlasts_notes = more = true;
                }
            }
        }
    }
}

std::vector<DestinationValues::Index> DestinationValues::add_lane(const AutomationLane& lane)
{
    std::vector<Index> places;
    for (Index n = 0; n < destinations_.size(); ++n) {
        if (destinations_[n].id == lane.destination) {
            destinations_[n].lane = lane;
            places.push_back(n);
        }
    }
    return places;
}

void DestinationValues::set_by_hand(const ModulationDestination& destination)
{
    for_each_reading(place_of(destination), [](Destination& each) noexcept { each.by_hand = true; });
}

std::vector<DestinationValues::Index>
DestinationValues::add_clip_automation(const ModulationDestination& destination,
                                       const std::vector<CurveOfClip>& clips)
{
    std::vector<Index> places;
    for (Index n = 0; n < destinations_.size(); ++n) {
        if (destinations_[n].id == destination) {
            destinations_[n].clips = clips;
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
    return sources_[source].modulator ? sources_[source].modulator->follower() : nullptr;
}

void DestinationValues::set_tap(SourceIndex source, DestinationUse where, std::size_t lateness)
{
    sources_[source].tap = where;
    sources_[source].tap_lateness = lateness;
}

std::vector<DestinationValues::FedBy> DestinationValues::all_fed_by() const
{
    std::vector<FedBy> all(sources_.size());
    for (SourceIndex n = 0; n < sources_.size(); ++n) {
        all[n].values = sources_[n].needs.values;
        for (const NotesIndex index : sources_[n].needs.notes) {
            const Made& made = made_[index];
            if (!made.module) {
                all[n].values.insert(all[n].values.end(), made.jacks.begin(), made.jacks.end());
            } else if (const SourceIndex from = source_of(ModuleOutput(*made.module, 0));
                       from < sources_.size()) {
                all[n].modules.push_back(from);
            }
        }
    }
    return all;
}

std::vector<bool> DestinationValues::led_to_by(SourceIndex source) const
{
    // Through the Amounts: from a Source to what they move; from a strength to what its
    // Amount moves; from a Modulator's setting to that Modulator, from a Macro's value to the
    // Macro, and from what a feed needs to what it hands over.
    std::vector<bool> seen_sources(sources_.size(), false);
    std::vector<bool> seen(destinations_.size(), false);
    const std::vector<FedBy> fed_by = all_fed_by();
    seen_sources[source] = true;
    for (bool more = true; more;) {
        more = false;
        for (const Connection& connection : connections_) {
            const bool moves = seen_sources[connection.source]
                               || (connection.strength != none && seen[connection.strength]);
            if (moves && !seen[connection.destination]) {
                seen[connection.destination] = more = true;
            }
        }
        for (SourceIndex n = 0; n < sources_.size(); ++n) {
            const auto is_seen = [&](Index index) { return seen[index]; };
            if (!seen_sources[n]
                && (std::ranges::any_of(sources_[n].settings, is_seen)
                    || std::ranges::any_of(fed_by[n].values, is_seen)
                    || std::ranges::any_of(fed_by[n].modules,
                                           [&](SourceIndex from) { return seen_sources[from]; })
                    || (sources_[n].macro && seen[*sources_[n].macro]))) {
                seen_sources[n] = more = true;
            }
        }
    }
    return seen;
}

std::vector<std::size_t> DestinationValues::users_reached(SourceIndex source) const
{
    const std::vector<bool> reached = led_to_by(source);
    std::vector<std::size_t> users;
    for (Index n = 0; n < destinations_.size(); ++n) {
        const std::size_t user = destinations_[n].use.user;
        if (reached[n] && !inner(destinations_[n])
            && std::ranges::find(users, user) == users.end()) {
            users.push_back(user);
        }
    }
    return users;
}

void DestinationValues::schedule(std::span<const std::size_t> stages)
{
    stages_.assign(stages.begin(), stages.end());
    const auto feeds = static_cast<std::size_t>(std::ranges::count_if(
        sources_, [](const Source& source) { return source.feed != nullptr; }));
    stages_in_point_ = feeds + 1;
    const auto stage_at = [&](DestinationUse use) {
        return point_of(use.user < stages_.size() ? stages_[use.user] : 0, use.pass)
               * stages_in_point_;
    };
    for (Connection& connection : connections_) {
        connection.behind = connection.strength_behind = false;
    }
    const std::vector<FedBy> fed_by = all_fed_by();
    // What a feed hands over cannot move what it needs for that in the same block.
    for (SourceIndex n = 0; n < sources_.size(); ++n) {
        if (sources_[n].feed == nullptr) {
            continue;
        }
        // What moves a module that sends it notes moves those.
        std::vector<Index> needed = fed_by[n].values;
        for (const SourceIndex from : fed_by[n].modules) {
            const std::vector<Index>& settings = sources_[from].settings;
            const std::vector<Index>& values = fed_by[from].values;
            needed.insert(needed.end(), settings.begin(), settings.end());
            needed.insert(needed.end(), values.begin(), values.end());
        }
        for (SourceIndex from = 0; from < sources_.size(); ++from) {
            if (sources_[from].feed != sources_[n].feed) {
                continue;
            }
            for (Connection& connection : connections_) {
                if (connection.source != from) {
                    continue;
                }
                const auto leads_back = [&](Index need) {
                    if (connection.destination == need) {
                        return true;
                    }
                    // Whether the Destination leads to it, as if a Source of its own moved it.
                    std::vector<Index> next{connection.destination};
                    std::vector<bool> seen(destinations_.size(), false);
                    while (!next.empty()) {
                        const Index at = next.back();
                        next.pop_back();
                        if (was_marked(seen, at)) {
                            continue;
                        }
                        if (at == need) {
                            return true;
                        }
                        for (const Connection& each : connections_) {
                            if (each.strength == at) {
                                next.push_back(each.destination);
                            }
                        }
                        for (SourceIndex s = 0; s < sources_.size(); ++s) {
                            const Source& source = sources_[s];
                            if (std::ranges::find(source.settings, at) == source.settings.end()
                                && source.macro != at) {
                                continue;
                            }
                            for (const Connection& each : connections_) {
                                if (each.source == s) {
                                    next.push_back(each.destination);
                                }
                            }
                        }
                    }
                    return false;
                };
                if (std::ranges::any_of(needed, leads_back)) {
                    connection.behind = true;
                }
            }
        }
    }

    // Backwards, by when each is needed. What nothing uses has no such time.
    std::vector<std::size_t> needed_by(destinations_.size(), none);
    std::vector<std::size_t> source_by(sources_.size(), none);
    std::vector<std::size_t> hears_at(sources_.size(), 0);
    for (Index n = 0; n < destinations_.size(); ++n) {
        if (!inner(destinations_[n])) {
            needed_by[n] = stage_at(destinations_[n].use) + stages_in_point_ - 1;
        }
    }
    for (SourceIndex n = 0; n < sources_.size(); ++n) {
        if (sources_[n].tap) {
            hears_at[n] = stage_at(*sources_[n].tap) + stages_in_point_;
        }
    }
    const auto lower = [](std::size_t& value, std::size_t to) {
        const bool lowers = to < value;
        value = std::min(value, to);
        return lowers;
    };
    const auto each_need = [&](SourceIndex n, const auto& visit) {
        const Source& source = sources_[n];
        std::ranges::for_each(source.settings, visit);
        std::ranges::for_each(fed_by[n].values, visit);
        if (source.macro) {
            visit(*source.macro);
        }
    };
    for (bool more = true; more;) {
        more = false;
        for (const Connection& connection : connections_) {
            const std::size_t by = needed_by[connection.destination];
            if (!connection.behind) {
                more = lower(source_by[connection.source], by) || more;
            }
            if (connection.strength != none) {
                more = lower(needed_by[connection.strength], by) || more;
            }
        }
        for (SourceIndex n = 0; n < sources_.size(); ++n) {
            // A follower's settings are needed only once it can run.
            const std::size_t by = std::max(source_by[n], hears_at[n]);
            each_need(n, [&](Index need) { more = lower(needed_by[need], by) || more; });
            for (const SourceIndex from : fed_by[n].modules) {
                more = lower(source_by[from], by) || more;
            }
        }
    }
    // Forwards, from when each is there. What is too late goes by the block before.
    std::vector<std::size_t> from(destinations_.size(), 0);
    std::vector<std::size_t>& source_from = hears_at;
    const auto raise = [](std::size_t& value, std::size_t to) {
        const bool raises = to > value;
        value = std::max(value, to);
        return raises;
    };
    for (bool more = true; more;) {
        more = false;
        for (SourceIndex n = 0; n < sources_.size(); ++n) {
            const std::size_t after = sources_[n].feed != nullptr ? 1 : 0;
            const std::size_t by = std::max(source_by[n], source_from[n]);
            each_need(n, [&](Index need) {
                if (from[need] <= by) {
                    more = raise(source_from[n], from[need] + after) || more;
                }
            });
            for (const SourceIndex sender : fed_by[n].modules) {
                if (source_from[sender] <= by) {
                    more = raise(source_from[n], source_from[sender] + after) || more;
                }
            }
        }
        for (const Connection& connection : connections_) {
            const std::size_t by = needed_by[connection.destination];
            if (!connection.behind && source_from[connection.source] <= by) {
                more = raise(from[connection.destination], source_from[connection.source]) || more;
            }
            if (connection.strength != none && from[connection.strength] <= by) {
                more = raise(from[connection.destination], from[connection.strength]) || more;
            }
        }
    }
    for (SourceIndex n = 0; n < sources_.size(); ++n) {
        sources_[n].stage = source_from[n];
    }
    for (Connection& connection : connections_) {
        const std::size_t by = needed_by[connection.destination];
        connection.behind = connection.behind || source_from[connection.source] > by;
        connection.strength_behind =
            connection.strength != none && from[connection.strength] > by;
        const std::size_t late = sources_[connection.source].tap_lateness;
        const std::size_t there = destinations_[connection.destination].lateness;
        connection.late = {.frames = late > there && !is_gate(connection.destination)
                                         ? late - there
                                         : 0,
                           .block = connection.behind || connection.strength_behind};
    }
}

std::optional<ModulationLateness> DestinationValues::lateness_of(AmountId amount) const noexcept
{
    const auto found = std::ranges::find_if(connections_, [amount](const Connection& connection) {
        return connection.amount.id == amount;
    });
    return found != connections_.end() ? std::optional(found->late) : std::nullopt;
}

// ---- The patch ------------------------------------------------------------------

struct DestinationValues::Building {
    CvPatch patch{};

    template <typename Module, typename... Arguments>
    std::pair<std::size_t, Module*> add(const Id& id, std::vector<double> settings,
                                        Arguments&&... arguments)
    {
        auto module = std::make_unique<Module>(std::forward<Arguments>(arguments)...);
        Module* const made = module.get();
        return {put(id, std::move(settings), std::move(module)), made};
    }
    std::size_t put(const Id& id, std::vector<double> settings, std::unique_ptr<CvModule> module)
    {
        patch.modules.push_back({.id = id.value(),
                                 .module = std::move(module),
                                 .settings = std::move(settings)});
        return patch.modules.size() - 1;
    }
    CvPatch::Cable& join(const Id& id, std::size_t from, std::size_t output, std::size_t to,
                         std::size_t input)
    {
        return patch.cables.emplace_back(CvPatch::Cable{.id = id.value(),
                                                        .from = patch.modules[from].id,
                                                        .output = output,
                                                        .to = patch.modules[to].id,
                                                        .input = input});
    }
};

DestinationValues::Notes& DestinationValues::notes_of(const NoteVoices* voices)
{
    const auto found = std::ranges::find(notes_, voices, &Notes::voices);
    return found != notes_.end() ? *found : notes_.emplace_back(Notes{.voices = voices});
}

double DestinationValues::travel_of_base(Index destination) const noexcept EVENFLOW_REALTIME
{
    return destinations_[destination].range.travel_of(
        controls_[controls_[destination].of].base);
}

std::size_t DestinationValues::control_node(const Destination& destination,
                                            const NoteVoices* notes, std::size_t voice) const
{
    for (const Voiced& voiced : destination.voiced) {
        if (notes != nullptr && voiced.notes == notes) {
            return voiced.first + voice;
        }
    }
    return destination.node;
}

void DestinationValues::build_modulator(Building& building, Source& source, std::size_t voice)
{
    // Random values of its own for each voice.
    const std::uint64_t seed =
        static_cast<std::uint64_t>(source.modulator->id)
        + (voice == no_voice ? 0U : static_cast<std::uint64_t>(voice) << 48U);
    const Id id = Id(Part::source).add(source.id).add(voice);
    const auto settings = modulator_settings(source.modulator->kind);
    ModuleMaking making{.seed = seed,
                        .range = source.range,
                        .clips = &source.clips,
                        .device_inputs = &cv_inputs_,
                        .tuning = tuning_};
    for (std::size_t n = 0; n < source.settings.size(); ++n) {
        making.rate_moves = making.rate_moves
                            || ((settings[n].key == "rate_hz" || settings[n].key == "synced"
                                 || settings[n].key == "cycle")
                                && destinations_[source.settings[n]].active());
    }
    std::vector<double> inputs;
    std::size_t gate = none;
    std::size_t velocity = none;
    std::size_t draw = none;
    std::visit(
        [&]<typename Kind>(const Kind& kind) {
            const auto inputs_as = [&](const Kind& set) {
                return cv_inputs_of(set, source.modulator->level, source.modulator->bias);
            };
            if constexpr (requires { kind.of_one_note(); }) {
                inputs = inputs_as(voice != no_voice ? kind.of_one_note() : kind);
            } else {
                inputs = inputs_as(kind);
            }
            if constexpr (StartedKind<Kind>) {
                gate = cv_input_for<Kind>(Kind::started_by(), inputs.size());
            }
            if constexpr (StruckKind<Kind>) {
                velocity = cv_input_for<Kind>(Kind::struck_by(), inputs.size());
            }
            if constexpr (drawn_by_notes<Kind>) {
                draw = cv_input_for<Kind>(kind.settings().size(), inputs.size());
            }
            if constexpr (MixingKind<Kind>) {
                for (std::size_t n = 0; n < kind.channels.size(); ++n) {
                    const auto patched = std::ranges::find(source.patched, Kind::output(n));
                    inputs.push_back(patched != source.patched.end() ? 1.0 : 0.0);
                }
            }
        },
        source.modulator->kind);
    std::unique_ptr<CvModule> module = std::visit(
        [&making](const auto& kind) { return kind.module(making); }, source.modulator->kind);
    source.links = module->links();
    if (voice != no_voice) { // there is none to show, and no cable that takes notes to or from it
        source.links = {.envelope = source.links.envelope};
    }
    if (source.links.envelope != nullptr) {
        source.envelopes.push_back(source.links.envelope);
    }
    const std::size_t node = building.put(id, std::move(inputs), std::move(module));
    building.patch.modules[node].stage = source.stage;
    if (source.node == none) {
        source.node = node;
    }

    const auto cable = [&](Part part) { return Id(part).add(source.id).add(voice); };
    if (voice != no_voice) {
        Notes& notes = notes_of(source.notes);
        notes.nodes[voice].push_back(node);
        const std::size_t note = notes.first + voice;
        if (draw != none) {
            building.join(cable(Part::draw), note, CvVoiceNote::random, node, draw);
        }
    } else if (gate != none) {
        const auto [starts, trigger] =
            building.add<CvTrigger>(Id(Part::starts).add(source.id), {0.0, cv_gate_volts});
        source.starts = trigger;
        source.starts_node = starts;
        building.join(cable(Part::gate), starts, CvTrigger::gate, node, gate);
        if (velocity != none) {
            building.join(cable(Part::velocity), starts, CvTrigger::velocity, node, velocity);
            building.patch.modules[node].settings[velocity] = 0.0; // that comes by the cable
        }
    }
}

void DestinationValues::build_source(Building& building, SourceIndex index)
{
    Source& source = sources_[index];
    if (source.macro) {
        return; // its control is what puts it out
    }
    const auto* const note = std::get_if<NoteValueSource>(&source.id);
    if (source.notes != nullptr) {
        source.voices_shown = std::vector<Published<double>>(NoteVoices::count);
        for (Published<double>& shown : source.voices_shown) {
            shown.publish(nothing);
        }
    }
    if ((note != nullptr && note->value == NoteValue::gate)
        || std::holds_alternative<LaunchSource>(source.id)
        || std::holds_alternative<TransportSource>(source.id)
        || std::holds_alternative<OpenGateSource>(source.id)) {
        std::tie(source.heard, source.starts) =
            building.add<CvTrigger>(Id(Part::source).add(source.id), {});
        source.node = source.heard;
        building.patch.modules[source.node].stage = source.stage;
        if (source.notes != nullptr) { // each voice has one of its own
            source.node = notes_of(source.notes).first;
            source.output = CvVoiceNote::gate;
        }
        return;
    }
    if (source.first) {
        source.node = sources_[*source.first].node;
        if (source.notes == nullptr) {
            source.heard = source.node;
            return;
        }
    } else if (source.modulator) {
        if (source.notes == nullptr) {
            build_modulator(building, source, no_voice);
            source.heard = source.node;
            return;
        }
        for (std::size_t voice = 0; voice < NoteVoices::count; ++voice) {
            build_modulator(building, source, voice);
        }
    } else if (note != nullptr && source.notes != nullptr) {
        source.node = notes_of(source.notes).first;
        source.output = output_for(note->value);
    } else {
        std::tie(source.node, source.given) = building.add<CvGiven>(
            Id(Part::source).add(source.id), {}, source.range, source.range.high);
        building.patch.modules[source.node].stage = source.stage;
        source.heard = source.node;
        return;
    }
    std::tie(source.heard, source.followed) = building.add<CvFollowedVoice>(
        Id(Part::followed).add(source.id), {}, source.range);
}

CvControl* DestinationValues::build_control(Building& building, Index index,
                                            const NoteVoices* notes, std::size_t voice)
{
    const Destination& destination = destinations_[index];
    const auto id = [&](Part part) {
        return Id(part)
            .add(destination.id)
            .add(destination.reading)
            .add(notes != nullptr ? notes->track() + 1 : 0)
            .add(voice);
    };
    const CvControl::Kind kind = destination.range.steps > 1 ? CvControl::Kind::steps
                                 : destination.range.smoothed ? CvControl::Kind::smooth
                                                              : CvControl::Kind::direct;
    CvControl* const control =
        building
            .add<CvControl>(id(Part::control),
                            CvControl::settings_of(travel_of_base(index)),
                            kind)
            .second;
    return control;
}

void DestinationValues::build_controls(Building& building, Index index)
{
    Destination& destination = destinations_[index];
    if (!destination.active()) {
        return;
    }
    destination.node = building.patch.modules.size();
    destination.control = build_control(building, index, nullptr, no_voice);
    const auto id = [&](Part part) {
        return Id(part).add(destination.id).add(destination.reading);
    };
    if (destination.lane) {
        std::tie(destination.lane_node, destination.plays) = building.add<CvLane>(
            id(Part::lane), {}, *destination.lane->shared_points(), destination.range);
    }
    if (destination.clips) {
        std::tie(destination.clips_node, destination.plays_clips) =
            building.add<CvClipAutomation>(id(Part::clips), {}, *destination.clips,
                                           destination.range);
    }
    if (!destination.hears_voices) {
        return;
    }
    // Whose voices: those of what moves it, and of what moves the strengths of that.
    std::vector<const NoteVoices*> heard;
    std::vector<Index> next{index};
    std::vector<bool> seen(destinations_.size(), false);
    while (!next.empty()) {
        const Index at = next.back();
        next.pop_back();
        if (was_marked(seen, at)) {
            continue;
        }
        for (const std::size_t n : destinations_[at].connections) {
            const NoteVoices* const notes = sources_[connections_[n].source].notes;
            if (notes != nullptr && std::ranges::find(heard, notes) == heard.end()) {
                heard.push_back(notes);
            }
            if (connections_[n].strength != none) {
                next.push_back(connections_[n].strength);
            }
        }
    }
    for (const NoteVoices* const notes : heard) {
        Voiced voiced{.notes = notes, .first = building.patch.modules.size()};
        for (std::size_t voice = 0; voice <= NoteVoices::count; ++voice) {
            if (voice < NoteVoices::count && !destination.outlasts_notes) {
                notes_of(notes).nodes[voice].push_back(building.patch.modules.size());
            }
            voiced.controls.push_back(build_control(building, index, notes, voice));
        }
        destination.voiced.push_back(std::move(voiced));
    }
}

void DestinationValues::patch_input(Building& building, const Destination& input,
                                    const Source& of, std::size_t voice, std::size_t node,
                                    std::size_t place)
{
    for (const std::size_t n : input.connections) {
        patch_cable(building, connections_[n], input, of, voice, node, place);
    }
}

void DestinationValues::patch_cable(Building& building, const Connection& connection,
                                    const Destination& input, const Source& of, std::size_t voice,
                                    std::size_t node, std::size_t place, std::uint64_t probe)
{
    const Source& source = sources_[connection.source];
    if (connection.amount.mode != ModulationMode::offset || !source.on()
        || source.heard == none) {
        return;
    }
    const auto id = [&](Part part) {
        return Id(part)
            .add(static_cast<std::uint64_t>(connection.amount.id))
            .add(of.notes != nullptr ? of.notes->track() + 1 : 0)
            .add(voice)
            .add(probe);
    };
    // Voice to voice where both have them, else the one that is heard.
    const bool own = of.notes != nullptr && source.notes == of.notes;
    std::size_t from = own ? source.node + voice : source.heard;
    std::size_t output = own ? source.output : source.heard_output();
    // What a note brings is there with the note, wherever something may play by it; and a gate
    // has no way between on and off.
    const auto* const module = std::get_if<ModuleOutput>(&source.id);
    const bool is_gate =
        module != nullptr && sources_[source.first.value_or(connection.source)].modulator
        && is_gate_output(sources_[source.first.value_or(connection.source)].modulator->kind,
                          module->output);
    if (!own && source.followed != nullptr && input.range.volts
        && (is_gate || std::holds_alternative<NoteValueSource>(source.id))) {
        output = CvFollowedVoice::at_once;
    }
    // A Macro is on its travel, which counts as 0 to 10 V.
    double per_volt = source.macro ? cv_unipolar.high : 1.0;
    const std::size_t delay = input.lateness > source.tap_lateness
                                  ? input.lateness - source.tap_lateness
                                  : 0;
    const bool shaped = connection.amount.curve != 0.0 || connection.amount.unipolar;
    if (shaped) {
        const std::size_t shape =
            building
                .add<CvShape>(id(Part::shape),
                              CvShape::settings_of(connection.amount.curve,
                                                   connection.amount.unipolar),
                              source.range)
                .first;
        CvPatch::Cable& cable =
            building.join(id(Part::signal), from, output, shape, CvShape::signal);
        cable.behind = connection.behind;
        cable.delay = delay;
        if (of.notes != nullptr) {
            notes_of(of.notes).nodes[voice].push_back(shape);
        }
        from = shape;
        output = 0;
        per_volt = source.macro ? cv_unipolar.high : source.range.high;
    }
    const Id offset = id(Part::offset);
    CvPatch::Cable& cable = building.join(offset, from, output, node, place);
    cable.per_volt = per_volt;
    cable.strength = connection.amount.strength;
    if (!shaped) {
        cable.behind = connection.behind;
        cable.delay = delay;
    }
    const Destination& strength = destinations_[connection.strength];
    if (strength.active()) {
        // From the travel, 0 to 1, to -1 to +1.
        cable.strength = -1.0;
        CvPatch::Cable& by = building.join(id(Part::strength),
                                           control_node(strength, of.notes, voice),
                                           CvControl::value, node, 0);
        by.to = offset.value();
        by.to_strength = true;
        by.per_volt = 2.0;
        by.behind = connection.strength_behind;
        by.before = travel_of_base(connection.strength);
    }
}

void DestinationValues::watch(std::span<const std::optional<ScopeSignal>> signals)
{
    for (std::size_t n = 0; n < watched_.size(); ++n) {
        watched_[n] = {.signal = n < signals.size() ? signals[n] : std::nullopt};
    }
}

void DestinationValues::tape(std::span<const TapedSignal> signals)
{
    taped_.clear();
    for (const TapedSignal& signal : signals) {
        taped_.push_back({.signal = signal});
    }
}

void DestinationValues::find_taped() noexcept
{
    for (Taped& taped : taped_) {
        taped.node = none;
        if (const auto* const output = std::get_if<ModulationSource>(&taped.signal)) {
            if (has(*output)) {
                const Source& source = sources_[source_of(*output)];
                taped.node = source.heard;
                taped.output = source.heard_output();
                taped.scale = source.macro ? cv_unipolar.high : 1.0;
                taped.lateness = source.tap_lateness;
            }
            continue;
        }
        const Index place = find_reading(std::get<ModulationDestination>(taped.signal), 0);
        if (place < destinations_.size()) {
            taped.node = destinations_[place].node;
            taped.output = CvControl::value;
            taped.lateness = destinations_[place].lateness;
        }
    }
}

bool DestinationValues::read_taped(std::size_t place, std::span<double> values) const noexcept
    EVENFLOW_REALTIME
{
    const Taped& taped = taped_[place];
    if (taped.node == none) {
        return false;
    }
    graph_->read(taped.node, taped.output, values);
    for (double& each : values) {
        each *= taped.scale;
    }
    return true;
}

// Of what has one value the window shows the last of each block.
void DestinationValues::show_only(CvPatch& patch) const
{
    const auto only = [&](std::size_t node, std::size_t output) {
        const auto here = [&](const auto& each) {
            return each.node == node && each.output == output;
        };
        const bool watched = std::ranges::any_of(watched_, here)
                             || std::ranges::any_of(taped_, here);
        if (node != none && !watched) {
            patch.modules[node].only_shown.push_back(output);
        }
    };
    for (const Source& source : sources_) {
        if (source.notes == nullptr && !source.macro) {
            only(source.heard, source.heard_output());
        }
    }
    for (const Destination& destination : destinations_) {
        only(destination.node, CvControl::base_value);
    }
}

void DestinationValues::build_watched(Building& building)
{
    std::uint64_t probe = 0;
    for (Watched& watched : watched_) {
        ++probe;
        watched.node = none;
        const auto watch_source = [&watched](const Source& source) {
            watched.node = source.heard;
            watched.output = source.heard_output();
            watched.scale = source.macro ? cv_unipolar.high : 1.0;
        };
        if (!watched.signal) {
            continue;
        }
        if (const auto* const output = std::get_if<ModulationSource>(&*watched.signal)) {
            if (has(*output)) {
                watch_source(sources_[source_of(*output)]);
            }
        } else if (const auto* const cable = std::get_if<AmountId>(&*watched.signal)) {
            const auto found = std::ranges::find(
                connections_, *cable, [](const Connection& each) { return each.amount.id; });
            if (found == connections_.end()) {
                continue;
            }
            if (found->amount.mode != ModulationMode::offset) {
                watch_source(sources_[found->source]); // they have no strength
                continue;
            }
            const HardwareCvOut jack;
            watched.node = building.put(Id(Part::watched).add(probe), cv_inputs_of(jack),
                                        jack.module({}));
            watched.output = 0;
            watched.scale = 1.0;
            patch_cable(building, *found, destinations_[found->destination], Source{}, no_voice,
                        watched.node, HardwareCvOut::signal, probe);
        }
    }
}

bool DestinationValues::read_watched(std::size_t trace, std::span<double> volts) const noexcept
    EVENFLOW_REALTIME
{
    const Watched& watched = watched_[trace];
    if (watched.node == none) {
        return false;
    }
    graph_->read(watched.node, watched.output, volts);
    for (double& each : volts) {
        each *= watched.scale;
    }
    return true;
}

// The velocity of the notes whose gate starts it goes along with that, unless something else is
// patched there.
void DestinationValues::patch_velocity(Building& building, const Source& of, std::size_t voice,
                                       std::size_t node)
{
    const auto place = gate_velocity_setting(of.modulator->kind);
    if (!place || destinations_[of.settings[*place]].active()) {
        return;
    }
    const Destination& gate = destinations_[of.settings[*gate_setting(of.modulator->kind)]];
    const auto of_notes = [this](std::size_t n) {
        const auto* const note =
            std::get_if<NoteValueSource>(&sources_[connections_[n].source].id);
        return note != nullptr && note->value == NoteValue::gate;
    };
    if (gate.connections.size() != 1 || !of_notes(gate.connections.front())) {
        return;
    }
    const Connection& connection = connections_[gate.connections.front()];
    const Source& notes = sources_[connection.source];
    if (connection.amount.mode != ModulationMode::offset) {
        return;
    }
    const bool own = of.notes != nullptr && notes.notes == of.notes;
    const std::size_t input = of.starts_node != none ? std::size_t{CvTrigger::hard}
                                                       : std::size_t{CvEnvelope::velocity};
    building.patch.modules[node].settings[input] = 0.0;
    CvPatch::Cable& cable = building.join(
        Id(Part::velocity).add(static_cast<std::uint64_t>(connection.amount.id)).add(voice),
        own ? notes.node + voice : notes.heard,
        own ? std::size_t{CvVoiceNote::velocity} : std::size_t{CvTrigger::velocity}, node, input);
    cable.behind = connection.behind;
}

void DestinationValues::reserve_block(std::size_t frames, double sample_rate)
{
    if (graph_ && frames <= room_ && sample_rate == sample_rate_) {
        return;
    }
    room_ = std::max<std::size_t>(frames, 1);
    sample_rate_ = sample_rate;
    Building building;
    notes_.clear();
    stops_.clear();
    reads_.clear();
    feeds_.clear();
    idle_.clear();
    for (Destination& destination : destinations_) {
        destination.voiced.clear();
        destination.node = none;
        destination.values.assign(room_, 0.0);
    }

    // The modules, each with what it is set to; then the cables between them.
    for (const Source& source : sources_) {
        if (source.notes != nullptr) {
            Notes& notes = notes_of(source.notes);
            notes.fed = notes.fed || source.feed != nullptr;
        }
    }
    for (Notes& notes : notes_) {
        notes.first = building.patch.modules.size();
        notes.nodes.resize(NoteVoices::count);
        for (std::size_t voice = 0; voice < NoteVoices::count; ++voice) {
            const auto [node, note] = building.add<CvVoiceNote>(
                Id(Part::note).add(notes.voices->track()).add(voice), {}, voice);
            notes.notes.push_back(note);
            notes.nodes[voice].push_back(node);
            for (const Source& source : sources_) {
                if (source.notes == notes.voices && source.feed != nullptr) {
                    building.patch.modules[node].stage = source.stage;
                }
            }
        }
    }
    for (SourceIndex n = 0; n < sources_.size(); ++n) {
        Source& source = sources_[n];
        source.node = source.heard = source.starts_node = none;
        source.starts = nullptr;
        source.envelopes.clear();
        build_source(building, n);
        if ((source.feed != nullptr && !source.first) || source.links.follower != nullptr) {
            feeds_.emplace_back(source.stage, n);
        }
    }
    for (Index n = 0; n < destinations_.size(); ++n) {
        build_controls(building, n);
    }
    for (Source& source : sources_) {
        if (source.macro) {
            source.node = source.heard = destinations_[*source.macro].node;
        }
    }

    // The control's value, and what is patched there, into a module's input.
    const auto patch_setting = [&](Index index, const Source& of, std::size_t voice,
                                   std::size_t node, std::size_t input) {
        const Destination& setting = destinations_[index];
        // An input in volts gets its control's, and not the place on its travel.
        const double least = setting.range.volts ? setting.range.min : 0.0;
        const double span = setting.range.volts ? setting.range.max - setting.range.min : 1.0;
        building.patch.modules[node].settings[input] = least;
        CvPatch::Cable& cable = building.join(Id(Part::setting).add(setting.id).add(voice),
                                              control_node(setting, of.notes, voice),
                                              CvControl::value, node, input);
        cable.per_volt = span;
        cable.before = span * travel_of_base(index);
        if (setting.range.volts) {
            patch_input(building, setting, of, voice, node, input);
        }
    };
    std::vector<std::size_t> makes_notes;
    for (Made& made : made_) {
        made.log = nullptr;
        made.delay = 0;
        if (made.module) {
            const SourceIndex from = source_of(ModuleOutput(*made.module, 0));
            if (from < sources_.size() && sources_[from].links.sends != nullptr) {
                made.log = sources_[from].links.sends;
                const std::size_t late = sources_[from].tap_lateness;
                made.delay = made.lateness > late ? made.lateness - late : 0;
                makes_notes.push_back(sources_[from].node);
            }
            continue;
        }
        const auto patched = [&](CvNotes::Input input) {
            return destinations_[made.jacks[input]].active();
        };
        // Velocity alone makes none.
        if (!patched(CvNotes::pitch) && !patched(CvNotes::gate)) {
            continue;
        }
        const auto [node, module] = building.add<CvNotes>(
            std::visit(
                [](const auto id) { return Id(Part::made).add(static_cast<std::uint64_t>(id)); },
                made.input),
            std::vector<double>(CvNotes::inputs, 0.0), patched(CvNotes::gate),
            patched(CvNotes::velocity));
        made.log = &module->made();
        makes_notes.push_back(node);
        for (std::size_t input = 0; input < CvNotes::inputs; ++input) {
            if (destinations_[made.jacks[input]].active()) {
                patch_setting(made.jacks[input], Source{}, no_voice, node, input);
            }
        }
    }
    for (const Source& source : sources_) {
        // What moves its settings, for each of its voices.
        for (std::size_t n = 0; !source.first && n < source.settings.size(); ++n) {
            const Destination& setting = destinations_[source.settings[n]];
            if (!setting.active()) {
                continue;
            }
            const std::size_t voices = source.notes != nullptr ? NoteVoices::count : 1;
            for (std::size_t voice = 0; voice < voices; ++voice) {
                std::size_t node = source.node + voice;
                std::size_t input = input_of(*source.modulator, n,
                                             building.patch.modules[node].settings.size());
                // What starts it goes through its hand's, where it has one (TOOL-47).
                const bool is_gate = n == gate_setting(source.modulator->kind);
                if (source.starts_node != none
                    && (is_gate || n == gate_velocity_setting(source.modulator->kind))) {
                    node = source.starts_node;
                    input = is_gate ? CvTrigger::patched : CvTrigger::hard;
                }
                patch_setting(source.settings[n], source, voice, node, input);
                if (is_gate) {
                    patch_velocity(building, source, voice, node);
                }
            }
        }
        if (source.followed != nullptr) {
            for (std::size_t voice = 0; voice < NoteVoices::count; ++voice) {
                building.join(Id(Part::into_voice).add(source.id).add(voice), source.node + voice,
                              source.output, source.heard, voice);
            }
        }
    }

    // How a source gets to a control. A cable scales by itself; what else is to be done to the
    // volts takes a shape. One for each source of which nothing is bent or held back, for all
    // that it moves. Of the others one for each Amount into what has one value, which every
    // voice's control takes too where its own voices do not come in; and one for each voice.
    std::unordered_map<std::uint64_t, std::size_t> plain;
    const auto shaped = [](std::size_t node) {
        return Way{.node = node, .output = 0, .per_volt = 1.0, .shaped = true};
    };
    const auto way_of = [&](const Connection& connection, std::size_t from, std::size_t output,
                            const NoteVoices* notes, std::size_t voice) {
        const Destination& destination = destinations_[connection.destination];
        const Source& source = sources_[connection.source];
        const auto id = [&](Part part) {
            return Id(part)
                .add(static_cast<std::uint64_t>(connection.amount.id))
                .add(destination.reading)
                .add(notes != nullptr ? notes->track() + 1 : 0)
                .add(voice);
        };
        // By octaves it carries the volts as they are (TOOL-45), those of a Macro, which is
        // on its travel here, from 0 to 10.
        const bool octaves = connection.amount.mode == ModulationMode::octaves;
        const bool one_way = !octaves
                             && (connection.amount.unipolar
                                 || connection.amount.mode == ModulationMode::range);
        const double curve = octaves ? 0.0 : connection.amount.curve;
        const bool travels = std::holds_alternative<MacroId>(source.id);
        const CvRange range = !octaves  ? source.range
                              : travels ? CvRange{.low = 0.0, .high = 1.0 / cv_unipolar.high}
                                        : CvRange{.low = -1.0, .high = 1.0};
        const std::uint64_t way = octaves ? 2 : one_way ? 1 : 0;
        const std::size_t delay = voice == no_voice && destination.lateness > source.tap_lateness
                                      ? destination.lateness - source.tap_lateness
                                      : 0;
        if (curve == 0.0 && (range.unipolar() ? range.low == 0.0 : !one_way)) {
            return Way{.node = from,
                       .output = output,
                       .per_volt = 1.0 / range.high,
                       .behind = connection.behind,
                       .delay = delay};
        }
        if (curve == 0.0 && !connection.behind && delay == 0) {
            const Id shared = Id(Part::plain_shape).add(from).add(output).add(way);
            const auto [found, made] = plain.try_emplace(shared.value(), none);
            if (made) {
                const std::uint64_t heard = building.patch.modules[from].id;
                const auto part_id = [&](Part part) {
                    return Id(part).add(heard).add(output).add(way);
                };
                found->second = building
                                    .add<CvShape>(part_id(Part::plain_shape),
                                                  CvShape::settings_of(0.0, one_way), range)
                                    .first;
                building.join(part_id(Part::plain_signal), from, output, found->second,
                              CvShape::signal);
            }
            return shaped(found->second);
        }
        const std::size_t node =
            building
                .add<CvShape>(id(Part::shape),
                              CvShape::settings_of(curve, one_way), range)
                .first;
        CvPatch::Cable& cable =
            building.join(id(Part::signal), from, output, node, CvShape::signal);
        cable.behind = connection.behind;
        cable.delay = delay;
        return shaped(node);
    };
    for (Connection& connection : connections_) {
        const Source& source = sources_[connection.source];
        connection.way = {};
        if (source.on() && source.heard != none) {
            connection.way = way_of(connection, source.heard,
                                     source.heard_output(), nullptr,
                                     no_voice);
        }
    }
    const auto wire = [&](Index index, std::size_t node, const NoteVoices* notes,
                          std::size_t voice) {
        const Destination& destination = destinations_[index];
        const auto id = [&](Part part, std::uint64_t of) {
            return Id(part)
                .add(destination.id)
                .add(destination.reading)
                .add(notes != nullptr ? notes->track() + 1 : 0)
                .add(voice)
                .add(of);
        };
        const auto patch = [&](Id cable_id, const Way& from,
                               std::size_t input) -> CvPatch::Cable& {
            CvPatch::Cable& cable =
                building.join(cable_id, from.node, from.output, node, input);
            cable.per_volt = from.per_volt;
            cable.behind = from.behind;
            cable.delay = from.delay;
            return cable;
        };
        for (const std::size_t n : destination.connections) {
            const Connection& connection = connections_[n];
            const Source& source = sources_[connection.source];
            if (connection.way.node == none
                || (destination.range.volts
                    && connection.amount.mode == ModulationMode::offset)) {
                continue; // that is patched into the module itself
            }
            Way from = connection.way;
            if (notes != nullptr && source.notes == notes) {
                if (voice == NoteVoices::count) {
                    continue; // left out
                }
                from = way_of(connection, source.node + (source.notes != nullptr ? voice : 0),
                              source.output, notes, voice);
                if (from.shaped) {
                    notes_of(notes).nodes[voice].push_back(from.node);
                }
            }
            const auto amount = static_cast<std::uint64_t>(connection.amount.id);
            std::vector<double>& settings = building.patch.modules[node].settings;
            if (connection.amount.mode == ModulationMode::range) {
                settings[CvControl::range_on] = cv_gate_volts;
                settings[CvControl::minimum] =
                    destination.range.travel_of_setting(connection.amount.minimum);
                settings[CvControl::maximum] =
                    destination.range.travel_of_setting(connection.amount.maximum);
                (void)patch(id(Part::range, amount), from, CvControl::range);
                continue;
            }
            const Id offset = id(Part::offset, amount);
            if (connection.amount.mode == ModulationMode::octaves) {
                patch(offset, from, CvControl::offsets).strength = destination.range.octave();
                continue;
            }
            const Destination& strength = destinations_[connection.strength];
            patch(offset, from, CvControl::offsets).strength = connection.amount.strength;
            if (strength.active()) {
                // From the travel, 0 to 1, to -1 to +1.
                building.patch.cables.back().strength = -1.0;
                CvPatch::Cable& by =
                    building.join(id(Part::strength, amount),
                                  control_node(strength, notes, voice), CvControl::value, node, 0);
                by.to = offset.value();
                by.to_strength = true;
                by.per_volt = 2.0;
                by.behind = connection.strength_behind;
                by.before = travel_of_base(connection.strength);
            }
        }
        const auto automate = [&](std::size_t from, std::uint64_t which, CvControl::Input value,
                                  CvControl::Input counts) {
            for (const auto& [part, output, input] :
                 {std::tuple(Part::travel, CvAutomation::travel, value),
                  std::tuple(Part::counts, CvAutomation::on, counts)}) {
                CvPatch::Cable& cable =
                    building.join(id(part, which), from, output, node, input);
                cable.delay = destination.lateness;
                cable.first = true;
            }
        };
        if (destination.plays != nullptr) {
            automate(destination.lane_node, 0, CvControl::lane, CvControl::lane_on);
        }
        if (destination.plays_clips != nullptr) {
            automate(destination.clips_node, 1, CvControl::clips, CvControl::clips_on);
        }
    };
    for (Index n = 0; n < destinations_.size(); ++n) {
        const Destination& destination = destinations_[n];
        if (!destination.active()) {
            idle_.push_back(n);
            continue;
        }
        wire(n, destination.node, nullptr, no_voice);
        for (const Voiced& voiced : destination.voiced) {
            for (std::size_t voice = 0; voice <= NoteVoices::count; ++voice) {
                wire(n, voiced.first + voice, voiced.notes, voice);
            }
        }
    }

    build_watched(building);
    find_taped();
    show_only(building.patch);
    graph_ = std::make_unique<CvGraph>(
        std::move(building.patch),
        CvGraph::Format{
            .sample_rate = sample_rate_, .max_frames = room_, .limit = limit_});
    for (Notes& notes : notes_) {
        notes.awake.reset();
        for (std::size_t voice = 0; voice < NoteVoices::count; ++voice) {
            for (const std::size_t node : notes.nodes[voice]) {
                graph_->sleep(node, true);
            }
        }
    }
    for (Index n = 0; n < destinations_.size(); ++n) {
        const Destination& destination = destinations_[n];
        controls_[n].still_at = controls_[n].sent = nothing;
        controls_[n].rests = false;
        if (!destination.active()) {
            continue;
        }
        std::size_t stage = graph_->stage_of(destination.node);
        for (const Voiced& voiced : destination.voiced) {
            for (std::size_t voice = 0; voice <= NoteVoices::count; ++voice) {
                stage = std::max(stage, graph_->stage_of(voiced.first + voice));
            }
        }
        reads_.emplace_back(stage, n);
    }
    std::ranges::stable_sort(reads_, {}, &std::pair<std::size_t, Index>::first);
    std::ranges::stable_sort(feeds_, {}, &std::pair<std::size_t, SourceIndex>::first);
    // Where there is anything to do.
    for (const auto& [stage, index] : reads_) {
        stops_.push_back(stage);
    }
    for (const auto& [stage, index] : feeds_) {
        stops_.push_back(stage);
    }
    for (const std::size_t node : makes_notes) { // before the feed that asks for them
        stops_.push_back(graph_->stage_of(node));
    }
    from_outside_.clear();
    for (SourceIndex n = 0; n < sources_.size(); ++n) {
        const Source& source = sources_[n];
        if (std::holds_alternative<TransportSource>(source.id) || source.links.from_device != nullptr
            || (source.given != nullptr && source.feed == nullptr)) {
            from_outside_.push_back(n);
        }
    }
    std::ranges::sort(stops_);
    stops_.erase(std::ranges::unique(stops_).begin(), stops_.end());
}

// ---- Audio thread ---------------------------------------------------------------

void DestinationValues::set_base(Index destination, double value) noexcept EVENFLOW_REALTIME
{
    controls_[destination].base = value;
}

void DestinationValues::set_lane_counts(Index destination, bool counts,
                                        std::optional<std::size_t> from) noexcept
    EVENFLOW_REALTIME
{
    settle();
    if (CvLane* const lane = destinations_[destination].plays) {
        lane->set_counts(counts, graph_->now() + static_cast<std::int64_t>(from.value_or(0)));
    }
}

void DestinationValues::set_clip_parts(Index destination,
                                       std::span<const ClipPart> parts) noexcept EVENFLOW_REALTIME
{
    settle();
    if (CvClipAutomation* const clips = destinations_[destination].plays_clips) {
        clips->play(parts, graph_->now());
    }
}

void DestinationValues::set_source_parts(SourceIndex source,
                                         std::span<const ClipPart> parts) noexcept
    EVENFLOW_REALTIME
{
    settle();
    if (sources_[source].links.plays != nullptr) {
        sources_[source].links.plays->play(parts, graph_->now());
    }
}

void DestinationValues::set_output(SourceIndex source, const double* output) noexcept
    EVENFLOW_REALTIME
{
    sources_[source].next_output = output;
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
    settle();
    if (sources_[source].starts != nullptr) {
        sources_[source].starts->press(graph_->now() + static_cast<std::int64_t>(frame), velocity);
    }
}

void DestinationValues::let_go(SourceIndex source, std::size_t frame) noexcept EVENFLOW_REALTIME
{
    settle();
    if (sources_[source].starts != nullptr) {
        sources_[source].starts->let_go(graph_->now() + static_cast<std::int64_t>(frame));
    }
}

void DestinationValues::let_go_all(SourceIndex source) noexcept EVENFLOW_REALTIME
{
    settle();
    if (sources_[source].starts != nullptr) {
        sources_[source].starts->let_go_all();
    }
}

void DestinationValues::note_on(SourceIndex module, std::size_t frame, std::uint8_t pitch,
                                std::uint8_t velocity, double tune) noexcept EVENFLOW_REALTIME
{
    settle();
    if (CvHeldNotes* const hears = sources_[module].links.hears) {
        hears->note_on(graph_->now() + static_cast<std::int64_t>(frame), pitch, velocity, tune);
    }
}

void DestinationValues::note_off(SourceIndex module, std::size_t frame,
                                 std::uint8_t pitch) noexcept EVENFLOW_REALTIME
{
    settle();
    if (CvHeldNotes* const hears = sources_[module].links.hears) {
        hears->note_off(graph_->now() + static_cast<std::int64_t>(frame), pitch);
    }
}

void DestinationValues::end_notes(SourceIndex module) noexcept EVENFLOW_REALTIME
{
    settle();
    if (CvHeldNotes* const hears = sources_[module].links.hears) {
        hears->end_all();
    }
}

void DestinationValues::retrigger(ModulatorId modulator, bool held) noexcept EVENFLOW_REALTIME
{
    const std::size_t place = find_from(sources_, ModulationSource{modulator}, 0);
    if (place == sources_.size()) {
        return;
    }
    if (held) {
        press(place, 0);
    } else {
        let_go(place, 0);
    }
}

void DestinationValues::wake(Index first) noexcept EVENFLOW_REALTIME
{
    for (Index n = first; n != none; n = next_reading_[n]) {
        if (std::exchange(controls_[n].rests, false)) {
            graph_->sleep(destinations_[n].node, false);
        }
    }
}

bool DestinationValues::may_rest(const Destination& destination) const noexcept EVENFLOW_REALTIME
{
    return destination.only_by_hand() && !destination.was_driven && destination.block.steady
           && !destination.block.modulated && !destination.control->held()
           && destination.control->wakes_at() == CvModule::never
           && graph_->steady(destination.node, CvControl::base_value);
}

void DestinationValues::take_over(const ModulationDestination& id, double setting) noexcept
    EVENFLOW_REALTIME
{
    const Index first = place_of(id);
    wake(first);
    for_each_reading(first, [setting](Destination& each) noexcept EVENFLOW_REALTIME {
        if (each.driven()) {
            const double travel = std::clamp(each.range.travel_of_setting(setting), 0.0, 1.0);
            each.each_control([travel](CvControl& control) noexcept EVENFLOW_REALTIME {
                control.take_over(travel);
            });
        }
    });
}

void DestinationValues::take_over_at(Index destination, double travel, std::size_t after) noexcept
    EVENFLOW_REALTIME
{
    wake(destination);
    for_each_reading(destination, [&](Destination& each) noexcept EVENFLOW_REALTIME {
        if (each.driven()) {
            each.each_control([&](CvControl& control) noexcept EVENFLOW_REALTIME {
                control.take_over(travel, static_cast<std::int64_t>(after));
            });
        }
    });
}

DestinationValues::Index
DestinationValues::place_of(const ModulationDestination& destination) const noexcept
    EVENFLOW_REALTIME
{
    const auto found = places_.find(Id::of(destination));
    return found != places_.end() ? found->second : none;
}

std::optional<double> DestinationValues::stands_at(Index destination) const noexcept
    EVENFLOW_REALTIME
{
    for (Index n = destination; n != none; n = next_reading_[n]) {
        const Destination& each = destinations_[n];
        if (each.control != nullptr) {
            if (each.control->held()) {
                return each.control->held_at();
            }
            if (frames_ == 0) {
                return std::nullopt;
            }
            return graph_->at(each.node, CvControl::base_value, frames_ - 1);
        }
    }
    return std::nullopt;
}

bool DestinationValues::layered(Index destination) const noexcept EVENFLOW_REALTIME
{
    for (Index n = destination; n != none; n = next_reading_[n]) {
        const Destination& each = destinations_[n];
        if (each.control != nullptr) {
            return each.control->layered();
        }
    }
    return false;
}

std::optional<DestinationRange>
DestinationValues::values_of(const ModulationDestination& id) const noexcept
{
    const Index found = place_of(id);
    return found != none ? std::optional{destinations_[found].range} : std::nullopt;
}

void DestinationValues::release(const ModulationDestination& id,
                                std::size_t glide_frames) noexcept EVENFLOW_REALTIME
{
    const Index first = place_of(id);
    wake(first);
    for_each_reading(first, [glide_frames](Destination& each) noexcept EVENFLOW_REALTIME {
        if (each.control != nullptr) {
            each.each_control([glide_frames](CvControl& control) noexcept EVENFLOW_REALTIME {
                control.release(static_cast<std::int64_t>(glide_frames));
            });
        }
    });
}

void DestinationValues::run(std::size_t frames, const ModulationTime& time,
                            std::size_t ramp_frames, std::size_t first) noexcept
    EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    settle(); // what the graph did not reach in the run before
    // The transport is a gate, on while it plays.
    const bool stops = was_playing_ && (!time.playing || time.starts);
    for (const SourceIndex n : from_outside_) {
        if (std::holds_alternative<TransportSource>(sources_[n].id)) {
            if (stops) {
                let_go(n, 0);
            }
            if (time.starts) {
                press(n, 0);
            }
        }
    }
    was_playing_ = time.playing;
    frames_ = frames;
    ramp_frames_ = ramp_frames;
    first_ = first;
    if (time.starts && time.ticks_per_frame > 0.0) {
        song_frame_ = std::llround((static_cast<double>(time.tick) + time.into_tick)
                                   / time.ticks_per_frame);
    }
    for (Notes& notes : notes_) {
        if (!notes.fed) {
            start_voices(notes);
        }
    }
    drop_taken_notes();
    for (const SourceIndex n : from_outside_) {
        Source& source = sources_[n];
        if (source.given != nullptr && source.feed == nullptr) {
            source.given->give(std::exchange(source.next_output, nullptr), frames, graph_->now());
        }
        if (source.links.from_device != nullptr) {
            const std::size_t channel =
                source.links.from_device->channel().value_or(device_channels_.size());
            const float* const samples =
                channel < device_channels_.size() ? device_channels_[channel] : nullptr;
            source.links.from_device->give(samples != nullptr ? samples + device_first_ : nullptr,
                                     frames, graph_->now());
        }
    }
    device_channels_ = {};
    send_bases();
    graph_->start(frames, song_frame_, time);
    song_frame_ += static_cast<std::int64_t>(frames);
    running_ = true;
    next_stop_ = next_read_ = next_feed_ = 0;
    for (const Index n : idle_) {
        const double base = controls_[controls_[n].of].base;
        if (controls_[n].still_at != base) {
            read_own(destinations_[n], base);
            const Destination& now = destinations_[n];
            controls_[n].still_at =
                now.block.steady ? base : nothing;
        }
    }
    reach(0);
}

void DestinationValues::hear_voices(const NoteVoices& voices) noexcept EVENFLOW_REALTIME
{
    for (Notes& notes : notes_) {
        if (notes.voices == &voices) {
            start_voices(notes);
        }
    }
}

void DestinationValues::start_voices(Notes& notes) noexcept EVENFLOW_REALTIME
{
    const std::int64_t block = graph_->now() - static_cast<std::int64_t>(first_);
    std::span<const NoteVoices::Event> events = notes.voices->events();
    // Those of this run, and which voice was followed before them.
    std::optional<std::size_t> followed = notes.voices->followed_before();
    std::size_t begin = 0;
    for (; begin < events.size() && events[begin].frame < first_; ++begin) {
        if (events[begin].starts) {
            followed = events[begin].voice;
        }
    }
    std::size_t end = begin;
    while (end < events.size() && events[end].frame < first_ + frames_) {
        ++end;
    }
    events = events.subspan(begin, end - begin);
    std::span<const NoteVoices::Moved> moved = notes.voices->moved();
    while (!moved.empty() && moved.front().frame < first_) {
        moved = moved.subspan(1);
    }
    while (!moved.empty() && moved.back().frame >= first_ + frames_) {
        moved = moved.first(moved.size() - 1);
    }

    std::bitset<NoteVoices::count> used = notes.awake;
    if (first_ == 0) {
        used = notes.voices->in_use_before();
    }
    std::bitset<NoteVoices::count> starts;
    for (const NoteVoices::Event& event : events) {
        starts[event.voice] = starts[event.voice] || event.starts;
    }
    for (std::size_t voice = 0; voice < NoteVoices::count; ++voice) {
        const bool wakes = used[voice] || starts[voice];
        if (wakes == notes.awake[voice]) {
            continue;
        }
        notes.awake[voice] = wakes;
        if (used[voice]) {
            // It plays already, though nothing here has heard it.
            notes.notes[voice]->has(notes.voices->voice(voice));
        }
        for (const std::size_t node : notes.nodes[voice]) {
            graph_->sleep(node, !wakes);
        }
    }
    for (const NoteVoices::Event& event : events) {
        notes.notes[event.voice]->hear(events, moved, block);
        if (event.starts) {
            for (const std::size_t node : notes.nodes[event.voice]) {
                graph_->begin_anew(node, block + static_cast<std::int64_t>(event.frame));
            }
        }
    }
    for (const NoteVoices::Moved& each : moved) {
        notes.notes[each.voice]->hear(events, moved, block);
    }
    for (Source& source : sources_) {
        if (source.notes == notes.voices && source.followed != nullptr) {
            source.followed->hear(events, followed, block);
        }
    }
}

void DestinationValues::send_bases() noexcept EVENFLOW_REALTIME
{
    for (const auto& [stage, n] : reads_) {
        const Destination& destination = destinations_[n];
        const double base = controls_[controls_[n].of].base;
        if (controls_[n].sent == base) {
            continue;
        }
        controls_[n].sent = base;
        if (std::exchange(controls_[n].rests, false)) {
            graph_->sleep(destination.node, false);
        }
        const double travel = destination.range.travel_of(base);
        graph_->set(destination.node, CvControl::base, travel);
        for (const Voiced& voiced : destination.voiced) {
            for (std::size_t voice = 0; voice <= NoteVoices::count; ++voice) {
                graph_->set(voiced.first + voice, CvControl::base, travel);
            }
        }
    }
}

void DestinationValues::reach(std::size_t point) noexcept EVENFLOW_REALTIME
{
    if (!running_) {
        return;
    }
    const std::size_t end = point >= none / stages_in_point_ - 1
                                ? none
                                : (point + 1) * stages_in_point_;
    while (next_stop_ < stops_.size() && stops_[next_stop_] < end) {
        reach_stage(stops_[next_stop_++]);
    }
    if (next_stop_ == stops_.size()) {
        graph_->finish();
        running_ = false;
        publish_sources();
    }
}

void DestinationValues::reach_all() noexcept EVENFLOW_REALTIME
{
    reach(none);
}

void DestinationValues::drop_taken_notes() noexcept EVENFLOW_REALTIME
{
    const auto drop = [this](CvNoteLog& log) noexcept EVENFLOW_REALTIME {
        std::uint64_t had = log.written(); // all, if nothing takes them
        for (const Made& made : made_) {
            had = made.log == &log ? std::min(had, made.had) : had;
        }
        log.drop(had);
    };
    for (const Made& made : made_) {
        if (made.log != nullptr) {
            drop(*made.log);
        }
    }
    for (const Source& source : sources_) {
        if (source.links.sends != nullptr) {
            drop(*source.links.sends);
        }
    }
}

void DestinationValues::reach_stage(std::size_t stage) noexcept EVENFLOW_REALTIME
{
    // What comes from outside first, given what was worked out before.
    for (; next_feed_ < feeds_.size() && feeds_[next_feed_].first <= stage; ++next_feed_) {
        Source& source = sources_[feeds_[next_feed_].second];
        if (source.links.follower != nullptr) {
            source.links.follower->hear(std::exchange(source.sound_left, nullptr),
                                  std::exchange(source.sound_right, nullptr), frames_);
        } else {
            feeding_ = true;
            source.feed->feed();
            feeding_ = false;
            if (source.given != nullptr) {
                source.given->give(std::exchange(source.next_output, nullptr), frames_,
                                   graph_->now());
            }
        }
    }
    graph_->reach(stage);
    for (; next_read_ < reads_.size() && reads_[next_read_].first <= stage; ++next_read_) {
        const Index n = reads_[next_read_].second;
        Control& control = controls_[n];
        if (control.rests) {
            continue;
        }
        Destination& destination = destinations_[n];
        read(destination, controls_[control.of].base);
        if (may_rest(destination)) {
            control.rests = true;
            graph_->sleep(destination.node, true);
        }
    }
}

void DestinationValues::read_own(Destination& destination, double base) noexcept EVENFLOW_REALTIME
{
    const DestinationRange& range = destination.range;
    GainRamp& ramp = destination.base_ramp;
    GainRamp& leaving = destination.leaving;
    ramp.set_target(base, range.smoothed ? ramp_frames_ : 0);
    leaving.set_target(0.0, ramp_frames_);
    destination.base_shown.publish(nothing);
    if (leaving.settled()) {
        destination.shown.publish(nothing);
        if (ramp.settled()) {
            destination.block = {.value = ramp.value()};
        } else {
            for (std::size_t n = 0; n < frames_; ++n) {
                destination.values[n] = ramp.next();
            }
            destination.block = {.steady = false, .values = destination.values.data()};
        }
        destination.last = destination.block.at(frames_ - 1);
        destination.travel = range.travel_of(destination.last);
        return;
    }
    for (std::size_t n = 0; n < frames_; ++n) {
        const double travel = range.travel_of(ramp.next()) + leaving.next();
        destination.travel = std::clamp(travel, 0.0, 1.0);
        destination.values[n] = range.value_at(destination.travel);
    }
    destination.last = destination.values[frames_ - 1];
    destination.block = {
        .steady = false, .values = destination.values.data(), .modulated = true};
    destination.shown.publish(destination.last);
}

void DestinationValues::read(Destination& destination, double base) noexcept EVENFLOW_REALTIME
{
    // In this block too if it has just let go of the last of it.
    const bool driven = destination.control->driven();
    const bool was_driven = std::exchange(destination.was_driven, driven);
    const bool clamped = destination.control->was_clamped();
    if (!driven && !was_driven && destination.connections.empty()) {
        read_own(destination, base);
        return;
    }
    const DestinationRange& range = destination.range;
    GainRamp& leaving = destination.leaving;
    destination.base_ramp.set_target(base, 0);
    leaving.set_target(0.0, ramp_frames_);
    destination.base_shown.publish(
        driven ? range.value_at(
                     graph_->at(destination.node, CvControl::base_value, frames_ - 1))
               : nothing);
    const std::optional<double> stands =
        leaving.settled() ? graph_->steady(destination.node, CvControl::value) : std::nullopt;
    if (stands) {
        destination.travel = *stands;
        destination.last = range.value_at(*stands);
        destination.block = {.value = destination.last, .clamped = clamped, .modulated = true};
        destination.shown.publish(destination.last);
        return;
    }
    const std::span<double> values = std::span(destination.values).first(frames_);
    graph_->read(destination.node, CvControl::value, values);
    if (!leaving.settled()) {
        for (double& value : values) {
            value = std::clamp(value + leaving.next(), 0.0, 1.0);
        }
    }
    destination.travel = values.back();
    if (range.curve == DestinationRange::Curve::volume && range.steps <= 1) {
        // volume_gain_at(), which at 0 and at 1 is this too.
        for (const double top = range.max; double& value : values) {
            value = top * value * value * value;
        }
    } else if (range.curve == DestinationRange::Curve::linear && range.steps <= 1) {
        for (const double low = range.min, span = range.max - range.min; double& value : values) {
            value = low + value * span;
        }
    } else {
        for (double& value : values) {
            value = range.value_at(value);
        }
    }
    destination.last = values.back();
    destination.block = {
        .steady = false, .values = values.data(), .clamped = clamped, .modulated = true};
    if (!range.smoothed) {
        destination.block.jumps = std::span(destination.jumps)
                                      .first(graph_->jumps(destination.node, CvControl::value,
                                                           destination.jumps));
    }
    destination.shown.publish(destination.last);
}

double DestinationValues::part_of(const Source& source, double volts) noexcept EVENFLOW_REALTIME
{
    return volts / source.range.high;
}

void DestinationValues::publish_sources() noexcept EVENFLOW_REALTIME
{
    const std::size_t last = frames_ - 1;
    for (Source& source : sources_) {
        source.shown.publish(part_of(
            source, graph_->at(source.heard,
                               source.heard_output(), last)));
    }
    for (const Notes& notes : notes_) {
        for (Source& source : sources_) {
            if (source.notes != notes.voices) {
                continue;
            }
            for (std::size_t voice = 0; voice < NoteVoices::count; ++voice) {
                source.voices_shown[voice].publish(
                    notes.awake[voice]
                        ? part_of(source, graph_->at(source.node + voice, source.output, last))
                        : nothing);
            }
        }
    }
}

std::bitset<NoteVoices::count> DestinationValues::sounding(const NoteVoices& voices) const noexcept
    EVENFLOW_REALTIME
{
    std::bitset<NoteVoices::count> found;
    for (const Notes& notes : notes_) {
        if (notes.voices != &voices) {
            continue;
        }
        for (const Source& source : sources_) {
            if (source.notes != &voices) {
                continue;
            }
            for (std::size_t voice = 0; voice < source.envelopes.size(); ++voice) {
                if (notes.awake[voice] && !source.envelopes[voice]->idle()) {
                    found[voice] = true;
                }
            }
        }
    }
    return found;
}

double DestinationValues::voice_output(SourceIndex index, std::size_t voice,
                                       std::size_t frame) const noexcept EVENFLOW_REALTIME
{
    const Source& source = sources_[index];
    return part_of(source, graph_->at(source.node + voice, source.output, frame));
}

double DestinationValues::voice_at(Index index, std::uint64_t track, std::size_t voice,
                                   std::size_t frame) const noexcept EVENFLOW_REALTIME
{
    const Destination& destination = destinations_[index];
    for (const Voiced& voiced : destination.voiced) {
        if (voiced.notes->track() == track) {
            return destination.range.value_at(
                graph_->at(voiced.first + voice, CvControl::value, frame));
        }
    }
    return destination.block.at(frame);
}

bool DestinationValues::unmodulated(Index destination) const noexcept EVENFLOW_REALTIME
{
    const Destination& asked = destinations_[destination];
    return asked.connections.empty() && !asked.driven() && asked.leaving.settled()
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
    if (graph_ == nullptr || previous.graph_ == nullptr) {
        return;
    }
    was_playing_ = previous.was_playing_;
    song_frame_ = previous.song_frame_;
    // Who holds a control is known here, whatever it was before.
    for (Destination& destination : destinations_) {
        destination.held = destination.control != nullptr && destination.control->held();
    }
    send_bases(); // so that one that is on its way goes on there
    graph_->take_over_from(*previous.graph_);
    for (const auto& [stage, n] : reads_) {
        graph_->sleep(destinations_[n].node, false); // it may have rested there
    }
    for (Notes& notes : notes_) {
        const auto old = std::ranges::find_if(
            previous.notes_, [&notes](const Notes& each) noexcept EVENFLOW_REALTIME {
                return each.voices->track() == notes.voices->track();
            });
        if (old != previous.notes_.end()) {
            notes.awake = old->awake;
        }
        for (std::size_t voice = 0; voice < NoteVoices::count; ++voice) {
            for (const std::size_t node : notes.nodes[voice]) {
                graph_->sleep(node, !notes.awake[voice]);
            }
        }
    }
    for (Made& made : made_) {
        const auto old = std::ranges::find_if(
            previous.made_, [&made](const Made& each) noexcept EVENFLOW_REALTIME {
                return each.input == made.input && each.module == made.module
                       && each.reader == made.reader && each.log != nullptr;
            });
        if (made.log != nullptr) { // a new one starts with what is made from now on
            made.had = old != previous.made_.end() ? old->had : made.log->written();
        }
    }
    std::size_t next = 0;
    for (Source& source : sources_) {
        const std::size_t place = find_from(previous.sources_, source.id, next);
        if (place < previous.sources_.size()) {
            source.shown = previous.sources_[place].shown;
            next = place + 1;
        }
    }
    next = 0;
    for (Index n = 0; n < destinations_.size(); ++n) {
        Destination& destination = destinations_[n];
        std::size_t place = find_if_from(
            previous.destinations_, next,
            [&destination](const Destination& old) noexcept EVENFLOW_REALTIME {
                return old.reading == destination.reading && old.id == destination.id;
            });
        const bool same = place < previous.destinations_.size();
        if (same) {
            next = place + 1;
        } else if (destination.reading != 0) {
            // It goes on from the Destination itself.
            place = find_from(previous.destinations_, destination.id, 0);
        }
        if (place < previous.destinations_.size()) {
            take_over(destination, controls_[controls_[n].of].base, previous.destinations_[place],
                      same);
        }
    }
}

void DestinationValues::take_over(Destination& destination, double base, const Destination& old,
                                  bool same) noexcept EVENFLOW_REALTIME
{
    destination.last = old.last;
    destination.travel = old.travel;
    destination.shown = old.shown;
    destination.base_shown = old.base_shown;
    destination.base_ramp = old.base_ramp;
    destination.leaving = {};
    if (destination.control != nullptr && old.control != nullptr && same) {
        // The patch goes on with it.
        destination.leaving = old.leaving;
        destination.was_driven = old.was_driven;
        if (!destination.held) {
            destination.each_control([this](CvControl& control) noexcept EVENFLOW_REALTIME {
                control.release(static_cast<std::int64_t>(ramp_of_edit()));
            });
        }
        return;
    }
    if (destination.range.steps > 1) {
        return; // there is nothing between two steps
    }
    double from = 0.0; // without what is left
    if (destination.control != nullptr) {
        if (!destination.range.smoothed) {
            destination.leaving = old.leaving;
            return;
        }
        from = destination.range.travel_of(base);
    } else {
        from = destination.range.travel_of(old.base_ramp.value());
    }
    // An edit may have changed the range too.
    destination.leaving.set_target(destination.range.travel_of(old.last) - from, 0);
}

// ---- Any thread -----------------------------------------------------------------

std::optional<double>
DestinationValues::modulated(const ModulationDestination& destination) const noexcept
{
    const std::size_t place = find_from(destinations_, destination, 0);
    const double value = place < destinations_.size()
                             ? destinations_[place].shown.read()
                             : std::numeric_limits<double>::quiet_NaN();
    return std::isnan(value) ? std::nullopt : std::optional<double>(value);
}

std::optional<double> DestinationValues::setting(const Destination& destination,
                                                 double value) noexcept
{
    if (std::isnan(value)) {
        return std::nullopt;
    }
    return destination.range.curve == DestinationRange::Curve::volume ? gain_to_db(value) : value;
}

std::optional<double>
DestinationValues::modulated_setting(const ModulationDestination& destination) const noexcept
{
    const std::size_t place = find_from(destinations_, destination, 0);
    return place < destinations_.size()
               ? setting(destinations_[place], destinations_[place].shown.read())
               : std::nullopt;
}

std::optional<double>
DestinationValues::base_setting(const ModulationDestination& destination) const noexcept
{
    const std::size_t place = find_from(destinations_, destination, 0);
    return place < destinations_.size()
               ? setting(destinations_[place], destinations_[place].base_shown.read())
               : std::nullopt;
}

std::vector<DestinationReading> DestinationValues::readings() const
{
    std::vector<DestinationReading> all;
    all.reserve(destinations_.size());
    for (const Destination& each : destinations_) {
        all.push_back({.destination = each.id,
                       .modulated = setting(each, each.shown.read()),
                       .base = setting(each, each.base_shown.read())});
    }
    return all;
}

std::optional<double> DestinationValues::output_of(ModulatorId modulator) const noexcept
{
    const auto found = std::ranges::find(sources_, ModulationSource{modulator}, &Source::id);
    const double value = found != sources_.end() ? found->shown.read() : nothing;
    return std::isnan(value) ? std::nullopt : std::optional<double>(value);
}

std::optional<std::size_t> DestinationValues::step_of(ModulatorId module,
                                                      std::size_t row) const noexcept
{
    const auto found = std::ranges::find_if(sources_, [module](const Source& source) {
        const auto* const output = std::get_if<ModuleOutput>(&source.id);
        return source.links.places != nullptr && output != nullptr && output->module == module;
    });
    return found != sources_.end() ? found->links.places->of(row) : std::nullopt;
}

std::optional<double> DestinationValues::volts_of(const ModuleOutput& output) const noexcept
{
    const auto found = std::ranges::find(sources_, ModulationSource{output}, &Source::id);
    const double value = found != sources_.end() ? found->shown.read() : nothing;
    return std::isnan(value) ? std::nullopt : std::optional<double>(value * found->range.high);
}

std::size_t
DestinationValues::voice_outputs_of(ModulatorId modulator,
                                    std::span<double, NoteVoices::count> outputs) const noexcept
{
    const auto found = std::ranges::find(sources_, ModulationSource{modulator}, &Source::id);
    std::size_t count = 0;
    if (found != sources_.end()) {
        for (const Published<double>& shown : found->voices_shown) {
            const double value = shown.read();
            if (!std::isnan(value)) {
                outputs[count++] = value;
            }
        }
    }
    return count;
}

} // namespace evenflow::engine
