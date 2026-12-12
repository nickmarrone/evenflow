// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/plugin_manager.hpp>
#include <evenflow/app/plugin_settings.hpp>
#include <evenflow/engine/plugin_scan.hpp>

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace evenflow::app {

// What the plugins page of the settings shows and does (UI-10, PLG-1 to
// PLG-3), without any widgets: the folders that are scanned, each with its
// switch, and the folders the user added; a rescan and a clean rescan; and the
// plugin files disabled for crashing or hanging the scan, which can be
// enabled again. And how plugins are spread over Sandbox processes (PLG-10):
// the mode, and a switch on each plugin found to run it alone.
//
// Every edit is kept in the user's settings folder at once, so it holds after
// a restart. An edit does not scan by itself: it says the page needs a rescan
// (needs_rescan()), and the user's next rescan uses the folders as they are.
// The operations return what to tell the user, empty when there is nothing to
// say; none of them throws.
//
// The model works through the PluginManager: the scan, and the catalog the
// pickers use, are the manager's. The page calls scan_landed() when
// PluginManager::poll() takes a scan.
//
// UI thread only. The manager must outlive the model.
class PluginSettingsModel {
public:
    struct Setup {
        // The platform's own folders (engine::standard_plugin_folders()).
        std::vector<engine::ScanFolder> standard;
        PluginSettings settings = {};
        std::filesystem::path settings_file; // where the choices are kept
        std::filesystem::path cache_file;    // the scan cache (PLG-3)
        // Why the settings file could not be read, if it could not (the
        // defaults are in use): shown on the page.
        std::string load_trouble = {};
    };

    // One line of the folder list.
    struct FolderRow {
        std::filesystem::path path;
        bool enabled = true;
        bool standard = false; // a standard folder: it can be switched off, not removed
        bool exists = true;    // on disk now
    };

    // One plugin file the scan skips because it crashed or hung it.
    struct DisabledRow {
        std::filesystem::path file;
        std::string reason; // in words, for the page
    };

    PluginSettingsModel(PluginManager& manager, Setup setup);

    // ---- Folders (PLG-1) ----------------------------------------------------

    // The standard folders, then the ones the user added.
    [[nodiscard]] std::vector<FolderRow> folders() const;
    // The folders a scan looks in now, switches applied: what the first scan
    // of the app uses.
    [[nodiscard]] std::vector<engine::ScanFolder> scan_folders() const;

    std::string set_folder_enabled(std::size_t row, bool enabled);
    // Adds a folder the user chose (switched on).
    std::string add_folder(const std::filesystem::path& folder);
    // Removes one the user added; a standard folder is only switched off.
    std::string remove_folder(std::size_t row);

    // ---- Scanning (PLG-3) ---------------------------------------------------

    // Starts a scan of the folders as they are now, in the background. A clean
    // rescan ignores the cache and scans every file again, the files disabled
    // for crashing too.
    std::string rescan(bool clean);
    [[nodiscard]] bool scanning() const noexcept { return manager_.scanning(); }
    // Folders or disabled plugins were changed since the last scan started.
    [[nodiscard]] bool needs_rescan() const noexcept { return needs_rescan_; }
    // One line on the scan: that it runs, or what the last one found.
    [[nodiscard]] std::string scan_status() const;
    // Takes what a scan that has just landed says about disabled files.
    void scan_landed();

    // ---- Sandboxes (PLG-10) --------------------------------------------------

    // One line of the list of plugins, each with its switch to run alone.
    struct SandboxRow {
        engine::PluginKey key;
        std::string name;
        std::string vendor;
        bool alone = false;
        // The last scan found it: a plugin that was set to run alone and is no
        // longer found stays listed, so the user can switch it back.
        bool found = true;
    };

    [[nodiscard]] engine::SandboxMode sandbox_mode() const noexcept
    {
        return settings_.sandbox_mode();
    }
    // Chooses the mode: kept in the settings and handed to the engine at once.
    std::string set_sandbox_mode(engine::SandboxMode mode);
    // The plugins the last scan found, then those set to run alone it did not.
    [[nodiscard]] std::vector<SandboxRow> sandbox_rows() const;
    // Sets or clears a row's switch to run alone.
    std::string set_run_alone(std::size_t row, bool alone);
    // What to tell the user about when a change takes effect: plugins loaded
    // from now on follow it, and the ones already loaded move when the Project
    // is next opened.
    [[nodiscard]] static std::string sandbox_help();

    // ---- Disabled plugins (PLG-2) -------------------------------------------

    [[nodiscard]] const std::vector<DisabledRow>& disabled() const noexcept { return disabled_; }
    // Enables the file again: it is scanned on the next scan, and disabled
    // again only if it crashes the scan twice more. Not while a scan runs,
    // which owns the cache.
    std::string enable(std::size_t row);

    // Why the settings could not be read when the app started, if so.
    [[nodiscard]] const std::string& load_trouble() const noexcept { return load_trouble_; }

private:
    // Saves the settings; says why not if it cannot.
    [[nodiscard]] std::string save();
    void refresh_disabled();

    PluginManager& manager_;
    std::vector<engine::ScanFolder> standard_;
    PluginSettings settings_;
    std::filesystem::path settings_file_;
    std::filesystem::path cache_file_;
    std::string load_trouble_;
    std::vector<DisabledRow> disabled_;
    bool needs_rescan_ = false;
};

} // namespace evenflow::app
