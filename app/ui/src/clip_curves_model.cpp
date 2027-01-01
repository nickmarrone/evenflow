// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/clip_curves_model.hpp>

#include <evenflow/app/clip_region.hpp>
#include <evenflow/app/control_model.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::app {

using engine::AutomationPoints;
using engine::ClipAutomation;
using engine::ClipCurve;
using engine::ModulationDestination;
using engine::ModulatorId;
using engine::Tick;

namespace {

constexpr Tick quarter = engine::ticks_per_quarter_note;

// How much of its range a pitch bend at that step has, from -1 to 1, and back.
double bend_part(double step)
{
    return step < 0.0 ? step / 8192.0 : step / 8191.0;
}
double bend_step(double part)
{
    return std::round(part < 0.0 ? part * 8192.0 : part * 8191.0);
}
const char* const clip_gone = "That clip is no longer in the Project.";

ControlModel percent()
{
    return ControlModel({.min = -100.0, .max = 100.0, .default_value = 0.0, .unit = "%",
                         .decimals = 1});
}

// Calls `with` with the clip's Clip Automation and its curves.
template <class With>
void with_curves(const engine::ClipPlace& place, const With& with)
{
    if (place.midi != nullptr) {
        with(place.midi->automation, place.midi->curves);
    } else {
        with(place.audio->automation, place.audio->curves);
    }
}

struct Named {
    std::uint8_t number = 0;
    const char* name = "";
};
// Those that keyboards have, before all the others.
constexpr Named known[] = {{1, "Modulation wheel"}, {2, "Breath"}, {4, "Foot pedal"},
                           {7, "Volume"},           {10, "Pan"},   {11, "Expression"},
                           {64, "Sustain pedal"}};

std::string name_of(const engine::MidiController& controller)
{
    using Kind = engine::MidiController::Kind;
    if (controller.kind == Kind::pitch_bend) {
        return "Pitch bend";
    }
    if (controller.kind == Kind::channel_pressure) {
        return "Pressure";
    }
    const std::string number = "CC " + std::to_string(controller.number);
    const auto* const found = std::ranges::find(known, controller.number, &Named::number);
    return found != std::ranges::end(known) ? number + ": " + found->name : number;
}

// Each, in the order they are offered.
std::vector<engine::MidiController> all_controllers()
{
    using Kind = engine::MidiController::Kind;
    std::vector<engine::MidiController> all{{.kind = Kind::pitch_bend},
                                            {.kind = Kind::channel_pressure}};
    for (const Named& each : known) {
        all.push_back({.kind = Kind::control_change, .number = each.number});
    }
    for (int number = 0; number <= engine::MidiController::max_number; ++number) {
        const engine::MidiController one{.kind = Kind::control_change,
                                         .number = static_cast<std::uint8_t>(number)};
        if (std::ranges::find(all, one) == all.end()) {
            all.push_back(one);
        }
    }
    return all;
}

ControlModel whole(const engine::DestinationRange& range)
{
    return ControlModel({.min = range.min, .max = range.max, .default_value = 0.0, .unit = "",
                         .decimals = 0});
}

ControlModel semitones(double range)
{
    return ControlModel({.min = -range, .max = range, .default_value = 0.0, .unit = "semitones",
                         .decimals = 2});
}

constexpr double most_bend = 96.0; // of a note, in semitones

std::string name_of(engine::NoteExpressionKind kind)
{
    switch (kind) {
    case engine::NoteExpressionKind::bend: return "Bend";
    case engine::NoteExpressionKind::pressure: return "Pressure";
    case engine::NoteExpressionKind::slide: break;
    }
    return "Slide";
}

ControlModel part_of_all()
{
    return ControlModel({.min = 0.0, .max = 100.0, .default_value = 0.0, .unit = "%",
                         .decimals = 1});
}

// Of a curve whose places are in seconds.
constexpr auto in_second = static_cast<std::uint32_t>(ClipAutomation::ticks_per_second);

} // namespace

ClipCurvesModel::ClipCurvesModel(ProjectSession& session, LanesModel& lanes)
    : session_(session), lanes_(lanes)
{
}

