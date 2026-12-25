// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/cv_patch_model.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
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

// Whether a setting does anything as the module's others are.
bool in_use(const engine::Modulator& module, std::size_t setting)
{
    if (const engine::Lfo* const lfo = module.lfo()) {
        using S = engine::LfoSetting;
        return setting == S::rate ? !lfo->synced : setting != S::cycle || lfo->synced;
    }
    if (const engine::Envelope* const envelope = module.envelope()) {
        using S = engine::EnvelopeSetting;
        using Mode = engine::EnvelopeMode;
        const Mode mode = envelope->mode;
        switch (setting) {
        case S::delay:
        case S::hold: return mode == Mode::dahdsr;
        case S::decay:
        case S::decay_curve: return mode != Mode::ar && mode != Mode::asr;
        case S::sustain: return mode == Mode::adsr || mode == Mode::dahdsr;
        case S::release:
        case S::release_curve: return mode != Mode::ad;
        default: return true;
        }
    }
    if (const engine::StepSequencer* const sequencer = module.step_sequencer()) {
        using S = engine::StepSequencerSetting;
        return setting == S::rate ? !sequencer->synced : setting != S::length || sequencer->synced;
    }
    if (const engine::Follower* const follower = module.follower()) {
        using S = engine::FollowerSetting;
        const bool decibels = follower->scale == engine::FollowerScale::decibels;
        switch (setting) {
        case S::low_cut_hz: return follower->low_cut;
        case S::high_cut_hz: return follower->high_cut;
        case S::floor:
        case S::ceiling: return decibels;
        case S::delay: return !follower->delay_synced;
        case S::delay_note: return follower->delay_synced;
        default: return true;
        }
    }
    if (const engine::RandomModulator* const random = module.random()) {
        using S = engine::RandomSetting;
        return setting == S::rate     ? !random->synced
               : setting == S::length ? random->synced
                                      : std::ranges::all_of(ModulationModel::random_settings, [&](auto each) {
                                            return ModulationModel::setting_index(each) != setting
                                                   || ModulationModel::uses(random->algorithm,
                                                                            each);
                                        });
    }
    if (const auto* const slew = std::get_if<engine::Slew>(&module.kind)) {
        using S = engine::Slew;
        const bool by_note = setting == S::rise_note || setting == S::fall_note;
        const bool by_time = setting == S::rise || setting == S::fall;
        return slew->synced ? !by_time : !by_note;
    }
    if (const auto* const div_mult = std::get_if<engine::DivMult>(&module.kind)) {
        const bool divides = div_mult->mode == engine::DivMultMode::divide;
        return setting == engine::DivMult::later      ? divides
               : setting == engine::DivMult::long_for ? !divides
                                                      : true;
    }
    if (const auto* const quantizer = std::get_if<engine::Quantizer>(&module.kind)) {
        return setting != engine::Quantizer::steps || quantizer->equal_steps;
    }
    return true;
}

// Those of a module of many parts that are not one of a part (TOOL-23, TOOL-26, TOOL-55).
std::size_t own_settings(const engine::ModulatorKind& kind, std::size_t all)
{
    if (std::holds_alternative<engine::Quantizer>(kind)) {
        return engine::Quantizer::notes;
    }
    if (std::holds_alternative<engine::Segments>(kind)) {
        return engine::Segments::segment;
    }
    if (std::holds_alternative<engine::Keyframes>(kind)) {
        return engine::Keyframes::channel;
    }
    if (std::holds_alternative<engine::GateSequencer>(kind)) {
        return 0;
    }
    return all;
}

using Rows = std::vector<std::vector<engine::ModulatorId>>;

// Without those that nothing stands in.
Rows rows_of(const std::vector<engine::Modulator>& modules)
{
    std::map<int, std::vector<engine::ModulatorId>> all;
    for (const engine::Modulator& module : modules) {
        all[module.row].push_back(module.id);
    }
    Rows rows;
    for (auto& [row, ids] : all) {
        rows.push_back(std::move(ids));
    }
    return rows;
}

Rows with(Rows rows, engine::ModulatorId card, const CvPatchModel::Place& place)
{
    if (place.before == card) {
        return rows;
    }
    for (std::vector<engine::ModulatorId>& row : rows) {
        std::erase(row, card);
    }
    if (place.row >= rows.size() && rows.size() < std::size_t{engine::Modulator::max_rows}) {
        rows.emplace_back();
    }
    std::vector<engine::ModulatorId>& into = rows[std::min(place.row, rows.size() - 1)];
    into.insert(place.before ? std::ranges::find(into, *place.before) : into.end(), card);
    std::erase_if(rows, [](const auto& row) { return row.empty(); });
    return rows;
}

