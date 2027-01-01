// SPDX-License-Identifier: AGPL-3.0-or-later

#include "graph_builder.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <utility>
#include <variant>

namespace evenflow::engine {

void GraphBuilder::link_late_notes()
{
    const std::vector<Track>& tracks = project_.tracks();
    const auto place_of = [&tracks](TrackId id) {
        return static_cast<std::size_t>(std::ranges::find(tracks, id, &Track::id)
                                        - tracks.begin());
    };
    const auto make = [&](TrackId to, std::uint64_t by, DestinationValues::NotesIndex notes) {
        TrackNode& node = graph_.tracks_[place_of(to)];
        if (!node.late_notes) {
            node.late_notes = std::make_unique<LateNotes>(graph_, node);
            node.late_notes->tape.prepare();
        }
        node.late_notes->made.push_back({.by = by, .notes = notes});
    };
    for (const Track& track : tracks) {
        const bool patched =
            std::ranges::any_of(project_.amounts(), [&track](const ModulationAmount& amount) {
                const auto* const jack = std::get_if<NotesJackDestination>(&amount.destination);
                return jack != nullptr && jack->to == NotesInput{track.id};
            });
        if (patched) {
            make(track.id, static_cast<std::uint64_t>(track.id),
                 graph_.destinations_.add_notes(track.id));
        }
    }
    for (const NotesCable& cable : project_.notes_cables()) {
        const auto* const to = std::get_if<TrackId>(&cable.to);
        const auto* const module = std::get_if<ModulatorId>(&cable.from);
        if (to != nullptr && module != nullptr) {
            const auto by = static_cast<std::uint64_t>(cable.id);
            make(*to, by, graph_.destinations_.add_notes(*module, by));
        }
    }
    // So come those of the tracks that take their notes.
    std::vector<DestinationValues::Needs> needs(tracks.size());
    for (std::size_t n = 0; n < tracks.size(); ++n) {
        for (std::optional<TrackId> at = tracks[n].id; at;
             at = tracks[place_of(*at)].midi_input.track) {
            if (const LateNotes* const late = graph_.tracks_[place_of(*at)].late_notes.get()) {
                for (const LateNotes::Made& made : late->made) {
                    needs[n].notes.push_back(made.notes);
                }
            }
        }
    }
    for (std::size_t n = 0; n < tracks.size(); ++n) {
        if (needs[n].empty()) {
            continue;
        }
        if (!graph_.tracks_[n].late_notes) {
            graph_.tracks_[n].late_notes = std::make_unique<LateNotes>(graph_, graph_.tracks_[n]);
        }
        graph_.tracks_[n].late_notes->needs = std::move(needs[n]);
    }
}

void GraphBuilder::link_heard_notes()
{
    const auto heard_at = [this](const NotesInput& input) -> HeardNotes& {
        const auto found = std::ranges::find_if(
            graph_.heard_notes_, [&input](const auto& each) { return each->input == input; });
        return found != graph_.heard_notes_.end()
                   ? **found
                   : *graph_.heard_notes_.emplace_back(std::make_unique<HeardNotes>(graph_, input));
    };
    // A module always has one, and a Layer, which ends the notes of a cable that is taken out.
    const auto add_modules = [&heard_at](const std::vector<Modulator>& modulators) {
        for (const Modulator& modulator : modulators) {
            if (takes_notes(modulator.kind)) {
                (void)heard_at(modulator.id);
            }
        }
    };
    add_modules(project_.modulators());
    const auto add_all = [&add_modules](const Track& track) {
        for_each_modulators(track, [&](const std::vector<Modulator>& modulators, const auto&) {
            add_modules(modulators);
        });
    };
    add_all(project_.main());
    std::ranges::for_each(project_.tracks(), add_all);
    for (const Track& track : project_.tracks()) {
        if (track.kind != TrackKind::midi) {
            continue;
        }
        for_each_device(track.devices, [&heard_at](const Device& device) {
            if (const auto* const stack = std::get_if<StackDevice>(&device)) {
                for (const Layer& layer : stack->layers) {
                    (void)heard_at(layer.id);
                }
            }
        });
    }

    for (const ModulationAmount& amount : project_.amounts()) {
        const auto* const jack = std::get_if<NotesJackDestination>(&amount.destination);
        if (jack == nullptr || std::holds_alternative<TrackId>(jack->to)) {
            continue;
        }
        const TrackId player{std::visit(
            [](const auto id) { return static_cast<std::uint64_t>(id); }, jack->to)};
        HeardNotes& heard = heard_at(jack->to);
        if (std::ranges::find(heard.from, player, &HeardNotes::From::player) == heard.from.end()) {
            heard.from.push_back({.player = player, .made = graph_.destinations_.add_notes(jack->to)});
            heard.needs.notes.push_back(heard.from.back().made);
        }
    }
    const std::vector<Track>& tracks = project_.tracks();
    for (const NotesCable& cable : project_.notes_cables()) {
        if (std::holds_alternative<TrackId>(cable.to)) {
            continue; // among its LateNotes
        }
        HeardNotes& heard = heard_at(cable.to);
        const auto player = static_cast<std::uint64_t>(cable.id);
        if (const auto* const module = std::get_if<ModulatorId>(&cable.from)) {
            heard.from.push_back({.player = TrackId{player},
                                  .made = graph_.destinations_.add_notes(*module, player)});
            heard.needs.notes.push_back(heard.from.back().made);
            continue;
        }
        TrackNode& track = graph_.tracks_[static_cast<std::size_t>(
            std::ranges::find(tracks, std::get<TrackId>(cable.from), &Track::id)
            - tracks.begin())];
        track.notes_sent.prepare();
        heard.from.push_back({.player = TrackId{player}, .track = &track});
        if (track.late_notes) {
            heard.needs.add(track.late_notes->needs);
        }
    }
}

namespace {

// How many of the Layers it is in a note has to get past the MIDI effects of: with those of a
// Layer themselves, not their own.
std::size_t ways_in(const TrackInstrument& to)
{
    return to.layers.size() - (to.taken != nullptr ? 1U : 0U);
}
std::size_t ways_in(const TrackVoices& to)
{
    return to.layers.size();
}

} // namespace

bool GraphBuilder::past_effects(const std::vector<LayerId>& layers, std::size_t from,
                                std::size_t to) const
{
    for (std::size_t n = from; n < to; ++n) {
        if (std::ranges::any_of(graph_.layer_notes_, [&](const auto& each) {
                return each->layer == layers[n];
            })) {
            return true;
        }
    }
    return false;
}

LayerNotes& GraphBuilder::layer_notes(TrackNode& node, const std::vector<NoteZones>& through,
                                      const std::vector<LayerId>& layers, LayerNotes* outside)
{
    LayerNotes& made = *graph_.layer_notes_.emplace_back(
        std::make_unique<LayerNotes>(graph_, node, layers.back()));
    made.through = through;
    made.layers = layers;
    // Whoever plays it may do so late: the track, others that send to it, and cables.
    const auto wait_for = [&made](SourceFeed& late, const DestinationValues::Needs& needs) {
        if (!needs.empty()) {
            made.late.push_back(&late);
            made.needs.add(needs);
        }
    };
    for (std::size_t n = 0; n < graph_.tracks_.size(); ++n) {
        TrackNode& each = graph_.tracks_[n];
        const std::optional<MidiOutputTarget>& output = project_.tracks()[n].midi_output;
        if (each.late_notes && (&each == &node || (output && output->track == node.id))) {
            wait_for(*each.late_notes, each.late_notes->needs);
        }
    }
    for (const auto& heard : graph_.heard_notes_) {
        const auto* const layer = std::get_if<LayerId>(&heard->input);
        if (layer != nullptr && std::ranges::count(layers, *layer) > 0) {
            wait_for(*heard, heard->needs);
        }
    }
    if (outside != nullptr) {
        wait_for(*outside, outside->needs);
    }
    return made;
}

void GraphBuilder::link_layer_notes()
{
    for (const auto& effects : graph_.layer_notes_) {
        const std::size_t inside = effects->layers.size();
        const auto add = [&](auto& to, const auto& from, bool ends_too) {
            for (const auto& each : from) {
                const bool within =
                    each.layers.size() >= inside && each.layers[inside - 1] == effects->layer;
                if (!within || (inside > ways_in(each))) {
                    continue;
                }
                auto own = each;
                own.through.erase(own.through.begin(),
                                  own.through.begin() + static_cast<std::ptrdiff_t>(inside));
                own.behind_effects = past_effects(each.layers, inside, ways_in(each));
                if (!own.behind_effects || ends_too) {
                    to.push_back(std::move(own));
                }
            }
        };
        add(effects->instruments, graph_.instruments_, true);
        add(effects->voices, effects->track.pitch_gate_voices, false);
    }
}

void GraphBuilder::link_layers(HeardNotes& notes)
{
    const auto* const layer = std::get_if<LayerId>(&notes.input);
    if (layer == nullptr) {
        return;
    }
    const auto add = [this, layer](auto& to, const auto& from, bool ends_too) {
        for (const auto& each : from) {
            const auto found = std::ranges::find(each.layers, *layer);
            if (found == each.layers.end()) {
                continue;
            }
            const auto place = static_cast<std::size_t>(found - each.layers.begin());
            auto own = each;
            own.through.erase(own.through.begin(),
                              own.through.begin() + (found - each.layers.begin()));
            own.behind_effects = past_effects(each.layers, place, ways_in(each));
            if (!own.behind_effects || ends_too) {
                to.push_back(std::move(own));
            }
        }
    };
    add(notes.instruments, graph_.instruments_, true);
    for (const TrackNode& track : graph_.tracks_) {
        add(notes.voices, track.pitch_gate_voices, false);
    }
}

void GraphBuilder::route_notes()
{
    for (std::size_t n = 0; n < graph_.tracks_.size(); ++n) {
        TrackNode& node = graph_.tracks_[n];
        // Of the track whose Instrument plays them, wherever they come from.
        const std::shared_ptr<const Tuning>& shared =
            graph_.tunings_.emplace_back(project_.tuning_of(project_.tracks()[n]).tuning());
        const Tuning* const tuning = shared.get();
        const std::optional<double> bend_range = project_.tracks()[n].bend_range;
        node.tuning = tuning;
        node.bend_range = bend_range;
        for (const std::unique_ptr<PitchGateNode>& device : node.pitch_gates) {
            device->voices.set_tuning(tuning);
        }
        node.chain.for_each_notes([this, &node, tuning, bend_range](InstrumentNotes& notes,
                                               const std::vector<NoteZones>& through,
                                               const std::vector<LayerId>& layers) {
            notes.set_tuning(tuning, bend_range);
            graph_.instruments_.push_back(
                {.track = node.id,
                 .notes = &notes,
                 .behind_effects = past_effects(layers, 0, layers.size()),
                 .through = through,
                 .layers = layers});
        });
        for (TrackVoices& voices : node.pitch_gate_voices) {
            voices.behind_effects = past_effects(voices.layers, 0, voices.layers.size());
        }
    }
    for (const auto& effects : graph_.layer_notes_) {
        graph_.instruments_.push_back(
            {.track = effects->track.id,
             .taken = &effects->taken,
             .behind_effects = past_effects(effects->layers, 0, effects->layers.size() - 1),
             .through = effects->through,
             .layers = effects->layers});
    }
    link_layer_notes();
    for (const auto& heard : graph_.heard_notes_) {
        link_layers(*heard);
    }
    for (std::size_t n = 0; n < graph_.tracks_.size(); ++n) {
        const Track& track = project_.tracks()[n];
        TrackNode& node = graph_.tracks_[n];
        if (track.midi_input.track) {
            node.notes_from = graph_.find(*track.midi_input.track);
            node.takes_before = track.midi_input.before_effects;
            node.notes_from->notes_sent.prepare();
            node.midi_input = HeardMidi{.ports = 1, .track = node.notes_from->id};
        }
        // With an Instrument of its own, the notes are for it alone (TRK-12).
        if (track.midi_output && track.midi_output->track
            && !instrument_position_taken(track.devices)) {
            TrackNode& to = *graph_.find(*track.midi_output->track);
            if (to.chain.plays_notes()) {
                node.notes_to = &to;
                node.midi_destination = MidiDestination{
                    .channel = static_cast<std::uint8_t>(track.midi_output->channel - 1),
                    .instruments = to.id,
                    .source = node.id};
            }
        }
    }
    for (TrackNode& node : graph_.tracks_) {
        const auto place = graph_.note_order_.size();
        for (TrackNode* from = &node;
             from != nullptr
             && std::ranges::find(graph_.note_order_, from) == graph_.note_order_.end();
             from = from->notes_from) {
            graph_.note_order_.insert(
                graph_.note_order_.begin() + static_cast<std::ptrdiff_t>(place), from);
        }
    }
}

} // namespace evenflow::engine
