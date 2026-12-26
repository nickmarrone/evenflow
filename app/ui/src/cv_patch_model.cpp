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

std::string volts_text(double volts);
std::string range_text(const engine::CvRange& range)
{
    return range.low == -range.high
               ? "\u00b1" + volts_text(range.high) + " V"
               : volts_text(range.low) + "\u2013" + volts_text(range.high) + " V";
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
    if (const auto* const curve = std::get_if<engine::Segments>(&module.kind)) {
        using S = engine::Segments;
        using Part = S::Segment;
        if (setting < S::segment) { // the others are drawn, or buttons in the head
            return setting == S::order && curve->by_steps;
        }
        const Part& segment = curve->segments.at((setting - S::segment) / Part::count);
        const bool waits = segment.kind == engine::SegmentKind::wait;
        switch ((setting - S::segment) % Part::count) {
        case Part::time: return !waits && !segment.synced;
        case Part::sync: return !waits;
        case Part::note: return !waits && segment.synced;
        case Part::bends: return segment.kind == engine::SegmentKind::ramp;
        case Part::glides: return segment.kind != engine::SegmentKind::ramp;
        case Part::off: return waits;
        default: return true;
        }
    }
    if (const auto* const frames = std::get_if<engine::Keyframes>(&module.kind)) {
        using S = engine::Keyframes;
        return setting < S::channel || (setting - S::channel) % S::Channel::count != S::Channel::curve
               || frames->channels.at((setting - S::channel) / S::Channel::count).move
                      == engine::KeyframeMove::bend;
    }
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

// Whether the card has room for it: of a Quantizer the keys are its notes, and of Segments it
// has the settings of the picked one.
bool on_card(const engine::ModulatorKind& kind, std::size_t setting, std::size_t picked)
{
    if (std::holds_alternative<engine::Quantizer>(kind)) {
        return setting < engine::Quantizer::notes;
    }
    if (std::holds_alternative<engine::Segments>(kind)) {
        using S = engine::Segments;
        return setting < S::segment || (setting - S::segment) / S::Segment::count == picked;
    }
    return true;
}
// A level of a segment takes volts, but is a setting of a part and no input of the module.
bool is_input(const engine::ModulatorKind& kind, const engine::EffectSetting& setting,
              std::size_t place)
{
    return setting.volts
           && !(std::holds_alternative<engine::Segments>(kind)
                && place >= engine::Segments::segment);
}

std::string title_of(const engine::Modulator& module)
{
    const std::string own = module.name;
    const bool plain = engine::is_named_by_tag(module)
                       || own.starts_with(engine::modulator_stem(module.kind, true));
    return plain ? std::string(engine::modulator_kind_name(module.kind)) : own;
}

bool is_at(const CvPatchModel::Output& jack, const CvPatchModel::From& from)
{
    return jack.from == from || std::ranges::count(jack.also, from) > 0;
}
bool is_at(const CvPatchModel::Input& jack, const CvPatchModel::To& to)
{
    return jack.to == to || std::ranges::count(jack.also, to) > 0;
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

void CvPatchModel::add_what_is_always_there(View& view,
                                            const ModulationModel::Target& target) const
{
    const engine::Project& project = session_.project();
    const auto& tracks = project.tracks();
    const auto found = target.track ? std::ranges::find(tracks, *target.track, &engine::Track::id)
                                    : tracks.end();
    if (found != tracks.end()) {
        const engine::Track& track = *found;
        const engine::NotesSource notes{track.id};
        if (project.sends_notes(notes)) {
            Output jack{.from = notes,
                        .name = "Notes",
                        .signal = Signal::notes,
                        .group = track.name};
            using engine::NoteValue;
            for (const NoteValue value :
                 {NoteValue::pitch, NoteValue::gate, NoteValue::velocity, NoteValue::random}) {
                jack.also.emplace_back(engine::ModulationSource{
                    engine::NoteValueSource{.track = track.id, .value = value}});
            }
            view.comes_in.push_back(std::move(jack));
        }
        const engine::ModulationSource launches = engine::LaunchSource{track.id};
        if (project.has(launches)) {
            view.comes_in.push_back({.from = launches,
                                     .name = "Launches",
                                     .signal = Signal::gate,
                                     .group = track.name});
        }
        const auto take_notes = [&](const engine::NotesInput& input, const std::string& group,
                                    bool rounds) {
            if (!project.takes_notes(input)) {
                return;
            }
            view.driven.push_back({.to = input,
                                   .name = "Notes in",
                                   .signal = Signal::notes,
                                   .group = group,
                                   .rounds = rounds});
            // And the voltages that notes are made of (TOOL-51).
            using engine::NotesJack;
            for (const auto& [which, name, signal] :
                 {std::tuple{NotesJack::pitch, "Pitch in", Signal::cv},
                  std::tuple{NotesJack::gate, "Gate in", Signal::gate},
                  std::tuple{NotesJack::velocity, "Velocity in", Signal::cv}}) {
                view.driven.push_back(
                    {.to = engine::ModulationDestination{
                         engine::NotesJackDestination{.to = input, .jack = which}},
                     .name = name,
                     .signal = signal,
                     .group = group,
                     .rounds = which == NotesJack::pitch && rounds});
            }
        };
        // Hardware plays semitones; a plugin is told how far off one a note is.
        take_notes(engine::NotesInput{track.id}, track.name,
                   track.midi_output && !track.midi_output->track);
        view.driven.push_back(
            {.to = engine::ModulationDestination{engine::TrackVolumeDestination{track.id}},
             .name = "Volume",
             .group = track.name});
        engine::for_each_layer(track.devices, [&](const engine::StackDevice& stack,
                                                  const engine::Layer& layer) {
            if (stack.role == engine::StackRole::instrument) {
                take_notes(engine::NotesInput{layer.id}, layer.name, false);
            }
        });
    }
    view.comes_in.push_back({.from = engine::ModulationSource{engine::TransportSource{}},
                             .name = "Transport",
                             .signal = Signal::gate,
                             .group = "Project"});
    if (target.track) { // those of the Project can be patched into the track's own (TOOL-70)
        for (const engine::Modulator& module : project.modulators()) {
            const std::string tag = project.tag_of(engine::ModulationSource{module.id});
            for (std::size_t n = 0; n < engine::output_count(module.kind); ++n) {
                const std::string output = engine::module_output_name(module.kind, n);
                const engine::ModulationSource from = engine::ModuleOutput{module.id, n};
                Output jack{.from = from,
                            .name = tag + " " + title_of(module)
                                    + (output.empty() ? "" : " " + output),
                            .signal = app::signal_of(project, from),
                            .group = std::holds_alternative<engine::HardwareCvIn>(module.kind)
                                         ? "Hardware CV in"
                                         : "Project"};
                if (n == 0 && std::holds_alternative<engine::Quantizer>(module.kind)) {
                    jack.also.push_back(engine::NotesSource{module.id});
                    jack.signal = Signal::notes;
                }
                view.comes_in.push_back(std::move(jack));
            }
        }
    }
    // The Devices that put a voltage out, this track's or, for the Project, everyone's.
    for (const engine::Track& track : tracks) {
        if (target.track && track.id != *target.track) {
            continue;
        }
        for (const engine::Device& device : track.devices) {
            if (const auto* const level = std::get_if<engine::CvLevelDevice>(&device)) {
                view.driven.push_back(
                    {.to = engine::ModulationDestination{engine::CvLevelDestination{level->id}},
                     .name = level->output.value_or("CV level"),
                     .group = "Hardware CV out"});
            }
        }
    }
    // Each group together.
    const auto by_group = [](auto& jacks) {
        std::vector<std::string> order;
        for (const auto& jack : jacks) {
            if (std::ranges::count(order, jack.group) == 0) {
                order.push_back(jack.group);
            }
        }
        std::ranges::stable_sort(jacks, {}, [&order](const auto& jack) {
            return std::ranges::find(order, jack.group) - order.begin();
        });
    };
    by_group(view.comes_in);
    by_group(view.driven);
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
                                                  .title = title_of(module),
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
        const bool one_input = std::holds_alternative<engine::Quantizer>(module.kind);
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
        const std::size_t part = picked(module.id);
        for (std::size_t n = 0; n < settings.size(); ++n) {
            const engine::EffectSetting& setting = settings[n];
            const engine::ModulatorSettingDestination to{.modulator = module.id, .setting = n};
            const bool input = is_input(module.kind, setting, n);
            const bool patched = add(to, setting.name, setting.gate ? Signal::gate : Signal::cv,
                                     input, input ? std::nullopt : std::optional(n));
            if (input
                || (!patched && (!on_card(module.kind, n, part) || !in_use(module, n)))) {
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
        if (one_input) { // for notes and CV both
            Input notes = std::move(card.inputs.front());
            card.inputs.erase(card.inputs.begin());
            Input& input = card.inputs.front();
            input.also.push_back(notes.to);
            input.tags.insert(input.tags.end(), notes.tags.begin(), notes.tags.end());
        }
        card.choices = choices_of(module);
        for (std::size_t n = 0; n < engine::output_count(module.kind); ++n) {
            const engine::ModulationSource source = engine::ModuleOutput{module.id, n};
            const engine::CvRange range = module.range(n);
            card.outputs.push_back(
                {.from = source,
                 .name = engine::module_output_name(module.kind, n),
                 .signal = app::signal_of(project, source),
                 .range = range_text(range),
                 .chosen = is_pitch(module.kind, n) ? std::nullopt
                           : std::optional(n < module.outputs.size()
                                               ? module.outputs[n].range
                                               : engine::OutputRange::usual)});
        }
        if (one_input) {
            card.outputs.front().also.push_back(engine::NotesSource{module.id});
            card.outputs.front().signal = Signal::notes;
        } else if (engine::sends_notes(module.kind)) {
            card.outputs.push_back({.from = engine::NotesSource{module.id},
                                    .name = "Notes",
                                    .signal = Signal::notes});
        }
    }

    for (const engine::Modulator& module : *modules) {
        const bool attenuverter = std::holds_alternative<engine::Attenuverter>(module.kind);
        const auto* const frames = std::get_if<engine::Keyframes>(&module.kind);
        if (!attenuverter && frames == nullptr && !std::holds_alternative<engine::Vca>(module.kind)) {
            continue;
        }
        Card& card = *std::ranges::find(view.cards, module.id, &Card::id);
        if (frames != nullptr) { // the mix goes first here too, and the gate stays last
            const auto mix = card.outputs.begin()
                             + static_cast<std::ptrdiff_t>(frames->channels.size());
            std::rotate(card.outputs.begin(), mix, mix + 1);
        }
        // All have an input, a level and a way for each channel, in this order.
        static_assert(std::size_t{engine::Attenuverter::Channel::count}
                      == std::size_t{engine::Vca::Channel::count});
        const std::size_t each = frames != nullptr ? std::size_t{engine::Keyframes::Channel::count}
                                                   : std::size_t{engine::Vca::Channel::count};
        const std::size_t first = attenuverter ? std::size_t{engine::Attenuverter::channel}
                                  : frames != nullptr ? std::size_t{engine::Keyframes::channel}
                                                      : 0;
        const std::size_t count =
            frames != nullptr ? frames->channels.size() : card.outputs.size() - 1;
        for (std::size_t n = 0; n < count; ++n) {
            const std::size_t at = first + n * each;
            const auto jack = std::ranges::find(
                card.inputs,
                To{engine::ModulationDestination{engine::ModulatorSettingDestination{
                    .modulator = module.id, .setting = at}}},
                &Input::to);
            const engine::ModulationSource own = card.outputs[n + 1].from.index() == 0
                                                     ? std::get<0>(card.outputs[n + 1].from)
                                                     : engine::ModuleOutput{module.id, n + 1};
            card.channels.push_back(
                {.input = static_cast<std::size_t>(jack - card.inputs.begin()),
                 .level = at + engine::Vca::Channel::opened,
                 .way = at + engine::Vca::Channel::curve,
                 .output = n + 1,
                 // All channels of Keyframes are in their mix (TOOL-21).
                 .in_mix = frames != nullptr || std::ranges::none_of(project.amounts(),
                                                [&own](const engine::ModulationAmount& amount) {
                                                    return amount.source == own;
                                                })});
        }
    }

    add_what_is_always_there(view, target);
    const auto outside = [](auto& all, auto jack) {
        all.push_back(std::move(jack));
        return End{.jack = all.size() - 1};
    };
    const auto place_of = [](const auto& jacks, const auto& what) -> std::optional<std::size_t> {
        const auto found = std::ranges::find_if(
            jacks, [&what](const auto& jack) { return is_at(jack, what); });
        return found != jacks.end()
                   ? std::optional(static_cast<std::size_t>(found - jacks.begin()))
                   : std::nullopt;
    };
    // At a card, if it is one of these.
    const auto at_card = [&view, &place_of](auto jacks, const auto& what) -> std::optional<End> {
        for (const Card& card : view.cards) {
            if (const auto place = place_of(card.*jacks, what)) {
                return End{.card = card.id, .jack = *place};
            }
        }
        return std::nullopt;
    };
    const auto join = [&](CableId id, const From& from, const To& to, Signal signal,
                          auto&& from_name, auto&& to_name) {
        std::optional<End> begins = at_card(&Card::outputs, from);
        std::optional<End> ends = at_card(&Card::inputs, to);
        if (!begins && !ends) {
            return;
        }
        if (!begins) {
            const auto place = place_of(view.comes_in, from);
            begins = place ? End{.jack = *place}
                           : outside(view.comes_in, Output{.from = from,
                                                           .name = from_name(),
                                                           .signal = signal,
                                                           .group = "From elsewhere"});
        }
        if (!ends) {
            const auto place = place_of(view.driven, to);
            ends = place ? End{.jack = *place}
                         : outside(view.driven, Input{.to = to,
                                                      .name = to_name(),
                                                      .signal = signal,
                                                      .group = "Goes to"});
        }
        if (!ends->card) {
            view.driven[ends->jack].tags.push_back(
                begins->card ? view.card(*begins->card)->tag : std::string());
        }
        view.cables.push_back({.id = id, .from = *begins, .to = *ends, .signal = signal});
    };
    for (const engine::ModulationAmount& amount : project.amounts()) {
        join(amount.id, amount.source, amount.destination, app::signal_of(project, amount.source),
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

std::pair<CvPatchModel::From, CvPatchModel::To> CvPatchModel::joined(const Output& output,
                                                                     const Input& input,
                                                                     Carries carries)
{
    std::vector<From> outs{output.from};
    outs.insert(outs.end(), output.also.begin(), output.also.end());
    std::vector<To> ins{input.to};
    ins.insert(ins.end(), input.also.begin(), input.also.end());
    const auto notes_out = std::ranges::find_if(
        outs, [](const From& from) { return std::holds_alternative<engine::NotesSource>(from); });
    const auto notes_in = std::ranges::find_if(
        ins, [](const To& to) { return std::holds_alternative<engine::NotesInput>(to); });
    if (carries != Carries::cv && notes_out != outs.end() && notes_in != ins.end()) {
        return {*notes_out, *notes_in};
    }
    const auto volts_in = std::ranges::find_if(ins, [](const To& to) {
        return std::holds_alternative<engine::ModulationDestination>(to);
    });
    if (volts_in == ins.end()) {
        return {output.from, input.to};
    }
    // Of the notes of a track, what the input asks for.
    const engine::NoteValue wanted = input.signal == Signal::gate ? engine::NoteValue::gate
                                     : input.name.ends_with("Velocity")
                                         ? engine::NoteValue::velocity
                                         : engine::NoteValue::pitch;
    std::optional<From> volts;
    for (const From& from : outs) {
        if (const auto* const source = std::get_if<engine::ModulationSource>(&from)) {
            const auto* const note = std::get_if<engine::NoteValueSource>(source);
            if (!volts || (note != nullptr && note->value == wanted)) {
                volts = from;
            }
        }
    }
    return {volts.value_or(output.from), *volts_in};
}

std::string CvPatchModel::move(const CableId& cable, const Output& output, const Input& input)
{
    const auto [from, to] = joined(output, input);
    if (const auto* const amount = std::get_if<engine::AmountId>(&cable)) {
        const auto* const destination = std::get_if<engine::ModulationDestination>(&to);
        const auto* const source = std::get_if<engine::ModulationSource>(&from);
        const auto now = std::ranges::find(session_.project().amounts(), *amount,
                                           &engine::ModulationAmount::id);
        if (now != session_.project().amounts().end() && destination != nullptr
            && source != nullptr && now->source == *source) {
            return modulation_.move_amount(*amount, *destination);
        }
    }
    return replace("Move Cable", cable, from, to);
}

bool CvPatchModel::can_switch(const Output& output, const Input& input)
{
    return std::holds_alternative<engine::NotesSource>(joined(output, input).first)
           && std::holds_alternative<engine::ModulationDestination>(
               joined(output, input, Carries::cv).second)
           && std::holds_alternative<engine::ModulationSource>(
               joined(output, input, Carries::cv).first);
}

std::string CvPatchModel::switch_to(const CableId& cable, const Output& output,
                                    const Input& input, Carries carries)
{
    if (!can_switch(output, input)) {
        return "This cable can carry only one of the two.";
    }
    const auto [from, to] = joined(output, input, carries);
    return replace(carries == Carries::cv ? "Carry CV" : "Carry Notes", cable, from, to);
}

std::string CvPatchModel::replace(const std::string& name, const CableId& cable, const From& from,
                                  const To& to)
{
    if (std::string refused = refusal(from, to); !refused.empty()) {
        return refused;
    }
    return session_.editor().edit(name, [&] {
        engine::Project& project = session_.project();
        if (const auto* const amount = std::get_if<engine::AmountId>(&cable)) {
            project.remove_amount(*amount);
        } else {
            project.remove_notes_cable(std::get<engine::NotesCableId>(cable));
        }
        if (const auto* const notes = std::get_if<engine::NotesSource>(&from)) {
            (void)project.add_notes_cable(*notes, std::get<engine::NotesInput>(to));
        } else {
            const auto& destination = std::get<engine::ModulationDestination>(to);
            (void)project.add_offset(std::get<engine::ModulationSource>(from), destination,
                                     modulation_.first_strength(destination));
        }
    });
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
        return "That takes notes. Voltages go to Pitch, Gate and Velocity beside it.";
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

bool CvPatchModel::is_pitch(const engine::ModulatorKind& kind, std::size_t output)
{
    return (std::holds_alternative<engine::Quantizer>(kind) && output == engine::Quantizer::pitch)
           || (std::holds_alternative<engine::NotesToCv>(kind)
               && output == engine::NotesToCv::pitch);
}

std::vector<std::pair<engine::OutputRange, std::string>> CvPatchModel::ranges()
{
    std::vector<std::pair<engine::OutputRange, std::string>> all;
    for (const auto& word : engine::output_range_words) {
        all.emplace_back(word.value, word.value == engine::OutputRange::usual
                                         ? "Usual"
                                         : range_text(engine::range_for(word.value, {})));
    }
    return all;
}

CvPatchModel::Signal CvPatchModel::signal_of(const engine::ModulationSource& source) const
{
    return app::signal_of(session_.project(), source);
}

std::size_t CvPatchModel::picked(engine::ModulatorId module) const
{
    const auto found = picked_.find(module);
    const engine::Modulator* const now = modulation_.modulator(module);
    const auto* const curve =
        now != nullptr ? std::get_if<engine::Segments>(&now->kind) : nullptr;
    return found == picked_.end() || curve == nullptr
               ? 0
               : std::min(found->second, curve->segments.size() - 1);
}

namespace {
// Tells `what` the parts of a module that it can have more or fewer of, and the most of them.
template <class Kind, class What>
auto with_parts(Kind& kind, What&& what)
{
    using Result = std::invoke_result_t<What, std::vector<int>&, std::size_t>;
    return std::visit(
        [&]<class Module>(Module& module) -> Result {
            using Of = std::remove_const_t<Module>;
            if constexpr (std::is_same_v<Of, engine::GateSequencer>) {
                return what(module.rows, Of::max_rows);
            } else if constexpr (std::is_same_v<Of, engine::Keyframes>
                                 || std::is_same_v<Of, engine::Attenuverter>
                                 || std::is_same_v<Of, engine::Vca>) {
                return what(module.channels, Of::max_channels);
            } else {
                return Result{};
            }
        },
        kind);
}
} // namespace

bool CvPatchModel::can_add_part(const engine::ModulatorKind& kind)
{
    return with_parts(kind, [](const auto& parts, std::size_t most) { return parts.size() < most; });
}

bool CvPatchModel::can_remove_part(const engine::ModulatorKind& kind)
{
    return with_parts(kind, [](const auto& parts, std::size_t) { return parts.size() > 1; });
}

const char* CvPatchModel::part_name(const engine::ModulatorKind& kind)
{
    return std::holds_alternative<engine::GateSequencer>(kind)          ? "Row"
           : with_parts(kind, [](const auto&, std::size_t) { return true; }) ? "Channel"
                                                                             : "";
}

std::string CvPatchModel::add_part(engine::ModulatorId module)
{
    const engine::Modulator* const now = modulation_.modulator(module);
    return modulation_.change_module(
        module, std::string("Add ") + (now != nullptr ? part_name(now->kind) : ""),
        [](engine::ModulatorKind& kind) -> std::string {
            if (!can_add_part(kind)) {
                return "There is no room for another.";
            }
            with_parts(kind, [](auto& parts, std::size_t) {
                parts.emplace_back();
                return true;
            });
            return {};
        });
}

std::string CvPatchModel::remove_part(engine::ModulatorId module)
{
    const engine::Modulator* const now = modulation_.modulator(module);
    return modulation_.change_module(
        module, std::string("Remove ") + (now != nullptr ? part_name(now->kind) : ""),
        [](engine::ModulatorKind& kind) -> std::string {
            if (!can_remove_part(kind)) {
                return "The last one stays.";
            }
            with_parts(kind, [](auto& parts, std::size_t) {
                parts.pop_back();
                return true;
            });
            return {};
        });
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
            if (std::holds_alternative<engine::Segments>(kind)) {
                // A new curve is from 0 to 10 V, and moves a control over all of its way (TOOL-43).
                engine::Modulator module = project.modulator(*added);
                module.outputs.resize(engine::Segments::curve + 1);
                module.outputs[engine::Segments::curve].range = engine::OutputRange::up_10;
                project.set_modulator(module);
            }
            (void)modulation_.with_default(*added);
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