void arrange(engine::Project& project, const ModulationModel::Target& target,
             engine::ModulatorId card, const CvPatchModel::Place& place)
{
    project.arrange_modulators(target.owner(),
                               with(rows_of(*modulators_of(project, target)), card, place));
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

const CvPatchModel::Setting* CvPatchModel::Card::setting(std::size_t index) const noexcept
{
    const auto found = std::ranges::find(settings, index, &Setting::index);
    return found != settings.end() ? &*found : nullptr;
}

std::string CvPatchModel::now(const Output& output) const
{
    const auto* const source = std::get_if<engine::ModulationSource>(&output.from);
    const auto* const jack =
        source != nullptr ? std::get_if<engine::ModuleOutput>(source) : nullptr;
    const std::optional<double> volts =
        jack != nullptr ? modulation_.volts(*jack) : std::nullopt;
    if (!volts) {
        return {};
    }
    if (output.signal == Signal::gate) {
        return *volts > 1.0 ? "on" : "";
    }
    const auto hundredths = static_cast<int>(std::lround(std::abs(*volts) * 100.0));
    const std::string decimals = std::to_string(100 + hundredths % 100).substr(1);
    return (*volts < 0.0 && hundredths > 0 ? "\u2212" : "") + std::to_string(hundredths / 100)
           + "." + decimals + " V";
}

std::vector<CvPatchModel::Choice> CvPatchModel::choices_of(const engine::Modulator& module) const
{
    const engine::ModulatorId id = module.id;
    if (const auto* const notes = std::get_if<engine::NotesToCv>(&module.kind)) {
        return {{.name = "Puts Out",
                 .choices = {"Most recent", "Lowest", "Highest"},
                 .value = static_cast<std::size_t>(notes->which),
                 .choose = [this, id](std::size_t chosen) {
                     return modulation_.set_note_choice(id,
                                                        static_cast<engine::NoteChoice>(chosen));
                 }}};
    }
    if (const auto* const in = std::get_if<engine::HardwareCvIn>(&module.kind)) {
        std::vector<std::string> names = modulation_.cv_inputs();
        const auto place = static_cast<std::size_t>(std::ranges::find(names, in->input)
                                                    - names.begin());
        return {{.name = "Input",
                 .choices = names,
                 .value = place,
                 .choose = [this, id, names](std::size_t chosen) {
                     return modulation_.set_cv_input(id, names.at(chosen));
                 }}};
    }
    const engine::ModulatorOwner owner = session_.project().modulator_owner(id);
    const ModulationModel::Target target{
        .project = session_.generation(), .track = owner.track, .stack = owner.stack};
    if (const engine::StepSequencer* const sequencer = module.step_sequencer()) {
        Choice steps{.name = "Steps",
                     .value = static_cast<std::size_t>(sequencer->count - 1),
                     .choose = [this, id, target](std::size_t chosen) {
                         return modulation_.set_step_count(target, id,
                                                           static_cast<int>(chosen) + 1);
                     }};
        for (int count = 1; count <= engine::StepSequencer::max_steps; ++count) {
            steps.choices.push_back(std::to_string(count));
        }
        return {std::move(steps)};
    }
    if (const engine::Follower* const follower = module.follower()) {
        Choice follows{.name = "Follows"};
        std::vector<std::optional<engine::TrackId>> tracks;
        if (target.track) {
            follows.choices.emplace_back("Own track");
            tracks.emplace_back(std::nullopt);
        }
        for (const TrackChoice& track : modulation_.follower_sources()) {
            follows.choices.push_back(track.name);
            tracks.emplace_back(track.id);
        }
        const auto place = std::ranges::find(tracks, follower->source);
        follows.value =
            place != tracks.end() ? static_cast<std::size_t>(place - tracks.begin()) : 0;
        follows.choose = [this, id, target, tracks](std::size_t chosen) {
            return modulation_.set_follower_source(target, id, tracks.at(chosen));
        };
        return {std::move(follows),
                {.name = "Tap Point",
                 .choices = {"Before effects", "After effects", "After volume and pan"},
                 .value = static_cast<std::size_t>(follower->tap),
                 .choose = [this, id, target](std::size_t chosen) {
                     return modulation_.set_follower_tap(
                         target, id, static_cast<engine::TapPoint>(chosen));
                 }}};
    }
    return {};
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
    view.rows = rows_of(*modules);
    for (const engine::Modulator& module : *modules) {
        const engine::ModulationSource first{module.id};
        Card& card = view.cards.emplace_back(Card{.id = module.id,
                                                  .name = module.name,
                                                  .tag = project.tag_of(first),
                                                  .kind = modulation_.kind_of(first),
                                                  .colour = module.colour,
                                                  .on = module.on});
        const auto add = [&](const engine::ModulationDestination& to, std::string_view name,
                             Signal signal, bool always,
                             std::optional<std::size_t> of = {}) {
            std::vector<std::string> tags = tags_at(to);
            const bool patched = !tags.empty();
            if (always || patched) {
                card.inputs.push_back({.to = to,
                                       .name = std::string(name),
                                       .signal = signal,
                                       .tags = std::move(tags),
                                       .setting = of});
            }
            return patched;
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
        const std::size_t own = own_settings(module.kind, settings.size());
        for (std::size_t n = 0; n < settings.size(); ++n) {
            const engine::EffectSetting& setting = settings[n];
            const engine::ModulatorSettingDestination to{.modulator = module.id, .setting = n};
            const bool patched =
                add(to, setting.name, setting.gate ? Signal::gate : Signal::cv, setting.volts,
                    setting.volts ? std::nullopt : std::optional(n));
            if (setting.volts || (!patched && (n >= own || !in_use(module, n)))) {
                continue;
            }
            Setting& shown = card.settings.emplace_back(Setting{
                .index = n,
                .shown = {.name = std::string(setting.name),
                          .type = setting.type,
                          .control = ChainModel::effect_setting_control(setting),
                          .choices = {},
                          .value = engine::modulator_setting(module, n),
                          .modulatable = setting.modulated,
                          .modulation = modulation_.modulation_of(to)}});
            for (const engine::EffectSettingChoice& choice : setting.choices) {
                shown.shown.choices.emplace_back(choice.name);
            }
            shown.shown.value = shown.shown.modulation.shown(shown.shown.value);
        }
        card.choices = choices_of(module);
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

    for (const engine::Modulator& module : *modules) {
        const bool attenuverter = std::holds_alternative<engine::Attenuverter>(module.kind);
        if (!attenuverter && !std::holds_alternative<engine::Vca>(module.kind)) {
            continue;
        }
        Card& card = *std::ranges::find(view.cards, module.id, &Card::id);
        // Both have an input, a level and a way for each channel, in this order.
        constexpr std::size_t each = engine::Vca::Channel::count;
        static_assert(std::size_t{engine::Attenuverter::Channel::count} == each);
        const std::size_t first = attenuverter ? std::size_t{engine::Attenuverter::channel} : 0;
        for (std::size_t n = 0; n + 1 < card.outputs.size(); ++n) {
            const std::size_t at = first + n * each;
            const auto jack = std::ranges::find(
                card.inputs,
                To{engine::ModulationDestination{engine::ModulatorSettingDestination{
                    .modulator = module.id, .setting = at}}},
                &Input::to);
            const engine::ModulationSource own = engine::ModuleOutput{module.id, n + 1};
            card.channels.push_back(
                {.input = static_cast<std::size_t>(jack - card.inputs.begin()),
                 .level = at + engine::Vca::Channel::opened,
                 .way = at + engine::Vca::Channel::curve,
                 .output = n + 1,
                 .in_mix = std::ranges::none_of(project.amounts(),
                                                [&own](const engine::ModulationAmount& amount) {
                                                    return amount.source == own;
                                                })});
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
                              const std::optional<Place>& place)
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
                arrange(project, target, *added, *place);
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
                                    engine::ModulatorId card, const Place& place)
{
    const std::vector<engine::Modulator>* const modules =
        target.project == session_.generation() ? modulators_of(session_.project(), target)
                                                : nullptr;
    if (modules == nullptr || std::ranges::count(*modules, card, &engine::Modulator::id) == 0) {
        return "That is no longer there.";
    }
    if (with(rows_of(*modules), card, place) == rows_of(*modules)) {
        return {}; // it is there
    }
    return session_.editor().edit(
        "Move Module", [&] { arrange(session_.project(), target, card, place); });
}

} // namespace evenflow::app
