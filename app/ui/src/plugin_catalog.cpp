// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/plugin_catalog.hpp>

#include <algorithm>
#include <cctype>
#include <set>
#include <tuple>
#include <utility>

namespace evenflow::app {

namespace {

std::string lower(std::string_view text)
{
    std::string result(text);
    std::ranges::transform(result, result.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return result;
}

std::string file_name(const std::filesystem::path& file)
{
    const std::u8string name = file.filename().u8string();
    return {reinterpret_cast<const char*>(name.data()), name.size()};
}

PluginChoice choice_of(const engine::PluginInfo& plugin)
{
    return {plugin.format, plugin.id, plugin.name.empty() ? plugin.id : plugin.name, plugin.vendor};
}

bool before(const PluginChoice& a, const PluginChoice& b)
{
    return std::tuple(lower(a.name), lower(a.vendor), a.id)
           < std::tuple(lower(b.name), lower(b.vendor), b.id);
}

} // namespace

void PluginCatalog::scan_done(const PluginScanResult& result)
{
    plugins_ = result.report.plugins;
    disabled_ = result.report.disabled;
    last_scan_ = {.files_found = result.report.files_found,
                  .files_scanned = result.report.files_scanned,
                  .files_cached = result.report.files_cached,
                  .files_failed = result.report.failures.size(),
                  .cancelled = result.cancelled};
    scan_problems_.clear();
    std::set<std::filesystem::path> disabled;
    for (const engine::ScanFailure& file : result.report.disabled) {
        disabled.insert(file.file);
        scan_problems_.push_back("The plugin file \"" + file_name(file.file)
                                 + "\" is disabled: it crashed or hung the scan twice. It is "
                                   "scanned again when it changes.");
    }
    for (const engine::ScanFailure& failure : result.report.failures) {
        if (failure.kind == engine::ScanFailureKind::cancelled || disabled.contains(failure.file)) {
            continue;
        }
        if (failure.kind == engine::ScanFailureKind::scanner_unavailable) {
            scan_problems_.push_back("The plugin scanner could not be started: " + failure.detail);
            break; // every other file failed the same way
        }
        scan_problems_.push_back("Could not scan the plugin file \"" + file_name(failure.file)
                                 + "\": " + failure.detail);
    }
    if (!result.error.empty()) {
        scan_problems_.push_back(result.error);
    }
    scanned_ = true;
}

const engine::PluginInfo* PluginCatalog::find(engine::PluginFormat format,
                                              std::string_view id) const
{
    const auto found = std::ranges::find_if(plugins_, [&](const engine::PluginInfo& plugin) {
        return plugin.format == format && plugin.id == id;
    });
    return found == plugins_.end() ? nullptr : &*found;
}

std::vector<PluginChoice> PluginCatalog::choices(bool instruments) const
{
    std::vector<PluginChoice> result;
    for (const engine::PluginInfo& plugin : plugins_) {
        if (instruments ? engine::is_instrument(plugin) : engine::is_audio_effect(plugin)) {
            result.push_back(choice_of(plugin));
        }
    }
    std::ranges::sort(result, before);
    return result;
}

namespace {

// By vendor, vendors in order and the plugins that name none last.
std::vector<PluginGroup> grouped(std::vector<PluginChoice> choices)
{
    std::vector<PluginGroup> groups;
    for (PluginChoice& choice : choices) {
        const std::string vendor = choice.vendor.empty() ? "Other" : choice.vendor;
        auto group = std::ranges::find_if(groups, [&](const PluginGroup& candidate) {
            return lower(candidate.vendor) == lower(vendor);
        });
        if (group == groups.end()) {
            groups.push_back({vendor, {}});
            group = groups.end() - 1;
        }
        group->plugins.push_back(std::move(choice));
    }
    // "Other" goes last, the rest by vendor.
    std::ranges::sort(groups, [](const PluginGroup& a, const PluginGroup& b) {
        const bool a_other = a.vendor == "Other";
        const bool b_other = b.vendor == "Other";
        return std::tuple(a_other, lower(a.vendor)) < std::tuple(b_other, lower(b.vendor));
    });
    return groups;
}

} // namespace

std::vector<InstrumentChoice> PluginCatalog::instruments() const
{
    return choices(true);
}

std::vector<InstrumentGroup> PluginCatalog::instrument_groups() const
{
    return grouped(instruments());
}

std::vector<EffectChoice> PluginCatalog::effects() const
{
    return choices(false);
}

std::vector<EffectGroup> PluginCatalog::effect_groups() const
{
    return grouped(effects());
}

InstrumentStatus PluginCatalog::status_of(const engine::PluginDevice& device) const
{
    using State = InstrumentStatus::State;
    const std::string name = device.name.empty() ? device.plugin_id : device.name;
    if (!scanned_) {
        return {State::scanning, name + " (looking for plugins...)"};
    }
    if (find(device.format, device.plugin_id) == nullptr) {
        return {State::not_found, name + " (not found: it is not installed on this computer)"};
    }
    if (!host_available_) {
        return {State::no_host, name + " (cannot play: the plugin host program is missing)"};
    }
    return {State::ready, name};
}

std::vector<std::string> PluginCatalog::problems() const
{
    std::vector<std::string> all = setup_problems_;
    all.insert(all.end(), scan_problems_.begin(), scan_problems_.end());
    if (all.size() > max_problem_lines) {
        const std::size_t more = all.size() - (max_problem_lines - 1);
        all.resize(max_problem_lines - 1);
        all.push_back("and " + std::to_string(more) + " more plugin problems");
    }
    return all;
}

} // namespace evenflow::app