std::optional<engine::ClipPlace> ClipCurvesModel::selected() const
{
    const auto clip = session_.grid().selected_clip();
    return clip ? session_.project().find_clip(*clip) : std::nullopt;
}

ClipCurvesModel::Below ClipCurvesModel::below(const engine::MidiClip& clip) const
{
    if (below_ && chosen_in_ == session_.generation()) {
        return *below_;
    }
    return clip.automation.empty() && clip.curves.empty() ? Below::velocities : Below::curve;
}

std::optional<double> ClipCurvesModel::bend_range() const
{
    const auto place = selected();
    if (!place) {
        return std::nullopt;
    }
    const engine::PitchGateDevice* const device =
        session_.project().track(place->track).pitch_gate();
    return device != nullptr && device->bend_range > 0.0 ? std::optional(device->bend_range)
                                                         : std::nullopt;
}

ClipCurvesModel::View ClipCurvesModel::view() const
{
    return view_with(chosen_in_ == session_.generation() ? chosen_ : std::nullopt);
}

ClipCurvesModel::View ClipCurvesModel::view_of(ModulatorId source) const
{
    View view = view_with(Curve{source}, true);
    if (!view.chosen || !(view.items[*view.chosen].curve == Curve{source})) {
        return {};
    }
    return view;
}

ClipCurvesModel::View ClipCurvesModel::view_with(const std::optional<Curve>& wanted,
                                                 bool own_tab) const
{
    View view;
    const engine::Project& project = session_.project();
    const auto place = selected();
    if (!place) {
        return view;
    }
    view.shown = true;
    view.target = {session_.generation(), place->id()};
    view.on_timeline = place->timeline != nullptr;
    view.can_add_source = project.can_add_clip_modulation(place->track);
    const auto own_signature =
        place->basics().time_signature;
    view.signature = own_signature.value_or(project.time_signature());

    if (place->midi != nullptr) {
        view.below = own_tab ? Below::curve : below(*place->midi);
    }
    const auto lane_name = [&](const ModulationDestination& destination) {
        const auto lane = lanes_.view(destination);
        if (!lane) {
            return std::string("Not there now");
        }
        return lane->of.empty() ? lane->name : lane->of + ": " + lane->name;
    };
    if (view.below == Below::controller) {
        const std::vector<engine::ControllerCurve>& there = place->midi->controllers;
        for (const engine::MidiController& each : all_controllers()) {
            view.items.push_back(
                {each, {}, name_of(each),
                 std::ranges::find(there, each, &engine::ControllerCurve::controller)
                     != there.end()});
        }
        std::ranges::stable_partition(view.items, &Item::drawn);
        view.chosen = static_cast<std::size_t>(
            std::ranges::find(view.items, Curve{controller_}, &Item::curve) - view.items.begin());
    } else if (view.below == Below::curve || !view.below) {
        with_curves(*place, [&](const auto& automation, const auto& curves) {
            for (const ClipAutomation& each : automation) {
                view.items.push_back(
                    {each.curve.destination, {}, lane_name(each.curve.destination), true});
            }
            // One that was just chosen has no points yet.
            const auto* const parameter =
                wanted ? std::get_if<ModulationDestination>(&*wanted) : nullptr;
            if (parameter != nullptr && !view.on_timeline && project.has(*parameter)
                && project.track_of(*parameter) == place->track
                && std::ranges::find(view.items, *wanted, &Item::curve) == view.items.end()) {
                view.items.push_back({*parameter, {}, lane_name(*parameter), false});
            }
            for (const ModulatorId source : project.clip_modulation(place->track)) {
                view.items.push_back(
                    {source, project.tag_of(source), project.modulator(source).name,
                     std::ranges::find(curves, source, &ClipCurve::source) != curves.end()});
            }
        });
    }
    if (view.below == Below::note) {
        fill_notes(view, *place->midi);
    } else if (view.below == Below::controller) {
        // It has one, drawn or not.
    } else if (!none_ || (wanted && std::holds_alternative<ModulatorId>(*wanted))) {
        auto item = wanted ? std::ranges::find(view.items, *wanted, &Item::curve)
                           : view.items.end();
        if (item == view.items.end()) {
            item = std::ranges::find(view.items, true, &Item::drawn);
        }
        if (item != view.items.end()) {
            view.chosen = static_cast<std::size_t>(item - view.items.begin());
        }
    }

    // What it plays, one pass of it.
    const auto& audio = place->audio;
    view.seconds = audio != nullptr && !(audio->stretch && !audio->anchors.empty());
    if (place->midi != nullptr) {
        view.from = place->midi->start;
        view.to = place->midi->region_end();
        if (place->midi->loop) {
            view.from = std::min(view.from, place->midi->loop_begin());
            view.to = place->midi->loop_end();
        }
    } else if (!view.seconds) {
        view.from = audio->start_tick;
        view.to = audio->region_end_tick();
    } else if (audio->audio) {
        const double ticks = static_cast<double>(ClipAutomation::ticks_per_second)
                             / static_cast<double>(audio->audio->sample_rate());
        view.from = std::llround(static_cast<double>(audio->start) * ticks);
        view.to = std::llround(static_cast<double>(audio->region_end()) * ticks);
    }
    view.to = std::max(view.to, view.from + 1);

    if (!view.chosen) {
        return view;
    }
    const Curve& curve = view.items[*view.chosen].curve;
    if (std::holds_alternative<engine::NoteExpressionKind>(curve)) {
        return view;
    }
    if (const auto* const controller = std::get_if<engine::MidiController>(&curve)) {
        view.range = controller->range();
        const auto found = std::ranges::find(place->midi->controllers, *controller,
                                             &engine::ControllerCurve::controller);
        if (found != place->midi->controllers.end()) {
            view.points = found->points();
        }
        return view;
    }
    with_curves(*place, [&](const auto& automation, const auto& curves) {
        if (const auto* const source = std::get_if<ModulatorId>(&curve)) {
            view.range = ClipCurve::range;
            const auto found = std::ranges::find(curves, *source, &ClipCurve::source);
            if (found != curves.end()) {
                view.points = *found->points;
                view.length = found->length;
            }
            return;
        }
        const auto& destination = std::get<ModulationDestination>(curve);
        if (const auto lane = lanes_.view(destination)) {
            view.range = lane->range;
            view.level = lane->level;
        }
        const auto found = std::ranges::find_if(automation, [&](const ClipAutomation& each) {
            return each.curve.destination == destination;
        });
        if (found != automation.end()) {
            view.points = found->curve.points();
            view.length = found->length;
        }
    });
    return view;
}

