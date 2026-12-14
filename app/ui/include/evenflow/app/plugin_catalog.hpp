// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/plugin_scan_service.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::app {

// One plugin a picker offers (PLG-4): an Instrument or an audio effect.
struct PluginChoice {
    engine::PluginFormat format = engine::PluginFormat::clap;
    std::string id;
    std::string name;
    std::string vendor; // empty when the plugin does not say

    friend bool operator==(const PluginChoice&, const PluginChoice&) = default;
};
using InstrumentChoice = PluginChoice;
using EffectChoice = PluginChoice;

// The plugins of one vendor, by name.
struct PluginGroup {
    std::string vendor; // "Other" for the plugins that name none
    std::vector<PluginChoice> plugins;
};
using InstrumentGroup = PluginGroup;
using EffectGroup = PluginGroup;

// Whether a track's Instrument or effect can play.
struct InstrumentStatus {
    enum class State {
        scanning,  // the scan is not done, so it is not known yet
        ready,     // installed (the scan found it)
        not_found, // the scan did not find it: the Project keeps it (PLG-50)
        no_host,   // the Sandbox program is missing, so no plugin can play
        not_loaded, // installed, but it would not load (PLG-50)
        loading,   // installed, and the engine is still loading it (PLG-13)
        no_audio,  // installed, and loaded once there is an audio device
        crashed,   // its Sandbox failed: silent until it is reloaded (PLG-12)
    };
    State state = State::scanning;
    // For the chain area: the plugin's name and, when it cannot play, why.
    std::string text;
};

// What the last scan did, in counts (PLG-3).
struct ScanSummary {
    std::size_t files_found = 0;
    std::size_t files_scanned = 0; // a scanner process was started for them
    std::size_t files_cached = 0;  // answered from the cache
    std::size_t files_failed = 0;  // could not be scanned this time
    bool cancelled = false;
};

// What the background scan found, as the UI needs it (PLG-1, PLG-4): the
// plugins, the instruments among them in an order that suits a long list, and
// the trouble the scan had, in words for the status area (UI-22). The data is
// replaced as a whole when a scan lands; it never changes on its own.
//
// UI thread only.
class PluginCatalog {
public:
    // The most lines of trouble problems() gives; the last says how many more.
    static constexpr std::size_t max_problem_lines = 5;

    // A scan has been started and has not landed.
    void begin_scan() noexcept { scanned_ = false; }
    // Takes what a scan found.
    void scan_done(const PluginScanResult& result);
    // The files that crashed or hung the last scan twice and are skipped until
    // they change or the user enables them (PLG-2), each with the last crash.
    [[nodiscard]] const std::vector<engine::ScanFailure>& disabled_files() const noexcept
    {
        return disabled_;
    }
    // What the last scan to land did.
    [[nodiscard]] const ScanSummary& last_scan() const noexcept { return last_scan_; }

    // Whether the Sandbox program is there: without it no plugin can play.
    void set_host_available(bool available) noexcept { host_available_ = available; }
    // Trouble found before any scan, such as a program that is not installed.
    void set_setup_problems(std::vector<std::string> problems) { setup_problems_ = std::move(problems); }

    // Whether a scan has landed.
    [[nodiscard]] bool scanned() const noexcept { return scanned_; }
    // Every plugin found, instruments and effects, in scan order.
    [[nodiscard]] const std::vector<engine::PluginInfo>& plugins() const noexcept
    {
        return plugins_;
    }
    // The plugin of this format and id, or null.
    [[nodiscard]] const engine::PluginInfo* find(engine::PluginFormat format,
                                                 std::string_view id) const;

    // The instruments only (PLG-4), by name without regard to case, then by
    // vendor and id.
    [[nodiscard]] std::vector<InstrumentChoice> instruments() const;
    // The same by vendor, vendors in order and the plugins that name none
    // last: for a picker that has many.
    [[nodiscard]] std::vector<InstrumentGroup> instrument_groups() const;

    // The audio effects only (PLG-4), sorted and grouped as the instruments are.
    [[nodiscard]] std::vector<EffectChoice> effects() const;
    [[nodiscard]] std::vector<EffectGroup> effect_groups() const;

    // How an Instrument that a Project holds stands (PLG-50), as far as the
    // scan says: whether it loaded is the engine's to say (ChainModel).
    [[nodiscard]] InstrumentStatus status_of(const engine::PluginDevice& device) const;

    // Trouble to show in the status area, one line each, at most
    // max_problem_lines of them.
    [[nodiscard]] std::vector<std::string> problems() const;

private:
    [[nodiscard]] std::vector<PluginChoice> choices(bool instruments) const;

    std::vector<engine::PluginInfo> plugins_;
    std::vector<std::string> scan_problems_;
    std::vector<std::string> setup_problems_;
    std::vector<engine::ScanFailure> disabled_;
    ScanSummary last_scan_;
    bool scanned_ = false;
    bool host_available_ = true;
};

} // namespace evenflow::app
