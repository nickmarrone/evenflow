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

ClipCurvesModel::View ClipCurvesModel::view() const
{
    return view_with(chosen_in_ == session_.generation() ? chosen_ : std::nullopt);
}

ClipCurvesModel::View ClipCurvesModel::view_of(ModulatorId source) const
{
    View view = view_with(Curve{source});
    if (!view.chosen || !(view.items[*view.chosen].curve == Curve{source})) {
        return {};
    }
    return view;
}

ClipCurvesModel::View ClipCurvesModel::view_with(const std::optional<Curve>& wanted) const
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
        place->midi != nullptr ? place->midi->time_signature : place->audio->time_signature;
    view.signature = own_signature.value_or(project.time_signature());

    const auto name_of = [&](const ModulationDestination& destination) {
        const auto lane = lanes_.view(destination);
        if (!lane) {
            return std::string("Not there now");
        }
        return lane->of.empty() ? lane->name : lane->of + ": " + lane->name;
    };
    with_curves(*place, [&](const auto& automation, const auto& curves) {
        for (const ClipAutomation& each : automation) {
            view.items.push_back(
                {each.curve.destination, {}, name_of(each.curve.destination), true});
        }
        // One that was just chosen has no points yet.
        const auto* const parameter =
            wanted ? std::get_if<ModulationDestination>(&*wanted) : nullptr;
        if (parameter != nullptr && !view.on_timeline && project.has(*parameter)
            && project.track_of(*parameter) == place->track
            && std::ranges::find(view.items, *wanted, &Item::curve) == view.items.end()) {
            view.items.push_back({*parameter, {}, name_of(*parameter), false});
        }
        for (const ModulatorId source : project.clip_modulation(place->track)) {
            view.items.push_back(
                {source, project.tag_of(source), project.modulator(source).name,
                 std::ranges::find(curves, source, &ClipCurve::source) != curves.end()});
        }
    });
    if (!none_ || (wanted && std::holds_alternative<ModulatorId>(*wanted))) {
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

void ClipCurvesModel::choose(std::optional<Curve> curve)
{
    none_ = !curve;
    chosen_ = std::move(curve);
    chosen_in_ = session_.generation();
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
        return "A track has at most 8 Clip Modulation Sources.";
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
        return session_.editor().edit(name, [&] {
            if (const auto* const source = std::get_if<ModulatorId>(&curve)) {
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
    return percent().display(100.0 * value);
}

std::optional<double> ClipCurvesModel::value(const Curve& curve, std::string_view text) const
{
    if (const auto* const destination = std::get_if<ModulationDestination>(&curve)) {
        return lanes_.value(*destination, text);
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
