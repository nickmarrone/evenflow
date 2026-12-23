// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/parameter_panel_model.hpp>

#include <evenflow/engine/plugin_parameters.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <sstream>
#include <utility>

namespace evenflow::app {

namespace {

std::string lower(std::string_view text)
{
    std::string result(text);
    std::ranges::transform(result, result.begin(),
                           [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    return result;
}

std::vector<std::string> words_of(const std::string& text)
{
    std::vector<std::string> words;
    std::istringstream in(lower(text));
    for (std::string word; in >> word;) {
        words.push_back(std::move(word));
    }
    return words;
}

// `value` as the panel shows it: within the parameter's range.
double within(const engine::PluginParameter& parameter, double value)
{
    const double low = std::min(parameter.min, parameter.max);
    const double high = std::max(parameter.min, parameter.max);
    return std::isfinite(value) ? std::clamp(value, low, high) : low;
}

} // namespace

ParameterSource parameters_of(engine::PluginHost& host)
{
    return ParameterSource{
        .list = [&host](engine::DeviceId device) { return host.parameters(device); },
        .set = [&host](engine::DeviceId device, std::uint32_t id, double value) {
            return host.set_parameter(device, id, value);
        },
        .value = [&host](engine::DeviceId device, std::uint32_t id) -> std::optional<double> {
            const auto found = host.parameter(device, id);
            return found ? std::optional(found->value) : std::nullopt;
        }};
}

ParameterPanelModel::ParameterPanelModel(ParameterSource source) : source_(std::move(source)) {}

void ParameterPanelModel::open(engine::DeviceId device, std::string title)
{
    open_ = true;
    device_ = device;
    title_ = std::move(title);
    search_.clear();
    show_all_ = chosen().empty();
    add_touched_ = false;
    load();
}

void ParameterPanelModel::close()
{
    open_ = false;
    title_.clear();
    search_.clear();
    parameters_.clear();
}

void ParameterPanelModel::refresh()
{
    if (open_) {
        load();
    }
}

void ParameterPanelModel::load()
{
    parameters_.clear();
    std::vector<engine::PluginParameter> published;
    try {
        if (source_.list) {
            published = source_.list(device_);
        }
    } catch (const std::exception&) {
        published.clear();
    }
    for (engine::PluginParameter& info : published) {
        if (info.hidden || info.read_only) {
            continue; // PLG-20
        }
        const double value = within(info, info.value);
        parameters_.push_back(Parameter{.info = std::move(info), .value = value});
    }
}

void ParameterPanelModel::set_search(std::string text)
{
    search_ = std::move(text);
}

ParameterPanelModel::Parameter* ParameterPanelModel::find(std::uint32_t id)
{
    const auto found = std::ranges::find(parameters_, id, [](const Parameter& p) { return p.info.id; });
    return found == parameters_.end() ? nullptr : &*found;
}

std::string ParameterPanelModel::set_value(std::uint32_t id, double value, Gesture gesture)
{
    Parameter* const found = open_ ? find(id) : nullptr;
    if (found == nullptr) {
        return "That parameter is not in the panel.";
    }
    if (!std::isfinite(value)) {
        return "That is not a value.";
    }
    const engine::PluginParameter& info = found->info;
    double clamped = within(info, value);
    if (info.stepped) {
        clamped = std::round(clamped);
    }
    if (source_.take_over && source_.take_over(device_, id, clamped)) {
        return {};
    }
    bool sent = false;
    try {
        sent = source_.edit  ? source_.edit(device_, id, clamped, gesture)
               : source_.set ? source_.set(device_, id, clamped)
                             : false;
    } catch (const std::exception&) {
        sent = false;
    }
    if (!sent) {
        return "The plugin is not running, so the value was not sent.";
    }
    found->value = clamped;
    return {};
}

std::string ParameterPanelModel::reset(std::uint32_t id)
{
    Parameter* const found = open_ ? find(id) : nullptr;
    if (found == nullptr) {
        return "That parameter is not in the panel.";
    }
    return set_value(id, found->info.default_value);
}

double ParameterPanelModel::value_of(const Parameter& parameter) const
{
    const std::optional<double> now =
        source_.value ? source_.value(device_, parameter.info.id) : std::nullopt;
    return now ? within(parameter.info, *now) : parameter.value;
}

ControlModulation ParameterPanelModel::modulation_of(std::uint32_t id) const
{
    return source_.modulation ? source_.modulation(device_, id) : ControlModulation{};
}

std::string ParameterPanelModel::map(std::uint32_t id)
{
    if (!open_ || find(id) == nullptr || !source_.map) {
        return "That parameter is not in the panel.";
    }
    return source_.map(device_, id);
}

std::vector<std::uint32_t> ParameterPanelModel::chosen() const
{
    return source_.panel ? source_.panel(device_) : std::vector<std::uint32_t>{};
}

std::string ParameterPanelModel::set_chosen(const std::vector<std::uint32_t>& ids)
{
    if (!source_.set_panel) {
        return "Nothing can be chosen here.";
    }
    try {
        return source_.set_panel(device_, ids);
    } catch (const std::exception& problem) {
        return problem.what();
    }
}

void ParameterPanelModel::set_show_all(bool all)
{
    show_all_ = all;
}

std::string ParameterPanelModel::choose(std::uint32_t id, bool chosen_now)
{
    if (!open_ || find(id) == nullptr) {
        return "That parameter is not in the panel.";
    }
    std::vector<std::uint32_t> ids = chosen();
    if ((std::ranges::find(ids, id) != ids.end()) == chosen_now) {
        return {};
    }
    if (ids.empty()) {
        show_all_ = true; // the list stays, to choose more from
    }
    if (chosen_now) {
        ids.push_back(id);
    } else {
        std::erase(ids, id);
    }
    return set_chosen(ids);
}

std::string ParameterPanelModel::move_chosen(std::uint32_t id, bool earlier)
{
    std::vector<std::uint32_t> ids = open_ ? chosen() : std::vector<std::uint32_t>{};
    const auto from = std::ranges::find(ids, id);
    if (from == ids.end()) {
        return "That parameter is not in the panel.";
    }
    // One the plugin does not have, or not any more, is not listed, so it is passed over.
    const auto step = earlier ? -1 : 1;
    for (auto to = from - ids.begin() + step; to >= 0 && to < std::ssize(ids); to += step) {
        if (find(ids[static_cast<std::size_t>(to)]) != nullptr) {
            std::iter_swap(from, ids.begin() + to);
            return set_chosen(ids);
        }
    }
    return {};
}

void ParameterPanelModel::set_add_touched(bool add)
{
    add_touched_ = add && open_ && source_.touched;
    touches_ = source_.touched ? source_.touched().count : 0;
}

std::string ParameterPanelModel::follow()
{
    if (!add_touched_ || !open_) {
        return {};
    }
    const ParameterSource::Touch last = source_.touched();
    if (last.count == std::exchange(touches_, last.count) || !last.parameter
        || last.parameter->device != device_ || find(last.parameter->parameter) == nullptr) {
        return {};
    }
    return choose(last.parameter->parameter, true);
}

ControlSpec ParameterPanelModel::control_of(const engine::PluginParameter& parameter)
{
    return {.min = std::min(parameter.min, parameter.max),
            .max = std::max(parameter.min, parameter.max),
            .default_value = parameter.default_value,
            .unit = {},
            .decimals = parameter.stepped ? 0 : 2};
}

ParameterPanelModel::View ParameterPanelModel::view() const
{
    View view;
    view.open = open_;
    if (!open_) {
        return view;
    }
    view.title = title_;
    view.search = search_;
    view.listed = parameters_.size();
    const std::vector<std::string> words = words_of(search_);
    const bool mapping = source_.map && source_.mapping && source_.mapping();
    const std::vector<std::uint32_t> ids = chosen();
    view.any_chosen = !ids.empty();
    view.shows_all = show_all_ || ids.empty();
    view.adds_touched = add_touched_;
    std::vector<const Parameter*> listed;
    if (!view.shows_all) {
        for (const std::uint32_t id : ids) {
            const auto found = std::ranges::find(
                parameters_, id, [](const Parameter& each) { return each.info.id; });
            if (found != parameters_.end()) {
                listed.push_back(&*found);
            }
        }
    }
    for (const Parameter& parameter : parameters_) {
        // PLG-71: what is modulated is not out of sight.
        if (view.shows_all
            || (std::ranges::find(ids, parameter.info.id) == ids.end()
                && modulation_of(parameter.info.id).any())) {
            listed.push_back(&parameter);
        }
    }
    for (const Parameter* const each : listed) {
        const Parameter& parameter = *each;
        const std::string text = lower(parameter.info.name + " " + parameter.info.module);
        const bool matches = std::ranges::all_of(
            words, [&](const std::string& word) { return text.find(word) != std::string::npos; });
        if (!matches) {
            continue;
        }
        Row row;
        row.id = parameter.info.id;
        row.name = parameter.info.name;
        row.module = parameter.info.module;
        row.value = value_of(parameter);
        row.stepped = parameter.info.stepped;
        row.modulation = modulation_of(row.id);
        row.mappable = mapping && engine::is_destination(parameter.info);
        if (row.mappable && source_.mapped_voices) {
            row.voices = source_.mapped_voices(device_, row.id);
        }
        row.chosen = std::ranges::find(ids, row.id) != ids.end();
        row.control = control_of(parameter.info);
        view.rows.push_back(std::move(row));
    }
    if (parameters_.empty()) {
        view.message = "No parameters to show: the plugin is not loaded, or publishes none.";
    } else if (listed.empty()) {
        view.message = "The plugin has none of the parameters chosen.";
    } else if (view.rows.empty()) {
        view.message = "No parameter matches the search.";
    }
    return view;
}

} // namespace evenflow::app
