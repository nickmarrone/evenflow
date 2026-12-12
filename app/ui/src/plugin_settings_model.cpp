// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/plugin_settings_model.hpp>

#include <evenflow/engine/durable_file.hpp>

#include <algorithm>
#include <exception>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace evenflow::app {

namespace {

std::string text_of(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::string count_of(std::size_t count, const char* one, const char* many)
{
    return std::to_string(count) + " " + (count == 1 ? one : many);
}

std::string reason_for(const engine::ScanFailure& failure)
{
    std::string reason;
    switch (failure.kind) {
    case engine::ScanFailureKind::timed_out:
        reason = "Did not finish scanning in time, twice";
        break;
    case engine::ScanFailureKind::crashed:
        reason = "Crashed while being scanned, twice";
        break;
    default:
        reason = "Failed while being scanned, twice";
        break;
    }
    if (!failure.detail.empty()) {
        reason += " (" + failure.detail + ")";
    }
    return reason + ". It is scanned again when the file changes, or when you enable it.";
}

} // namespace

PluginSettingsModel::PluginSettingsModel(PluginManager& manager, Setup setup)
    : manager_(manager),
      standard_(std::move(setup.standard)),
      settings_(std::move(setup.settings)),
      settings_file_(std::move(setup.settings_file)),
      cache_file_(std::move(setup.cache_file)),
      load_trouble_(std::move(setup.load_trouble))
{
    refresh_disabled();
    // The saved choices are the engine's from the start.
    manager_.set_sandbox_options(settings_.sandbox_mode(), settings_.run_alone());
}

std::vector<PluginSettingsModel::FolderRow> PluginSettingsModel::folders() const
{
    std::vector<FolderRow> rows;
    const auto exists = [](const std::filesystem::path& folder) {
        std::error_code ignored;
        return std::filesystem::is_directory(folder, ignored);
    };
    for (const engine::ScanFolder& folder : standard_) {
        rows.push_back({folder.path, settings_.standard_enabled(folder.path), true,
                        exists(folder.path)});
    }
    for (const engine::ScanFolder& folder : settings_.added()) {
        rows.push_back({folder.path, folder.enabled, false, exists(folder.path)});
    }
    return rows;
}

std::vector<engine::ScanFolder> PluginSettingsModel::scan_folders() const
{
    return settings_.folders(standard_);
}

std::string PluginSettingsModel::save()
{
    std::string error;
    if (save_plugin_settings(settings_file_, settings_, &error)) {
        load_trouble_.clear();
        return {};
    }
    return "Could not save the plugin settings: " + error;
}

std::string PluginSettingsModel::set_folder_enabled(std::size_t row, bool enabled)
{
    if (row >= standard_.size() + settings_.added().size()) {
        return "There is no such folder.";
    }
    if (row < standard_.size()) {
        settings_.set_standard_enabled(standard_[row].path, enabled);
    } else {
        settings_.set_added_enabled(settings_.added()[row - standard_.size()].path, enabled);
    }
    needs_rescan_ = true;
    return save();
}

std::string PluginSettingsModel::add_folder(const std::filesystem::path& folder)
{
    if (folder.empty()) {
        return "Choose a folder to add.";
    }
    if (!settings_.add_folder(folder, standard_)) {
        return "The folder \"" + text_of(folder) + "\" is already in the list.";
    }
    needs_rescan_ = true;
    return save();
}

std::string PluginSettingsModel::remove_folder(std::size_t row)
{
    if (row < standard_.size()) {
        return "A standard folder cannot be removed; switch it off instead.";
    }
    if (row >= standard_.size() + settings_.added().size()) {
        return "There is no such folder.";
    }
    settings_.remove_folder(settings_.added()[row - standard_.size()].path);
    needs_rescan_ = true;
    return save();
}

std::string PluginSettingsModel::set_sandbox_mode(engine::SandboxMode mode)
{
    if (mode == settings_.sandbox_mode()) {
        return {};
    }
    settings_.set_sandbox_mode(mode);
    manager_.set_sandbox_options(settings_.sandbox_mode(), settings_.run_alone());
    return save();
}

std::vector<PluginSettingsModel::SandboxRow> PluginSettingsModel::sandbox_rows() const
{
    std::vector<SandboxRow> rows;
    for (const engine::PluginInfo& plugin : manager_.catalog().plugins()) {
        const engine::PluginKey key{plugin.format, plugin.id};
        rows.push_back({key, plugin.name, plugin.vendor, settings_.runs_alone(key), true});
    }
    for (const engine::PluginKey& key : settings_.run_alone()) {
        if (std::ranges::none_of(rows, [&](const SandboxRow& row) { return row.key == key; })) {
            rows.push_back({key, key.id, {}, true, false});
        }
    }
    return rows;
}

std::string PluginSettingsModel::set_run_alone(std::size_t row, bool alone)
{
    const std::vector<SandboxRow> rows = sandbox_rows();
    if (row >= rows.size()) {
        return "There is no such plugin.";
    }
    if (rows[row].alone == alone) {
        return {};
    }
    settings_.set_run_alone(rows[row].key, alone);
    manager_.set_sandbox_options(settings_.sandbox_mode(), settings_.run_alone());
    return save();
}

std::string PluginSettingsModel::sandbox_help()
{
    return "Shared runs every plugin in one process. By vendor runs each vendor's plugins in "
           "a process of their own, and Each plugin alone gives every plugin its own. A "
           "plugin set to run alone gets a process for each of its instances in any mode. "
           "Each extra process adds a little CPU time, but no delay. A change applies to "
           "plugins loaded from now on; the plugins already loaded move when the Project is "
           "next opened.";
}

std::string PluginSettingsModel::rescan(bool clean)
{
    if (manager_.scanning()) {
        return "A scan is already running.";
    }
    if (!manager_.rescan(scan_folders(), clean)) {
        return "The plugin scanner program was not found, so plugins cannot be scanned.";
    }
    needs_rescan_ = false;
    return {};
}

std::string PluginSettingsModel::scan_status() const
{
    if (manager_.scanning()) {
        return "Scanning plugins...";
    }
    const PluginCatalog& catalog = manager_.catalog();
    if (!catalog.scanned()) {
        return {};
    }
    const ScanSummary& scan = catalog.last_scan();
    if (scan.cancelled) {
        return "The scan was stopped.";
    }
    std::string text = "Found " + count_of(catalog.plugins().size(), "plugin", "plugins") + " in "
                       + count_of(scan.files_found, "file", "files") + " ("
                       + std::to_string(scan.files_scanned) + " scanned, "
                       + std::to_string(scan.files_cached) + " from the cache";
    if (scan.files_failed > 0) {
        text += ", " + std::to_string(scan.files_failed) + " failed";
    }
    return text + ").";
}

void PluginSettingsModel::refresh_disabled()
{
    disabled_.clear();
    for (const engine::ScanFailure& failure : manager_.catalog().disabled_files()) {
        disabled_.push_back({failure.file, reason_for(failure)});
    }
}

void PluginSettingsModel::scan_landed()
{
    refresh_disabled();
}

std::string PluginSettingsModel::enable(std::size_t row)
{
    if (row >= disabled_.size()) {
        return "There is no such plugin file.";
    }
    if (manager_.scanning()) {
        return "A scan is running. Enable the plugin when it is done.";
    }
    try {
        std::string text;
        {
            std::ifstream in(cache_file_, std::ios::binary);
            text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        engine::ScanCache cache = engine::ScanCache::from_text(text);
        cache.enable(disabled_[row].file);
        if (cache_file_.has_parent_path()) {
            std::filesystem::create_directories(cache_file_.parent_path());
        }
        engine::write_file_durably(cache_file_, cache.to_text());
    } catch (const std::exception& problem) {
        return std::string("Could not enable the plugin: ") + problem.what();
    }
    disabled_.erase(disabled_.begin() + static_cast<std::ptrdiff_t>(row));
    needs_rescan_ = true;
    return {};
}

} // namespace evenflow::app
