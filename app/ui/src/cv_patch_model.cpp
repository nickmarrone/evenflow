// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/cv_patch_model.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <type_traits>
#include <utility>

namespace evenflow::app {
namespace {

using Signal = CvPatchModel::Signal;

const std::vector<engine::Modulator>* modulators_of(const engine::Project& project,
                                                    const ModulationModel::Target& target)
{
    if (target.stack) {
        const engine::Track* const track = project.track_with(*target.stack);
        const auto* const stack =
            track != nullptr ? track->device<engine::StackDevice>(*target.stack) : nullptr;
        return stack != nullptr ? &stack->modulators : nullptr;
    }
    if (!target.track) {
        return &project.modulators();
    }
    if (*target.track == engine::main_track) {
        return &project.main().modulators;
    }
    const auto found = std::ranges::find(project.tracks(), *target.track, &engine::Track::id);
    return found != project.tracks().end() ? &found->modulators : nullptr;
}

std::string volts_text(double volts)
{
    const double rounded = std::round(volts * 10.0) / 10.0;
    const auto whole = static_cast<int>(rounded);
    const std::string number =
        static_cast<double>(whole) == rounded
            ? std::to_string(std::abs(whole))
            : std::to_string(std::abs(rounded)).substr(0, std::abs(rounded) < 10.0 ? 3 : 4);
    return (rounded < 0.0 ? "\u2212" : "") + number;
}

Signal signal_of(const engine::Project& project, const engine::ModulationSource& source)
{
    if (const auto* const output = std::get_if<engine::ModuleOutput>(&source)) {
        const engine::Modulator* const module = project.find_modulator(output->module);
        return module != nullptr && engine::is_gate_output(module->kind, output->output)
                   ? Signal::gate
                   : Signal::cv;
    }
    const auto* const voice = std::get_if<engine::VoiceSource>(&source);
    const auto* const note = std::get_if<engine::NoteValueSource>(&source);
    const bool gate = std::holds_alternative<engine::LaunchSource>(source)
                      || std::holds_alternative<engine::TransportSource>(source)
                      || (voice != nullptr && voice->output == engine::VoiceOutput::gate)
                      || (note != nullptr && note->value == engine::NoteValue::gate);
    return gate ? Signal::gate : Signal::cv;
}

std::string name_of(const engine::Project& project, const engine::NotesSource& source)
{
    if (const auto* const id = std::get_if<engine::ModulatorId>(&source)) {
        const engine::Modulator* const module = project.find_modulator(*id);
        return module != nullptr ? module->name : "?";
    }
    const auto track = std::ranges::find(project.tracks(), std::get<engine::TrackId>(source),
                                         &engine::Track::id);
    return (track != project.tracks().end() ? track->name : std::string("?")) + ": Notes";
}

std::string name_of(const engine::Project& project, const engine::NotesInput& input)
{
    if (const auto* const layer = std::get_if<engine::LayerId>(&input)) {
        const engine::Layer* const found = project.layer(*layer);
        return found != nullptr ? found->name : "?";
    }
    if (const auto* const track = std::get_if<engine::TrackId>(&input)) {
        return name_of(project, engine::NotesSource{*track});
    }
    return name_of(project, engine::NotesSource{std::get<engine::ModulatorId>(input)});
}

} // namespace

CvPatchModel::CvPatchModel(ProjectSession& session, ModulationModel& modulation)
    : session_(session), modulation_(modulation)
{}

const CvPatchModel::Card* CvPatchModel::View::card(engine::ModulatorId id) const noexcept
{
    const auto found = std::ranges::find(cards, id, &Card::id);
    return found != cards.end() ? &*found : nullptr;
}

CvPatchModel::View CvPatchModel::view(const ModulationModel::Target& target) const
{
    View view;
    const engine::Project& project = session_.project();
    const std::vector<engine::Modulator>* const modules =
        target.project == session_.generation() ? modulators_of(project, target) : nullptr;
    if (modules == nullptr) {
        return view;
    }
    const auto tags_at = [&project](const engine::ModulationDestination& to) {
        std::vector<std::string> tags;
        for (const engine::ModulationAmount& amount : project.amounts()) {
            if (amount.destination == to) {
                tags.push_back(project.tag_of(amount.source));
            }
        }
        return tags;
    };
    for (const engine::Modulator& module : *modules) {
        const engine::ModulationSource first{module.id};
        Card& card = view.cards.emplace_back(Card{.id = module.id,
                                                  .name = module.name,
                                                  .tag = project.tag_of(first),
                                                  .kind = modulation_.kind_of(first),
                                                  .colour = module.colour,
                                                  .on = module.on,
                                                  .place = module.place});
        const auto add = [&](const engine::ModulationDestination& to, std::string_view name,
                             Signal signal, bool always) {
            std::vector<std::string> tags = tags_at(to);
            if (always || !tags.empty()) {
                card.inputs.push_back({.to = to,
                                       .name = std::string(name),
                                       .signal = signal,
                                       .tags = std::move(tags)});
            }
        };
        if (engine::takes_notes(module.kind)) {
            Input notes{.to = engine::NotesInput{module.id},
                        .name = "Notes",
                        .signal = Signal::notes};
            for (const engine::NotesCable& cable : project.notes_cables()) {
                if (cable.to == engine::NotesInput{module.id}) {
                    const auto* const by = std::get_if<engine::ModulatorId>(&cable.from);
                    notes.tags.push_back(
                        by != nullptr ? project.tag_of(engine::ModulationSource{*by}) : "");
                }
            }
            card.inputs.push_back(std::move(notes));
        }
        if (engine::has_notes_jacks(module.kind)) {
            using engine::NotesJack;
            const auto jack = [&](NotesJack which, const char* name, Signal signal) {
                add(engine::NotesJackDestination{.to = module.id, .jack = which}, name, signal,
                    true);
            };
            jack(NotesJack::pitch, "Pitch", Signal::cv);
            jack(NotesJack::gate, "Gate", Signal::gate);
            jack(NotesJack::velocity, "Velocity", Signal::cv);
        }
        const std::span<const engine::EffectSetting> settings =
            engine::modulator_settings(module.kind);
        for (std::size_t n = 0; n < settings.size(); ++n) {
            add(engine::ModulatorSettingDestination{.modulator = module.id, .setting = n},
                settings[n].name, settings[n].gate ? Signal::gate : Signal::cv,
                settings[n].volts);
        }
        for (std::size_t n = 0; n < engine::output_count(module.kind); ++n) {
            const engine::ModulationSource source = engine::ModuleOutput{module.id, n};
            const engine::CvRange range = module.range(n);
            card.outputs.push_back(
                {.from = source,
                 .name = engine::module_output_name(module.kind, n),
                 .signal = signal_of(project, source),
                 .range = volts_text(range.low) + "\u2013" + volts_text(range.high) + " V"});
        }
        if (engine::sends_notes(module.kind)) {
            card.outputs.push_back({.from = engine::NotesSource{module.id},
                                    .name = "Notes",
                                    .signal = Signal::notes});
        }
    }

    const auto outside = [](std::vector<Outside>& all, std::string name, auto what,
                            Signal signal) {
        const std::variant<From, To> wanted{std::move(what)};
        auto found = std::ranges::find(all, wanted, &Outside::what);
        if (found == all.end()) {
            all.push_back({.name = std::move(name), .what = wanted, .signal = signal});
            found = all.end() - 1;
        }
        return End{.jack = static_cast<std::size_t>(found - all.begin())};
    };
    // At a card, if it is one of these.
    const auto at_output = [&view](const From& from) -> std::optional<End> {
        for (const Card& card : view.cards) {
            const auto found = std::ranges::find(card.outputs, from, &Output::from);
            if (found != card.outputs.end()) {
                return End{.card = card.id,
                           .jack = static_cast<std::size_t>(found - card.outputs.begin())};
            }
        }
        return std::nullopt;
    };
    const auto at_input = [&view](const To& to) -> std::optional<End> {
        for (const Card& card : view.cards) {
            const auto found = std::ranges::find(card.inputs, to, &Input::to);
            if (found != card.inputs.end()) {
                return End{.card = card.id,
                           .jack = static_cast<std::size_t>(found - card.inputs.begin())};
            }
        }
        return std::nullopt;
    };
    const auto join = [&](CableId id, const From& from, const To& to, Signal signal,
                          auto&& from_name, auto&& to_name) {
        const std::optional<End> begins = at_output(from);
        const std::optional<End> ends = at_input(to);
        if (begins || ends) {
            view.cables.push_back(
                {.id = id,
                 .from = begins ? *begins : outside(view.comes_in, from_name(), from, signal),
                 .to = ends ? *ends : outside(view.driven, to_name(), to, signal),
                 .signal = signal});
        }
    };
    for (const engine::ModulationAmount& amount : project.amounts()) {
        join(amount.id, amount.source, amount.destination, signal_of(project, amount.source),
             [&] { return modulation_.name_of(amount.source); },
             [&] { return modulation_.destination_name(amount.destination); });
    }
    for (const engine::NotesCable& cable : project.notes_cables()) {
        join(cable.id, cable.from, cable.to, Signal::notes,
             [&] { return name_of(project, cable.from); },
             [&] { return name_of(project, cable.to); });
    }
    return view;
}

std::string CvPatchModel::refusal(const From& from, const To& to) const
{
    const engine::Project& project = session_.project();
    const auto* const sends = std::get_if<engine::NotesSource>(&from);
    const auto* const takes = std::get_if<engine::NotesInput>(&to);
    if (sends != nullptr && takes != nullptr) {
        if (!project.sends_notes(*sends) || !project.takes_notes(*takes)) {
            return "That is no longer there.";
        }
        const std::optional<std::string> refused = project.notes_cable_refusal(*sends, *takes);
        return refused.value_or("");
    }
    if (sends != nullptr) {
        return "Notes go to an input for notes. Notes to CV makes voltages of them.";
    }
    if (takes != nullptr) {
        return "That takes notes. CV to notes makes them of voltages.";
    }
    const auto& source = std::get<engine::ModulationSource>(from);
    const auto& destination = std::get<engine::ModulationDestination>(to);
    if (!project.has(source) || !project.has(destination)) {
        return "That is no longer there.";
    }
    if (std::ranges::any_of(project.amounts(), [&](const engine::ModulationAmount& amount) {
            return amount.source == source && amount.destination == destination;
        })) {
        return "Those are joined already.";
    }
    return {};
}

std::string CvPatchModel::patch(const From& from, const To& to)
{
    if (std::string refused = refusal(from, to); !refused.empty()) {
        return refused;
    }
    if (const auto* const source = std::get_if<engine::ModulationSource>(&from)) {
        return modulation_.map(*source, std::get<engine::ModulationDestination>(to));
    }
    return session_.editor().edit("Patch Notes", [&] {
        (void)session_.project().add_notes_cable(std::get<engine::NotesSource>(from),
                                                 std::get<engine::NotesInput>(to));
    });
}

std::string CvPatchModel::add(const ModulationModel::Target& target,
                              const engine::ModulatorKind& kind,
                              const std::optional<engine::Modulator::Place>& place)
{
    engine::Project& project = session_.project();
    if (target.project != session_.generation() || modulators_of(project, target) == nullptr) {
        return "That is no longer there.";
    }
    return session_.editor().edit(
        std::string("Add ") + engine::modulator_kind_name(kind), [&]() -> std::string {
            const engine::ModulatorOwner owner = target.owner();
            const std::optional<engine::ModulatorId> added = std::visit(
                [&]<typename Kind>(const Kind& tool) -> std::optional<engine::ModulatorId> {
                    if constexpr (std::is_same_v<Kind, engine::Lfo>) {
                        return project.add_lfo(owner);
                    } else if constexpr (std::is_same_v<Kind, engine::Envelope>) {
                        return project.add_envelope(owner);
                    } else if constexpr (std::is_same_v<Kind, engine::StepSequencer>) {
                        return project.add_step_sequencer(owner);
                    } else if constexpr (std::is_same_v<Kind, engine::Follower>) {
                        return project.add_follower(owner);
                    } else if constexpr (std::is_same_v<Kind, engine::RandomModulator>) {
                        return project.add_random(owner);
                    } else if constexpr (std::is_same_v<Kind, engine::NotesToCv>) {
                        return project.add_notes_to_cv(owner);
                    } else if constexpr (engine::CvTool<Kind>) {
                        return project.add_tool(tool, owner);
                    } else {
                        return std::nullopt;
                    }
                },
                kind);
            if (!added) {
                return "Clip Modulation is added in a clip.";
            }
            if (place) {
                engine::Modulator module = project.modulator(*added);
                module.place = place;
                project.set_modulator(module);
            }
            return {};
        });
}

std::string CvPatchModel::unplug(const CableId& cable)
{
    if (const auto* const amount = std::get_if<engine::AmountId>(&cable)) {
        return modulation_.remove_amount(*amount);
    }
    const engine::NotesCableId notes = std::get<engine::NotesCableId>(cable);
    if (std::ranges::count(session_.project().notes_cables(), notes, &engine::NotesCable::id)
        == 0) {
        return "That is no longer there.";
    }
    return session_.editor().edit("Unplug Notes",
                                  [&] { session_.project().remove_notes_cable(notes); });
}

std::string CvPatchModel::move_card(const ModulationModel::Target& target,
                                    engine::ModulatorId card,
                                    const engine::Modulator::Place& place, Gesture gesture)
{
    const std::vector<engine::Modulator>* const modules =
        target.project == session_.generation() ? modulators_of(session_.project(), target)
                                                : nullptr;
    if (modules == nullptr || std::ranges::count(*modules, card, &engine::Modulator::id) == 0) {
        return "That is no longer there.";
    }
    return session_.editor().edit(
        "Move Module",
        [&] {
            engine::Modulator moved = session_.project().modulator(card);
            constexpr double most = engine::Modulator::Place::most;
            moved.place = {.x = std::clamp(place.x, -most, most),
                           .y = std::clamp(place.y, -most, most)};
            session_.project().set_modulator(moved);
        },
        gesture);
}

std::vector<engine::Modulator::Place> CvPatchModel::places(std::span<const Box> boxes,
                                                           double height, double gap)
{
    using Place = engine::Modulator::Place;
    std::vector<Place> all(boxes.size());
    std::vector<std::size_t> placed;
    for (std::size_t n = 0; n < boxes.size(); ++n) {
        if (boxes[n].place) {
            all[n] = *boxes[n].place;
            placed.push_back(n);
        }
    }
    for (std::size_t n = 0; n < boxes.size(); ++n) {
        if (boxes[n].place) {
            continue;
        }
        const Box& box = boxes[n];
        Place at{.x = gap, .y = gap};
        double column = 0.0; // how far right the nearest of what is in the way here ends
        for (;;) {
            const auto in_the_way = std::ranges::find_if(placed, [&](std::size_t other) {
                return at.x < all[other].x + boxes[other].width + gap
                       && all[other].x < at.x + box.width + gap
                       && at.y < all[other].y + boxes[other].height + gap
                       && all[other].y < at.y + box.height + gap;
            });
            if (in_the_way == placed.end()) {
                break;
            }
            const double right = all[*in_the_way].x + boxes[*in_the_way].width + gap;
            column = column > at.x ? std::min(column, right) : right;
            at.y = all[*in_the_way].y + boxes[*in_the_way].height + gap;
            if (at.y + box.height + gap > height) {
                at = {.x = column, .y = gap};
                column = 0.0;
            }
        }
        all[n] = at;
        placed.push_back(n);
    }
    return all;
}

} // namespace evenflow::app