void ClipCurvesModel::fill_notes(View& view, const engine::MidiClip& clip) const
{
    using Kind = engine::NoteExpressionKind;
    for (const engine::MidiNote& note : clip.notes) {
        NoteLine line{.curves = note.curves,
                      .kind = expression_,
                      .from = note.start,
                      .to = note.end(),
                      .selected = is_selected_ && is_selected_(note)};
        if (line.selected && !view.note) {
            view.note = std::move(line);
        } else if (!note.curves.points(expression_).empty()) {
            view.others.push_back(std::move(line));
        }
    }
    for (const Kind kind : {Kind::bend, Kind::pressure, Kind::slide}) {
        view.items.push_back(
            {kind, {}, name_of(kind), view.note && !view.note->curves.points(kind).empty()});
    }
    view.chosen = static_cast<std::size_t>(expression_);
    view.level = engine::neutral(expression_);
    if (view.note) {
        for (engine::AutomationPoint point : view.note->curves.points(expression_)) {
            if (point.tick <= view.note->to - view.note->from) { // what is past it waits there
                point.tick += view.note->from;
                view.points.push_back(point);
            }
        }
    }
    if (expression_ == Kind::bend) {
        double most = bends_shown_;
        const auto see = [&most](const NoteLine& line) {
            for (const engine::AutomationPoint& point : line.curves.points(Kind::bend)) {
                for (const int range : bend_ranges) {
                    if (range > most && std::abs(point.value) > most) {
                        most = range;
                    }
                }
            }
        };
        if (view.note) {
            see(*view.note);
        }
        std::ranges::for_each(view.others, see);
        view.range = {.min = -most, .max = most};
    }
}

