// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/lanes_model.hpp>

#include <evenflow/app/find.hpp>

#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <iterator>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>

namespace evenflow::app {

using engine::TrackId;

namespace {

const engine::Track* track_in(const engine::Project& project, TrackId id)
{
    if (id == engine::main_track) {
        return &project.main();
    }
    const auto at = std::ranges::find(project.tracks(), id, &engine::Track::id);
    return at != project.tracks().end() ? &*at : nullptr;
}

bool same_word(std::string_view a, std::string_view b)
{
    return std::ranges::equal(a, b, [](char one, char other) {
        return std::tolower(static_cast<unsigned char>(one))
               == std::tolower(static_cast<unsigned char>(other));
    });
}

// The numbers that make up a Destination: its ids, and which setting it is.
template <class To, class Each>
void each_number(To& to, const Each& each)
{
    if constexpr (requires { to.track; }) {
        each(to.track);
    }
    if constexpr (requires { to.to.index(); }) { // which kind of input takes notes, and its id
        std::size_t kind = to.to.index();
        each(kind);
        if constexpr (!std::is_const_v<To>) {
            if (kind == 1) {
                to.to = engine::LayerId{};
            } else if (kind == 2) {
                to.to = engine::ModulatorId{};
            }
        }
        std::visit(each, to.to);
    } else if constexpr (requires { to.to; }) {
        each(to.to);
    }
    if constexpr (requires { to.device; }) {
        each(to.device);
    }
    if constexpr (requires { to.amount; }) {
        each(to.amount);
    }
    if constexpr (requires { to.modulator; }) {
        each(to.modulator);
    }
    if constexpr (requires { to.layer; }) {
        each(to.layer);
    }
    if constexpr (requires { to.stack; }) {
        each(to.stack);
    }
    if constexpr (requires { to.macro; }) {
        each(to.macro);
    }
    if constexpr (requires { to.parameter; }) {
        each(to.parameter);
    }
    if constexpr (requires { to.setting; }) {
        each(to.setting);
    }
    if constexpr (requires { to.jack; }) {
        each(to.jack);
    }
}

// The kind of that key, as it is at first.
template <std::size_t N = 0>
std::optional<engine::ModulationDestination> of_kind(std::string_view key)
{
    if constexpr (N < std::variant_size_v<engine::ModulationDestination>) {
        const engine::ModulationDestination one{std::in_place_index<N>};
        return engine::destination_key(one) == key ? std::optional(one) : of_kind<N + 1>(key);
    } else {
        return std::nullopt;
    }
}

} // namespace

LanesModel::LanesModel(ProjectSession& session, engine::Engine& engine,
                       ModulationModel& modulation)
    : session_(session), engine_(engine), modulation_(modulation),
      generation_(session.generation())
{
}

// ---- Which are open ----------------------------------------------------------------------

void LanesModel::look_after()
{
    if (std::exchange(generation_, session_.generation()) != session_.generation()) {
        open_.clear();
        unfolded_.clear();
    }
    std::erase_if(open_, [this](const Open& each) {
        return !session_.project().has(each.destination);
    });
}

std::string LanesModel::text_of(const Destination& destination)
{
    std::string text(engine::destination_key(destination));
    std::visit(
        [&text](const auto& to) {
            each_number(to, [&text](const auto& number) {
                text += ' ' + std::to_string(static_cast<std::uint64_t>(number));
            });
        },
        destination);
    return text;
}

std::optional<LanesModel::Destination> LanesModel::destination_from(std::string_view text)
{
    const std::string_view whole = text;
    const auto word = [&text] {
        const std::size_t end = std::min(text.find(' '), text.size());
        const std::string_view first = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        return first;
    };
    auto destination = of_kind(word());
    if (!destination) {
        return std::nullopt;
    }
    bool good = true;
    std::visit(
        [&](auto& to) {
            each_number(to, [&]<class Number>(Number& number) {
                const std::string_view digits = word();
                std::uint64_t value = 0;
                const auto read =
                    std::from_chars(digits.data(), digits.data() + digits.size(), value);
                good = good && read.ec == std::errc() && read.ptr == digits.data() + digits.size();
                number = static_cast<Number>(value);
                good = good && static_cast<std::uint64_t>(number) == value;
            });
        },
        *destination);
    return good && text.empty() && text_of(*destination) == whole ? destination : std::nullopt;
}

std::vector<TimelineLook::Lane> LanesModel::remembered()
{
    look_after();
    std::vector<TimelineLook::Lane> lanes;
    for (const Open& each : open_) {
        lanes.push_back({text_of(each.destination), each.taller});
    }
    return lanes;
}

std::vector<std::uint64_t> LanesModel::remembered_unfolded()
{
    look_after();
    std::vector<std::uint64_t> tracks;
    for (const TrackId track : unfolded_) {
        if (has_row(track)) {
            tracks.push_back(static_cast<std::uint64_t>(track));
        }
    }
    return tracks;
}

void LanesModel::open_again(const std::vector<TimelineLook::Lane>& lanes,
                            const std::vector<std::uint64_t>& unfolded)
{
    open_.clear();
    unfolded_.clear();
    for (const TimelineLook::Lane& lane : lanes) {
        const auto destination = destination_from(lane.parameter);
        if (destination && session_.project().has(*destination)
            && engine::can_be_automated(*destination)
            && std::ranges::find(open_, *destination, &Open::destination) == open_.end()) {
            open_.push_back({*destination, std::max(lane.taller, 0)});
        }
    }
    for (const std::uint64_t track : unfolded) {
        unfolded_.push_back(static_cast<TrackId>(track));
    }
}

TrackId LanesModel::track_of(const Destination& destination) const
{
    return session_.project().track_of(destination).value_or(engine::main_track);
}

bool LanesModel::has_row(TrackId track) const
{
    const engine::Track* const it = track_in(session_.project(), track);
    return it != nullptr && track != engine::main_track
           && it->kind != engine::TrackKind::return_track;
}

bool LanesModel::unfolded(TrackId track) const
{
    return !has_row(track) || std::ranges::find(unfolded_, track) != unfolded_.end();
}

std::vector<LanesModel::Open> LanesModel::without_row()
{
    look_after();
    std::vector<Open> all;
    std::ranges::copy_if(open_, std::back_inserter(all), [&](const Open& each) {
        return !has_row(track_of(each.destination));
    });
    return all;
}

std::vector<LanesModel::Open> LanesModel::open(TrackId track)
{
    look_after();
    std::vector<Open> of_track;
    if (!unfolded(track)) {
        return of_track;
    }
    std::ranges::copy_if(open_, std::back_inserter(of_track), [&](const Open& each) {
        return track_of(each.destination) == track;
    });
    return of_track;
}

bool LanesModel::is_open(const Destination& destination)
{
    look_after();
    return unfolded(track_of(destination))
           && std::ranges::find(open_, destination, &Open::destination) != open_.end();
}

std::string LanesModel::show(const Destination& destination)
{
    if (!session_.project().has(destination)) {
        return "That parameter has gone.";
    }
    if (!engine::can_be_automated(destination)) {
        return "What takes only CV cannot be automated.";
    }
    look_after();
    if (std::ranges::find(open_, destination, &Open::destination) == open_.end()) {
        open_.push_back({destination});
    }
    if (const TrackId track = track_of(destination); !unfolded(track)) {
        unfolded_.push_back(track);
    }
    return {};
}

void LanesModel::close(const Destination& destination)
{
    std::erase_if(open_,
                  [&](const Open& each) { return each.destination == destination; });
}

void LanesModel::set_taller(const Destination& destination, int taller)
{
    const auto at = std::ranges::find(open_, destination, &Open::destination);
    if (at != open_.end()) {
        at->taller = std::max(taller, 0);
    }
}

void LanesModel::switch_track(TrackId track)
{
    if (!has_row(track)) {
        return;
    }
    if (unfolded(track)) {
        std::erase(unfolded_, track);
        return;
    }
    unfolded_.push_back(track);
    if (open(track).empty()) {
        for (const engine::AutomationLane& lane : session_.project().lanes()) {
            if (track_of(lane.destination) == track) {
                (void)show(lane.destination);
            }
        }
    }
}

void LanesModel::show_all_automated()
{
    for (const engine::AutomationLane& lane : session_.project().lanes()) {
        (void)show(lane.destination);
    }
}

std::size_t LanesModel::automated(TrackId track) const
{
    return static_cast<std::size_t>(std::ranges::count_if(
        session_.project().lanes(), [&](const engine::AutomationLane& lane) {
            return track_of(lane.destination) == track;
        }));
}

std::vector<LanesModel::Destination> LanesModel::all_of(TrackId id) const
{
    const engine::Project& project = session_.project();
    const engine::Track* const track = track_in(project, id);
    std::vector<Destination> all;
    if (track == nullptr) {
        return all;
    }
    const auto add = [&](const Destination& destination) {
        if (engine::can_be_automated(destination) && project.has(destination)) {
            all.push_back(destination);
        }
    };
    if (id == engine::main_track) {
        add(engine::MainVolumeDestination{});
        add(engine::CrossfaderDestination{});
        add(engine::GrooveAmountDestination{});
    } else {
        add(engine::TrackVolumeDestination{id});
        add(engine::TrackPanDestination{id});
        add(engine::TrackMuteDestination{id});
        for (const engine::Track& to : project.tracks()) {
            add(engine::SendLevelDestination{id, to.id});
        }
    }
    engine::for_each_device(track->devices, [&](const engine::Device& device) {
        std::visit(
            [&](const auto& each) {
                using Kind = std::decay_t<decltype(each)>;
                if constexpr (std::is_same_v<Kind, engine::EffectDevice>) {
                    const auto settings = engine::effect_type(each.effect).settings;
                    for (std::size_t n = 0; n < settings.size(); ++n) {
                        // What another character has rests (CLF-2): only a lane that it has
                        // already is still offered.
                        const engine::EffectSettingDestination setting{each.id, n};
                        const bool rests =
                            each.effect == engine::EffectKind::classic_filter
                            && !engine::classic_filter_has(
                                static_cast<std::size_t>(
                                    each.values[engine::ClassicFilterSetting::character]),
                                n);
                        if (!rests
                            || std::ranges::find(project.lanes(), Destination(setting),
                                                 &engine::AutomationLane::destination)
                                   != project.lanes().end()) {
                            add(setting);
                        }
                    }
                } else if constexpr (std::is_same_v<Kind, engine::PluginDevice>) {
                    for (const auto& parameter : engine_.plugins().parameters(each.id)) {
                        add(engine::PluginParameterDestination{each.id, parameter.id});
                    }
                } else if constexpr (std::is_same_v<Kind, engine::CvLevelDevice>) {
                    add(engine::CvLevelDestination{each.id});
                } else if constexpr (std::is_same_v<Kind, engine::StackDevice>) {
                    for (const engine::Macro& macro : each.macros) {
                        add(engine::MacroDestination{macro.id});
                    }
                    add(engine::LayerSelectorDestination{each.id});
                    for (const engine::Layer& layer : each.layers) {
                        for (const auto setting :
                             {engine::LayerSetting::volume, engine::LayerSetting::pan,
                              engine::LayerSetting::mute}) {
                            add(engine::LayerSettingDestination{layer.id, setting});
                        }
                    }
                }
            },
            device);
    });
    const auto add_settings = [&](const std::vector<engine::Modulator>& modulators) {
        for (const engine::Modulator& modulator : modulators) {
            const std::size_t count = engine::modulator_settings(modulator.kind).size();
            for (std::size_t n = 0; n < count; ++n) {
                add(engine::ModulatorSettingDestination{modulator.id, n});
            }
        }
    };
    engine::for_each_modulators(
        *track, [&](const std::vector<engine::Modulator>& modulators, const auto&) {
            add_settings(modulators);
        });
    if (id == engine::main_track) {
        add_settings(project.modulators());
    }
    for (const engine::ModulationAmount& amount : project.amounts()) {
        // A gate has no strength to speak of (TOOL-47).
        if (const engine::AmountDestination strength{amount.id};
            track_of(strength) == id && !project.is_gate(amount.destination)) {
            add(strength);
        }
    }
    return all;
}

LanesModel::Named LanesModel::named(const Destination& destination, std::string name) const
{
    const engine::Project& project = session_.project();
    const auto of_device = [&](engine::DeviceId id) {
        const engine::Track* const track = project.track_with(id);
        const engine::Device* const device = track != nullptr ? track->device(id) : nullptr;
        return device != nullptr ? device_name(*device) : std::string();
    };
    return std::visit(
        [&]<class To>(const To& to) -> Named {
            if constexpr (std::is_same_v<To, engine::TrackVolumeDestination>
                          || std::is_same_v<To, engine::MainVolumeDestination>) {
                return {"Volume", {}};
            } else if constexpr (std::is_same_v<To, engine::CrossfaderDestination>) {
                return {"Crossfader", {}};
            } else if constexpr (std::is_same_v<To, engine::GrooveAmountDestination>) {
                return {"Groove amount", {}};
            } else if constexpr (std::is_same_v<To, engine::TrackPanDestination>) {
                return {"Pan", {}};
            } else if constexpr (std::is_same_v<To, engine::TrackMuteDestination>) {
                return {"Mute", {}};
            } else if constexpr (std::is_same_v<To, engine::SendLevelDestination>) {
                const engine::Track* const track = track_in(project, to.to);
                return {"Send to " + (track != nullptr ? track->name : std::string("?")), {}};
            } else if constexpr (std::is_same_v<To, engine::LayerSelectorDestination>) {
                return {"Layer Selector", of_device(to.stack)};
            } else if constexpr (std::is_same_v<To, engine::CvLevelDestination>) {
                return {"Level", of_device(to.device)};
            } else if constexpr (std::is_same_v<To, engine::ModulatorSettingDestination>) {
                const engine::Modulator* const modulator = project.find_modulator(to.modulator);
                if (modulator != nullptr) {
                    const auto settings = engine::modulator_settings(modulator->kind);
                    return {std::string(settings[to.setting].name), modulator->name};
                }
                return {std::move(name), {}};
            } else if constexpr (requires { to.device; }) {
                return {std::move(name), of_device(to.device)};
            } else {
                return {std::move(name), {}};
            }
        },
        destination);
}

std::vector<LanesModel::Offer> LanesModel::offers(TrackId track)
{
    look_after();
    std::vector<Offer> offers;
    for (const Destination& destination : all_of(track)) {
        const auto control = modulation_.control(destination);
        if (!control) {
            continue; // its plugin is not loaded
        }
        Named name = named(destination, control->name);
        offers.push_back({.destination = destination,
                          .name = std::move(name.name),
                          .of = std::move(name.of),
                          .automated = session_.project().lane(destination) != nullptr,
                          .open = is_open(destination)});
    }
    std::ranges::stable_partition(offers, &Offer::automated);
    return offers;
}

// ---- What one shows ----------------------------------------------------------------------

bool LanesModel::rests(const Destination& destination) const
{
    const engine::Project& project = session_.project();
    const TrackId id = track_of(destination);
    const engine::Track* const track = track_in(project, id);
    if (id == engine::main_track || track == nullptr
        || (track->kind != engine::TrackKind::audio && track->kind != engine::TrackKind::midi)) {
        return false; // theirs always count
    }
    const auto at = session_.grid().track_position(id);
    return at && session_.grid().side(*at).with_grid;
}

std::optional<LanesModel::LaneView> LanesModel::view(const Destination& destination) const
{
    const engine::Project& project = session_.project();
    auto control = modulation_.control(destination);
    if (!control) {
        return std::nullopt;
    }
    Named name = named(destination, control->name);
    LaneView view{.name = std::move(name.name),
                  .of = std::move(name.of),
                  .value = {},
                  .range = control->range,
                  .level = control->own};
    view.now = control->modulation.base ? modulation_.own_value(destination, control->value)
                                        : control->own;
    view.value = text(destination, view.now);
    if (const engine::AutomationLane* const lane = project.lane(destination)) {
        view.points = lane->points();
        view.state = control->modulation.driven ? State::driven
                     : control->modulation.held ? State::held
                     : rests(destination)       ? State::rests
                                                : State::counts;
        if (view.state == State::driven && !control->modulation.sources.empty()) {
            view.by = control->modulation.sources.front().tag;
        }
    }
    view.modulation = std::move(control->modulation);
    return view;
}

std::string LanesModel::state_text(const LaneView& view)
{
    switch (view.state) {
    case State::empty: return "No automation yet";
    case State::counts: break;
    case State::rests: return "Rests";
    case State::held: return "Held";
    case State::driven: return view.by + " drives it";
    }
    return {};
}

std::vector<std::string>
LanesModel::value_names(const Destination& destination,
                        const ModulationModel::ControlView& control) const
{
    using Type = engine::EffectSetting::Type;
    std::vector<std::string> names;
    if (control.setting != nullptr) {
        for (const engine::EffectSettingChoice& choice : control.setting->choices) {
            names.emplace_back(choice.name);
        }
    }
    const auto* const layer = std::get_if<engine::LayerSettingDestination>(&destination);
    if (std::holds_alternative<engine::TrackMuteDestination>(destination)
        || (layer != nullptr && layer->setting == engine::LayerSetting::mute)
        || (control.setting != nullptr && control.setting->type == Type::flag)) {
        names = {"Off", "On"};
    }
    return names;
}

std::string LanesModel::text(const Destination& destination, double value) const
{
    const auto control = modulation_.control(destination);
    if (!control) {
        return "?";
    }
    if (const auto names = value_names(destination, *control); !names.empty()) {
        const auto at = static_cast<std::size_t>(std::max(std::lround(value), 0L));
        return names[std::min(at, names.size() - 1)];
    }
    return ControlModel(control->control).display(modulation_.control_value(destination, value));
}

std::optional<double> LanesModel::value(const Destination& destination,
                                        std::string_view text) const
{
    const auto control = modulation_.control(destination);
    if (!control) {
        return std::nullopt;
    }
    if (const auto names = value_names(destination, *control); !names.empty()) {
        const auto at = std::ranges::find_if(
            names, [text](const std::string& name) { return same_word(name, text); });
        return at != names.end() ? std::optional(static_cast<double>(at - names.begin()))
                                 : std::nullopt;
    }
    ControlModel typed(control->control);
    return typed.set_text(text)
               ? std::optional(modulation_.own_value(destination, typed.value()))
               : std::nullopt;
}

// ---- Edits -------------------------------------------------------------------------------

std::string LanesModel::set_points(const Destination& destination,
                                   const engine::AutomationPoints& points, const char* name)
{
    engine::Project& project = session_.project();
    if (!project.has(destination)) {
        return "That parameter has gone.";
    }
    if (const auto refused = engine::points_refusal(project, destination, points)) {
        return "Nothing changed: " + *refused + ".";
    }
    return session_.editor().edit(name, [&] { project.set_automation(destination, points); });
}

std::string LanesModel::remove(const Destination& destination)
{
    return session_.project().lane(destination) != nullptr
               ? set_points(destination, {}, "Delete Automation")
               : std::string();
}

} // namespace evenflow::app
