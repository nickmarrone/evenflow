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

ParameterSource parameters_of(engine::Engine& engine)
{
    return ParameterSource{
        .list = [&engine](engine::DeviceId device) { return engine.plugin_parameters(device); },
        .set = [&engine](engine::DeviceId device, std::uint32_t id, double value) {
            return engine.set_plugin_parameter(device, id, value);
        },
        .value = [&engine](engine::DeviceId device, std::uint32_t id) -> std::optional<double> {
            const auto found = engine.plugin_parameter(device, id);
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

std::string ParameterPanelModel::set_value(std::uint32_t id, double value)
{
    Parameter* const found = open_ ? find(id) : nullptr;
    if (found == nullptr) {
        return "That parameter is not in the panel.";
    }
    if (!std::isfinite(value)) {
        return "That is not a value.";
    }
    if (modulation_of(id).driven) {
        return "A Range mapping sets that parameter.";
    }
    const engine::PluginParameter& info = found->info;
    double clamped = within(info, value);
    if (info.stepped) {
        clamped = std::round(clamped);
    }
    bool sent = false;
    try {
        sent = source_.set && source_.set(device_, id, clamped);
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

ParameterSource::Modulation ParameterPanelModel::modulation_of(std::uint32_t id) const
{
    return source_.modulation ? source_.modulation(device_, id) : ParameterSource::Modulation{};
}

std::string ParameterPanelModel::map(std::uint32_t id)
{
    if (!open_ || find(id) == nullptr || !source_.map) {
        return "That parameter is not in the panel.";
    }
    return source_.map(device_, id);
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
    for (const Parameter& parameter : parameters_) {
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
        const ParameterSource::Modulation modulation = modulation_of(row.id);
        row.modulated = modulation.modulated;
        row.driven = modulation.driven;
        row.modulated_value = modulation.value;
        row.mappable = mapping && engine::is_destination(parameter.info);
        row.control = control_of(parameter.info);
        view.rows.push_back(std::move(row));
    }
    if (parameters_.empty()) {
        view.message = "No parameters to show: the plugin is not loaded, or publishes none.";
    } else if (view.rows.empty()) {
        view.message = "No parameter matches the search.";
    }
    return view;
}

} // namespace evenflow::app