std::string ClipCurvesModel::set_note_points(const engine::ClipPlace& place,
                                             engine::NoteExpressionKind kind,
                                             const AutomationPoints& points, const char* name)
{
    std::vector<engine::MidiNote> notes = place.midi->notes;
    const auto note = std::ranges::find_if(
        notes, [this](const engine::MidiNote& each) { return is_selected_ && is_selected_(each); });
    if (note == notes.end()) {
        return "Select a note to draw its curve.";
    }
    AutomationPoints made;
    for (engine::AutomationPoint point : points) {
        point.tick = std::clamp<Tick>(point.tick - note->start, 0, note->length);
        if (!made.empty() && made.back().tick == point.tick && point.tick == 0) {
            made.back() = point; // where the note starts
        } else if (made.empty() || made.back().tick < note->length) {
            made.push_back(point);
        }
    }
    // What was there past its end, for when it is longer again. With nothing before it, it
    // would count from the start.
    if (!made.empty()) {
        for (const engine::AutomationPoint& point : note->curves.points(kind)) {
            if (point.tick > note->length) {
                made.push_back(point);
            }
        }
    }
    note->curves = note->curves.with(kind, std::move(made));
    return session_.editor().edit(name, [&] {
        session_.project().set_midi_notes(place.midi->id, std::move(notes));
    });
}

void ClipCurvesModel::choose(std::optional<Curve> curve)
{
    if (chosen_in_ != session_.generation()) {
        chosen_.reset();
    }
    chosen_in_ = session_.generation();
    if (const auto* const controller =
            curve ? std::get_if<engine::MidiController>(&*curve) : nullptr) {
        controller_ = *controller;
        below_ = Below::controller;
        return;
    }
    if (const auto* const kind =
            curve ? std::get_if<engine::NoteExpressionKind>(&*curve) : nullptr) {
        expression_ = *kind;
        below_ = Below::note;
        return;
    }
    below_ = curve ? Below::curve : Below::velocities;
    none_ = !curve;
    chosen_ = std::move(curve);
}

void ClipCurvesModel::choose_below(Below below)
{
    if (chosen_in_ != session_.generation()) {
        chosen_.reset();
        chosen_in_ = session_.generation();
    }
    below_ = below;
    none_ = none_ && below != Below::curve;
    const auto place = selected();
    if (below == Below::controller && place && place->midi != nullptr) {
        // One that the clip has, if there is one.
        const std::vector<engine::ControllerCurve>& there = place->midi->controllers;
        if (!there.empty()
            && std::ranges::find(there, controller_, &engine::ControllerCurve::controller)
                   == there.end()) {
            controller_ = there.front().controller;
        }
    }
}

std::vector<LanesModel::Offer> ClipCurvesModel::offers() const
{
    const auto place = selected();
    if (!place || place->timeline != nullptr) {
        return {};
    }
    const View now = view();
    std::vector<LanesModel::Offer> offers = lanes_.offers(place->track);
    for (LanesModel::Offer& offer : offers) {
        const auto item = std::ranges::find(now.items, Curve{offer.destination}, &Item::curve);
        offer.automated = item != now.items.end() && item->drawn;
        offer.open = now.chosen && now.items[*now.chosen].curve == Curve{offer.destination};
    }
    std::ranges::stable_partition(offers, &LanesModel::Offer::automated);
    return offers;
}

std::string ClipCurvesModel::add_source()
{
    const auto place = selected();
    if (!place) {
        return clip_gone;
    }
    if (!session_.project().can_add_clip_modulation(place->track)) {
        return "A track has at most 8 Clip Modulation modules.";
    }
    std::optional<Curve> added;
    std::string refused = session_.editor().edit("Add Clip Modulation", [&] {
        added = session_.project().add_clip_modulation(place->track);
    });
    if (refused.empty() && added) {
        choose(added);
    }
    return refused;
}

std::string ClipCurvesModel::set_points(const Target& target, const Curve& curve,
                                        const AutomationPoints& points, const char* name)
{
    engine::Project& project = session_.project();
    const auto place =
        target.project == session_.generation() ? project.find_clip(target.clip) : std::nullopt;
    if (!place) {
        return clip_gone;
    }
    try {
        if (const auto* const kind = std::get_if<engine::NoteExpressionKind>(&curve)) {
            return place->midi != nullptr ? set_note_points(*place, *kind, points, name)
                                          : std::string(clip_gone);
        }
        return session_.editor().edit(name, [&] {
            if (const auto* const controller = std::get_if<engine::MidiController>(&curve)) {
                AutomationPoints whole_steps = points;
                for (engine::AutomationPoint& point : whole_steps) {
                    point.value = std::round(point.value);
                }
                project.set_controller_curve(target.clip, *controller, std::move(whole_steps));
            } else if (const auto* const source = std::get_if<ModulatorId>(&curve)) {
                const auto& all = project.clip_curves(target.clip);
                const auto old = std::ranges::find(all, *source, &ClipCurve::source);
                const auto length = old != all.end() ? old->length : std::nullopt;
                project.set_clip_curve(target.clip, *source, points, length);
            } else {
                const auto& destination = std::get<ModulationDestination>(curve);
                const auto& all = project.clip_automation(target.clip);
                const auto old = std::ranges::find_if(all, [&](const ClipAutomation& each) {
                    return each.curve.destination == destination;
                });
                const auto length = old != all.end() ? old->length : std::nullopt;
                project.set_clip_automation(target.clip, destination, points, length);
            }
        });
    } catch (const std::exception&) {
        return "That cannot be done to this clip's curve.";
    }
}

std::string ClipCurvesModel::set_length(const Target& target, const Curve& curve,
                                        std::optional<Tick> length)
{
    engine::Project& project = session_.project();
    if (target.project != session_.generation() || !project.find_clip(target.clip)) {
        return clip_gone;
    }
    try {
        return session_.editor().edit("Change Curve Length", [&] {
            if (const auto* const source = std::get_if<ModulatorId>(&curve)) {
                const auto& all = project.clip_curves(target.clip);
                const auto old = std::ranges::find(all, *source, &ClipCurve::source);
                if (old != all.end()) {
                    project.set_clip_curve(target.clip, *source, AutomationPoints(*old->points),
                                           length);
                }
                return;
            }
            if (std::holds_alternative<engine::MidiController>(curve)
                || std::holds_alternative<engine::NoteExpressionKind>(curve)) {
                return; // it has the clip's, or the note's
            }
            const auto& destination = std::get<ModulationDestination>(curve);
            const auto& all = project.clip_automation(target.clip);
            const auto old = std::ranges::find_if(all, [&](const ClipAutomation& each) {
                return each.curve.destination == destination;
            });
            if (old != all.end()) {
                project.set_clip_automation(target.clip, destination,
                                            AutomationPoints(old->curve.points()), length);
            }
        });
    } catch (const std::exception&) {
        return "That cannot be done to this clip's curve.";
    }
}

// ---- In words ------------------------------------------------------------------------------

std::vector<Tick> ClipCurvesModel::lengths(const View& view)
{
    std::vector<Tick> all;
    if (view.seconds) {
        constexpr Tick second = ClipAutomation::ticks_per_second;
        return {second / 8, second / 4, second / 2, second, 2 * second, 4 * second, 8 * second};
    }
    const Tick bar = view.signature.ticks_per_bar();
    for (const Tick sixteenths : {1, 2, 3, 4, 6, 8, 12}) {
        if (sixteenths * quarter / 4 < bar) {
            all.push_back(sixteenths * quarter / 4);
        }
    }
    for (const Tick bars : {1, 2, 3, 4, 8, 16}) {
        all.push_back(bars * bar);
    }
    return all;
}

std::string ClipCurvesModel::length_text(const View& view, std::optional<Tick> length)
{
    if (!length) {
        return "The clip's";
    }
    if (view.seconds) {
        return clip_region::format_seconds(*length, in_second);
    }
    const Tick bar = view.signature.ticks_per_bar();
    if (*length % bar == 0) {
        return *length == bar ? "1 bar" : std::to_string(*length / bar) + " bars";
    }
    for (const Tick of : {4, 8, 16}) {
        const Tick one = 4 * quarter / of;
        if (*length % one == 0) {
            return std::to_string(*length / one) + "/" + std::to_string(of);
        }
    }
    return clip_region::format_length(*length, view.signature);
}

std::string ClipCurvesModel::position_text(const View& view, Tick tick)
{
    return view.seconds ? clip_region::format_seconds(tick, in_second)
                        : clip_region::format_position(tick, view.signature);
}

std::optional<Tick> ClipCurvesModel::position_of(const View& view, const std::string& text)
{
    if (!view.seconds) {
        return clip_region::parse_position(text, view.signature);
    }
    return clip_region::parse_seconds(text, in_second);
}

std::string ClipCurvesModel::text(const Curve& curve, double value) const
{
    if (const auto* const destination = std::get_if<ModulationDestination>(&curve)) {
        return lanes_.text(*destination, value);
    }
    if (const auto* const controller = std::get_if<engine::MidiController>(&curve)) {
        const auto range = bend_range();
        if (controller->kind == engine::MidiController::Kind::pitch_bend && range) {
            return semitones(*range).display(bend_part(value) * *range);
        }
        return whole(controller->range()).display(std::round(value));
    }
    if (const auto* const kind = std::get_if<engine::NoteExpressionKind>(&curve)) {
        return *kind == engine::NoteExpressionKind::bend ? semitones(most_bend).display(value)
                                                         : part_of_all().display(100.0 * value);
    }
    return percent().display(100.0 * value);
}

std::optional<double> ClipCurvesModel::value(const Curve& curve, std::string_view text) const
{
    if (const auto* const destination = std::get_if<ModulationDestination>(&curve)) {
        return lanes_.value(*destination, text);
    }
    if (const auto* const controller = std::get_if<engine::MidiController>(&curve)) {
        const auto range = bend_range();
        if (controller->kind == engine::MidiController::Kind::pitch_bend && range) {
            ControlModel typed = semitones(*range);
            return typed.set_text(text) ? std::optional(bend_step(typed.value() / *range))
                                        : std::nullopt;
        }
        ControlModel typed = whole(controller->range());
        return typed.set_text(text) ? std::optional(typed.value()) : std::nullopt;
    }
    if (const auto* const kind = std::get_if<engine::NoteExpressionKind>(&curve)) {
        const bool bend = *kind == engine::NoteExpressionKind::bend;
        ControlModel typed = bend ? semitones(most_bend) : part_of_all();
        return typed.set_text(text) ? std::optional(typed.value() / (bend ? 1.0 : 100.0))
                                    : std::nullopt;
    }
    ControlModel typed = percent();
    return typed.set_text(text) ? std::optional(typed.value() / 100.0) : std::nullopt;
}

// ---- The waveform --------------------------------------------------------------------------

ClipCurvesModel::Waveform::Waveform(const engine::AudioClip& clip)
    : frames_(std::max(1.0, static_cast<double>(clip.audio->frames()))),
      ticks_per_frame_(static_cast<double>(ClipAutomation::ticks_per_second)
                       / static_cast<double>(clip.audio->sample_rate()))
{
    if (clip.stretch && !clip.anchors.empty()) {
        map_.emplace(clip.anchors, 1.0,
                     engine::frames_per_tick(clip.audio->sample_rate(), clip.source_tempo));
    }
}

double ClipCurvesModel::Waveform::position_of(double tick) const
{
    if (!map_) {
        return tick / ticks_per_frame_ / frames_;
    }
    std::size_t hint = 0;
    return map_->frame_at(tick, hint) / frames_;
}

double ClipCurvesModel::Waveform::tick_at(double position) const
{
    const double frame = position * frames_;
    return map_ ? map_->tick_at(frame) : frame * ticks_per_frame_;
}

std::optional<ClipCurvesModel::Waveform> ClipCurvesModel::waveform(const Target& target) const
{
    const auto place = target.project == session_.generation()
                           ? session_.project().find_clip(target.clip)
                           : std::nullopt;
    if (!place || place->audio == nullptr || !place->audio->audio) {
        return std::nullopt;
    }
    return Waveform(*place->audio);
}

} // namespace evenflow::app
