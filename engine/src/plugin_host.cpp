// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/plugin_host.hpp>

#include <evenflow/engine/ipc.hpp>

#include "plugin_state.hpp"

#include <evenflow/engine/project_file.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>

namespace evenflow::engine {

namespace {

// Reads the state file of device `id`: the first that exists in `folders`.
// `found` says whether there is one; false (with no bytes) if it exists but
// cannot be read, which is `unreadable`.
struct StateFile {
    bool found = false;
    bool unreadable = false;
    std::string bytes;
};

StateFile read_state_file(const std::vector<std::filesystem::path>& folders, DeviceId id, bool in_b)
{
    StateFile result;
    const std::string name = plugin_state_file_name(id, in_b);
    for (const std::filesystem::path& folder : folders) {
        const std::filesystem::path file = folder / name;
        std::error_code ec;
        if (!std::filesystem::exists(file, ec) && !ec) {
            continue;
        }
        result.found = true;
        if (ec || !std::filesystem::is_regular_file(file, ec)) {
            result.unreadable = true;
            return result;
        }
        std::ifstream in(file, std::ios::binary);
        if (!in) {
            result.unreadable = true;
            return result;
        }
        result.bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        if (in.bad()) {
            result.bytes.clear();
            result.unreadable = true;
        }
        return result;
    }
    return result;
}

std::uint32_t latency_of(const HostedPlugin* plugin) noexcept
{
    return plugin == nullptr ? 0 : plugin->sandbox().latency(plugin->slot());
}

} // namespace

std::string_view sandbox_mode_word(SandboxMode mode) noexcept
{
    switch (mode) {
    case SandboxMode::shared: return "shared";
    case SandboxMode::by_vendor: return "by_vendor";
    case SandboxMode::each_alone: return "each_alone";
    }
    return "shared";
}

std::optional<SandboxMode> sandbox_mode_from_word(std::string_view word) noexcept
{
    for (const SandboxMode mode :
         {SandboxMode::shared, SandboxMode::by_vendor, SandboxMode::each_alone}) {
        if (word == sandbox_mode_word(mode)) {
            return mode;
        }
    }
    return std::nullopt;
}

HostedPlugin::HostedPlugin(std::shared_ptr<Sandbox> sandbox, SandboxSlot slot, double sample_rate,
                           std::uint32_t max_frames,
                           const std::vector<PluginParameter>& parameters,
                           std::vector<std::string> outputs, bool sidechain)
    : sandbox_(std::move(sandbox)),
      slot_(slot),
      sample_rate_(sample_rate),
      max_frames_(max_frames),
      sidechain_(sidechain),
      takes_sidechain_(sandbox_->takes_sidechain(slot)),
      tunes_notes_(sandbox_->tunes_notes(slot)),
      expression_way_(sandbox_->expression_way(slot)),
      parameters_(parameters),
      outputs_(std::move(outputs)),
      times_broken_(sandbox_->times_broken(slot))
{
}

bool HostedPlugin::take_broken() noexcept EVENFLOW_REALTIME
{
    const std::uint32_t times = sandbox_->times_broken(slot_);
    return std::exchange(times_broken_, times) != times;
}

HostedPlugin::~HostedPlugin()
{
    sandbox_->unload(slot_);
}

PluginHost::PluginHost() = default;

PluginHost::~PluginHost()
{
    // The load in progress ends first, so nothing uses the entries or the
    // Sandbox after them.
    loader_.reset();
}

void PluginHost::set_state_folders(std::vector<std::filesystem::path> folders)
{
    state_folders_ = std::move(folders);
}

void PluginHost::start_with(DeviceId device, PluginStates states, bool in_b)
{
    HeldStates& held = hold_states(device, in_b);
    held.in_b = in_b;
    held.states[in_b ? 1 : 0] = std::move(states.present);
    held.states[in_b ? 0 : 1] = std::move(states.other);
}

const PluginHost::HeldStates* PluginHost::held_states(DeviceId device) const noexcept
{
    const auto held = std::ranges::find(held_states_, device, &HeldStates::id);
    return held != held_states_.end() ? &*held : nullptr;
}

PluginHost::HeldStates& PluginHost::hold_states(DeviceId device, bool in_b)
{
    const auto held = std::ranges::find(held_states_, device, &HeldStates::id);
    if (held != held_states_.end()) {
        return *held;
    }
    held_states_.push_back({.id = device, .in_b = in_b});
    return held_states_.back();
}

std::vector<std::filesystem::path> PluginHost::state_folders() const
{
    return !state_folders_.empty() ? state_folders_ : std::vector{own_states_};
}

std::optional<std::string> PluginHost::kept_state(DeviceId device, bool in_b) const
{
    if (const HeldStates* const held = held_states(device);
        held != nullptr && held->states[in_b ? 1 : 0]) {
        return held->states[in_b ? 1 : 0];
    }
    StateFile file = read_state_file(state_folders(), device, in_b);
    return file.found && !file.unreadable ? std::optional(std::move(file.bytes)) : std::nullopt;
}

void PluginHost::forget() noexcept
{
    entries_.clear();
    held_states_.clear();
    waiting_.clear();
    prune_cells();
}

std::vector<DeviceId> PluginHost::state_refused() const
{
    std::vector<DeviceId> devices;
    for (const Entry& entry : entries_) {
        if (entry.state_refused && entry.plugin != nullptr) {
            devices.push_back(entry.id);
        }
    }
    return devices;
}

bool PluginHost::state_refused(DeviceId device) const
{
    return std::ranges::any_of(entries_, [&](const Entry& entry) {
        return entry.id == device && entry.state_refused && entry.plugin != nullptr;
    });
}

void PluginHost::set_hosting(PluginHosting hosting)
{
    hosting_ = std::move(hosting);
    hosting_changed_ = true;
    changed_ = true;
}

void PluginHost::begin_compile(std::filesystem::path own_states, double sample_rate,
                               std::uint32_t max_frames)
{
    own_states_ = std::move(own_states);
    sample_rate_ = sample_rate;
    max_frames_ = max_frames;
    if (std::exchange(hosting_changed_, false)) {
        std::erase_if(entries_, [](const Entry& entry) {
            return entry.plugin == nullptr && entry.job == nullptr && !entry.crashed;
        });
        prune_cells();
        for (const CellEntry& entry : cells_) {
            const std::lock_guard lock(entry.cell->mutex);
            entry.cell->failed = false;
        }
    }
    for (Entry& entry : entries_) {
        entry.used = false;
        entry.crashed = entry.crashed && !entry.reload;
    }
}

ResolvedPlugin PluginHost::resolve(const PluginDevice& device)
{
    if (sample_rate_ <= 0.0 || max_frames_ == 0) {
        return {}; // the graph is compiled again once the device is known
    }
    for (Entry& entry : entries_) {
        if (entry.id != device.id || entry.format != device.format
            || entry.plugin_id != device.plugin_id) {
            continue;
        }
        entry.used = true;
        if (entry.in_b != device.in_b) {
            switch_state(entry, device);
        } else if (entry.restate && entry.job == nullptr && !entry.crashed) {
            load(entry, device);
        }
        if (entry.job != nullptr && entry.plugin == nullptr) {
            return {.plugin = nullptr, .loading = true, .latency = entry.latency};
        }
        if (entry.crashed) {
            return {.plugin = nullptr, .latency = entry.latency, .crashed = true};
        }
        if (entry.reload) {
            entry.reload = false;
            load(entry, device);
            return {.plugin = entry.plugin,
                    .loading = entry.job != nullptr,
                    .latency = entry.latency,
                    .crashed = entry.crashed};
        }
        HostedPlugin* plugin = entry.plugin.get();
        // A plugin of VST3 acts on a sidechain only if told that there is one, and may take
        // its own input once there is none. One of CLAP is told nothing, so it plays on.
        const bool sidechain = device.sidechain.source.has_value();
        if (plugin != nullptr
            && (plugin->sample_rate_ != sample_rate_ || plugin->max_frames_ != max_frames_
                || (device.format == PluginFormat::vst3 && plugin->takes_sidechain_
                    && plugin->sidechain_ != sidechain))) {
            try {
                plugin->sandbox_->activate(plugin->slot_, sample_rate_, max_frames_, sidechain);
                plugin->sidechain_ = sidechain;
                plugin->sample_rate_ = sample_rate_;
                plugin->max_frames_ = max_frames_;
                plugin->parameters_.send_again();
            } catch (const SandboxError&) {
                if (plugin->sandbox_->failed()) {
                    mark_crashed(entry);
                    return {.plugin = nullptr, .latency = entry.latency, .crashed = true};
                }
                entry.plugin = nullptr;
                entry.cell = nullptr;
            }
        }
        entry.latency = latency_of(entry.plugin.get());
        return {.plugin = entry.plugin, .loading = false, .latency = entry.latency};
    }
    Entry entry{.id = device.id, .format = device.format, .plugin_id = device.plugin_id,
                .plugin = nullptr, .job = nullptr, .in_b = device.in_b, .cell = nullptr,
                .used = true};
    // It may have been away while the user went back to before a switch.
    if (const HeldStates* const held = held_states(device.id); held != nullptr) {
        hold_states(device.id, held->in_b).in_b = device.in_b;
    }
    load(entry, device);
    entries_.push_back(std::move(entry));
    const Entry& added = entries_.back();
    return {.plugin = added.plugin,
            .loading = added.job != nullptr,
            .latency = added.latency,
            .crashed = added.crashed};
}

void PluginHost::load(Entry& entry, const PluginDevice& device)
{
    entry.job = start_load(entry, device);
    if (entry.job == nullptr) {
        entry.plugin = nullptr;
        entry.latency = 0; // missing
        return;
    }
    if (hosting_.loading == PluginLoading::blocking) {
        // Waits for it here, on this thread.
        while (!entry.job->done.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        finish_load(entry);
    }
}

void PluginHost::finish_load(Entry& entry)
{
    const std::shared_ptr<LoadJob> job = std::move(entry.job);
    entry.job = nullptr;
    entry.plugin = std::move(job->result);
    entry.plugin_in_b = entry.in_b;
    entry.restate = false;
    entry.state_refused = job->state_refused;
    entry.reload_folders.clear();
    if (job->crashed) {
        mark_crashed(entry);
        return;
    }
    if (entry.plugin != nullptr) {
        std::erase_if(waiting_, [&](const WaitingValue& each) {
            if (each.id != entry.id || each.in_b != entry.in_b) {
                return false;
            }
            (void)entry.plugin->parameters().set(each.value.parameter, each.value.value);
            return true;
        });
    }
    if (entry.plugin == nullptr) {
        entry.cell = nullptr; // it did not load: nothing of it is in the Sandbox
    }
    entry.latency = latency_of(entry.plugin.get());
}

void PluginHost::mark_crashed(Entry& entry) noexcept
{
    // The next load starts another Sandbox. Loads already on their way into this
    // one fail, and come here too.
    std::erase_if(cells_, [&](const CellEntry& cell) { return cell.cell == entry.cell; });
    entry.cell = nullptr;
    entry.plugin = nullptr;
    entry.state_refused = false;
    entry.crashed = true;
}

std::vector<DeviceId> PluginHost::crashed() const
{
    std::vector<DeviceId> devices;
    for (const Entry& entry : entries_) {
        if (entry.crashed) {
            devices.push_back(entry.id);
        }
    }
    return devices;
}

std::vector<DeviceId> PluginHost::running_now() const
{
    std::vector<DeviceId> devices;
    for (const Entry& entry : entries_) {
        if (entry.plugin != nullptr && entry.plugin->sandbox().runs_now(entry.plugin->slot())) {
            devices.push_back(entry.id);
        }
    }
    return devices;
}

bool PluginHost::reload(std::vector<PluginReload> plugins)
{
    bool any = false;
    for (PluginReload& plugin : plugins) {
        const auto found = std::ranges::find_if(entries_, [&](const Entry& entry) {
            return entry.id == plugin.device && entry.crashed;
        });
        if (found != entries_.end()) {
            found->reload = true;
            found->reload_folders = std::move(plugin.state_folders);
            any = true;
        }
    }
    changed_ = changed_ || any;
    return any;
}

bool PluginHost::collect_changes()
{
    bool any = false;
    for (Entry& entry : entries_) {
        if (entry.job != nullptr && entry.job->done.load(std::memory_order_acquire)) {
            finish_load(entry);
            any = true;
        }
    }
    for (Entry& entry : entries_) {
        if (entry.plugin != nullptr && entry.plugin->sandbox().failed()) {
            // It may only be stuck. Nothing is asked of it any more, and letting
            // go of its plugins must not wait for an answer.
            entry.plugin->sandbox().end();
            mark_crashed(entry);
            any = true;
        }
    }
    if (any) {
        prune_cells();
    }
    for (Entry& entry : entries_) {
        if (entry.plugin == nullptr) {
            continue;
        }
        const std::uint32_t latency = latency_of(entry.plugin.get());
        if (latency != entry.latency) {
            entry.latency = latency;
            any = true;
        }
    }
    changed_ = changed_ || any;
    return changed_;
}

std::vector<DevicePluginEdit> PluginHost::take_edits()
{
    std::vector<DevicePluginEdit> edits;
    std::vector<const Sandbox*> asked;
    for (const Entry& entry : entries_) {
        if (entry.plugin == nullptr
            || std::ranges::find(asked, &entry.plugin->sandbox()) != asked.end()) {
            continue;
        }
        Sandbox& sandbox = entry.plugin->sandbox();
        asked.push_back(&sandbox);
        for (const SandboxEdit& made : sandbox.take_edits()) {
            const auto of = std::ranges::find_if(entries_, [&](const Entry& each) {
                return each.plugin != nullptr && &each.plugin->sandbox() == &sandbox
                       && each.plugin->slot() == made.slot;
            });
            // One that only finishes loading is asked for its values afterwards.
            if (of == entries_.end()) {
                continue;
            }
            const PluginParameter* const known =
                of->plugin->parameters().find(made.edit.parameter);
            const double before = known != nullptr ? known->value : 0.0;
            if (of->plugin->parameters().follow(made.edit)) {
                edits.push_back({.device = of->id, .edit = made.edit, .before = before});
            }
        }
    }
    return edits;
}

PluginStateAnswer PluginHost::state(DeviceId device)
{
    const auto entry = std::ranges::find(entries_, device, &Entry::id);
    const HeldStates* const held = held_states(device);
    if (entry == entries_.end() || entry->plugin == nullptr || entry->switching()) {
        // One that crashed may have moved on from there.
        return held != nullptr && (entry == entries_.end() || !entry->crashed)
                   ? PluginStateAnswer{.state = with_waiting(held->states[held->in_b ? 1 : 0],
                                                             device, held->in_b)}
                   : PluginStateAnswer{};
    }
    if (entry->state_refused) {
        return {};
    }
    try {
        const std::shared_ptr<HostedPlugin> plugin = entry->plugin;
        std::optional<std::string> bytes = plugin->sandbox().save_state(plugin->slot());
        if (!bytes) {
            return {};
        }
        std::string state = write_plugin_state(
            {.bytes = std::move(*bytes), .values = plugin->parameters().held_values()});
        if (held != nullptr) {
            hold_states(device, held->in_b).states[held->in_b ? 1 : 0] = state;
        }
        return {.state = std::move(state)};
    } catch (const SandboxError&) {
        return {.unreadable = true};
    }
}

PluginStates PluginHost::states_to_copy(DeviceId device)
{
    const auto entry = std::ranges::find(entries_, device, &Entry::id);
    const HeldStates* const held = held_states(device);
    const bool in_b = entry != entries_.end() ? entry->in_b : held != nullptr && held->in_b;
    PluginStates states{.present = state(device).state,
                        .other = with_waiting(kept_state(device, !in_b), device, !in_b)};
    if (!states.present) {
        states.present = with_waiting(kept_state(device, in_b), device, in_b);
    }
    return states;
}

std::optional<std::string> PluginHost::other_state(DeviceId device) const
{
    const HeldStates* const held = held_states(device);
    return held != nullptr
               ? with_waiting(held->states[held->in_b ? 0 : 1], device, !held->in_b)
               : std::nullopt;
}

bool PluginHost::is_in(DeviceId device, bool in_b) const noexcept
{
    return std::ranges::any_of(entries_, [&](const Entry& entry) {
        return entry.id == device && entry.plugin != nullptr && !entry.switching()
               && entry.in_b == in_b;
    });
}

void PluginHost::restore_parameter(DeviceId device, bool in_b, std::uint32_t parameter,
                                   double value)
{
    if (is_in(device, in_b)) {
        (void)set_parameter(device, parameter, value);
        return;
    }
    const auto found = std::ranges::find_if(waiting_, [&](const WaitingValue& each) {
        return each.id == device && each.in_b == in_b && each.value.parameter == parameter;
    });
    if (found != waiting_.end()) {
        found->value.value = value;
    } else {
        waiting_.push_back({device, in_b, {.parameter = parameter, .value = value}});
    }
}

bool PluginHost::restore_state(DeviceId device, bool in_b, std::optional<std::string> state,
                               bool reload)
{
    if (is_in(device, in_b) && !reload) {
        return false;
    }
    const auto entry = std::ranges::find(entries_, device, &Entry::id);
    if (entry != entries_.end() && entry->in_b == in_b) {
        // One on its way has the state from before.
        close_for_reload(*entry);
        entry->job = nullptr;
        entry->restate = true;
        changed_ = true;
    }
    std::erase_if(waiting_, [&](const WaitingValue& each) {
        return each.id == device && each.in_b == in_b;
    });
    const bool is_in_b = entry != entries_.end() ? entry->in_b : !in_b;
    hold_states(device, is_in_b).states[in_b ? 1 : 0] = std::move(state);
    return true;
}

std::optional<std::string> PluginHost::with_waiting(std::optional<std::string> state,
                                                    DeviceId device, bool in_b) const
{
    std::optional<PluginState> read;
    for (const WaitingValue& each : waiting_) {
        if (each.id != device || each.in_b != in_b || !state) {
            continue;
        }
        if (!read && !(read = read_plugin_state(*state))) {
            return state;
        }
        const auto found =
            std::ranges::find(read->values, each.value.parameter, &ParameterValue::parameter);
        if (found != read->values.end()) {
            found->value = each.value.value;
        } else {
            read->values.push_back(each.value);
        }
    }
    return read ? write_plugin_state(*read) : state;
}

bool PluginHost::copy_to_other_state(DeviceId device)
{
    const auto entry = std::ranges::find(entries_, device, &Entry::id);
    std::optional<std::string> present = states_to_copy(device).present;
    if (entry == entries_.end() || !present) {
        return false;
    }
    HeldStates& held = hold_states(device, entry->in_b);
    held.states[entry->in_b ? 1 : 0] = present;
    held.states[entry->in_b ? 0 : 1] = std::move(present);
    return true;
}

void PluginHost::close_for_reload(Entry& entry)
{
    if (editor_state(entry.id) != PluginEditorState::closed) {
        // What is set in it from here on would go with the instance.
        entry.reopen_editor = true;
        try {
            close_editor(entry.id);
        } catch (const SandboxError&) {
            // It goes with the instance in any case.
        }
    }
}

void PluginHost::switch_state(Entry& entry, const PluginDevice& device)
{
    // The state it leaves is kept as it is now. The other is the same if it was never in
    // that one.
    const std::size_t from = entry.in_b ? 1 : 0;
    const std::size_t to = device.in_b ? 1 : 0;
    std::optional<std::string> left = state(entry.id).state;
    const std::optional<std::string> other = kept_state(entry.id, device.in_b);
    HeldStates& held = hold_states(entry.id, entry.in_b);
    if (left) {
        held.states[from] = left;
    } else if (!other) {
        left = kept_state(entry.id, entry.in_b);
    }
    if (!held.states[to]) {
        held.states[to] = other ? other : left;
    }
    close_for_reload(entry);
    held.in_b = device.in_b;
    entry.in_b = device.in_b;
    if (entry.plugin != nullptr && entry.plugin_in_b == entry.in_b && !entry.restate) {
        entry.job = nullptr; // back before the other was ready
    } else if (entry.plugin != nullptr || entry.job != nullptr) {
        load(entry, device);
    }
}

std::vector<DeviceId> PluginHost::editors_to_reopen()
{
    std::vector<DeviceId> devices;
    for (Entry& entry : entries_) {
        if (entry.reopen_editor && entry.job == nullptr) {
            entry.reopen_editor = false;
            if (entry.plugin != nullptr) {
                devices.push_back(entry.id);
            }
        }
    }
    return devices;
}

std::vector<PluginParameter> PluginHost::parameters(DeviceId device)
{
    const std::shared_ptr<HostedPlugin> plugin = find(device);
    if (plugin == nullptr) {
        return {};
    }
    try {
        std::vector<PluginParameter> parameters = plugin->sandbox().parameters(plugin->slot());
        for (const ParameterValue& held : plugin->parameters().held_values()) {
            const auto found =
                std::ranges::find(parameters, held.parameter, &PluginParameter::id);
            if (found != parameters.end()) {
                found->value = held.value;
            }
        }
        return parameters;
    } catch (const SandboxError&) {
        return {};
    }
}

std::vector<std::string> PluginHost::outputs(DeviceId device) const
{
    const std::shared_ptr<HostedPlugin> plugin = find(device);
    return plugin != nullptr ? plugin->outputs() : std::vector<std::string>{};
}

bool PluginHost::takes_sidechain(DeviceId device) const
{
    const std::shared_ptr<HostedPlugin> plugin = find(device);
    return plugin != nullptr && plugin->takes_sidechain();
}

std::optional<bool> PluginHost::tunes_notes(DeviceId device) const
{
    const std::shared_ptr<HostedPlugin> plugin = find(device);
    return plugin != nullptr ? std::optional(plugin->tunes_notes()) : std::nullopt;
}

std::optional<ExpressionWay> PluginHost::expression_way(DeviceId device) const
{
    const std::shared_ptr<HostedPlugin> plugin = find(device);
    return plugin != nullptr ? std::optional(plugin->expression_way()) : std::nullopt;
}

std::optional<PluginParameter> PluginHost::parameter(DeviceId device,
                                                     std::uint32_t parameter) const
{
    const std::shared_ptr<HostedPlugin> plugin = find(device);
    const PluginParameter* const found =
        plugin != nullptr ? plugin->parameters().find(parameter) : nullptr;
    return found != nullptr ? std::optional(*found) : std::nullopt;
}

bool PluginHost::set_parameter(DeviceId device, std::uint32_t parameter, double value) noexcept
{
    const std::shared_ptr<HostedPlugin> plugin = find(device);
    if (plugin == nullptr || !std::isfinite(value)
        || std::ranges::any_of(entries_, [device](const Entry& entry) {
               return entry.id == device && entry.switching();
           })) {
        return false;
    }
    return plugin->parameters().set(parameter, value);
}

void PluginHost::open_editor(DeviceId device, const std::string& title, std::uint64_t owner)
{
    const std::shared_ptr<HostedPlugin> plugin = find(device);
    if (plugin == nullptr) {
        throw SandboxError("the plugin is not loaded");
    }
    plugin->sandbox().open_editor(plugin->slot(), title, owner);
}

void PluginHost::close_editor(DeviceId device)
{
    if (editor_state(device) != PluginEditorState::closed) {
        const std::shared_ptr<HostedPlugin> plugin = find(device);
        plugin->sandbox().close_editor(plugin->slot());
    }
}

void PluginHost::title_editor(DeviceId device, const std::string& title)
{
    if (editor_state(device) != PluginEditorState::closed) {
        const std::shared_ptr<HostedPlugin> plugin = find(device);
        plugin->sandbox().title_editor(plugin->slot(), title);
    }
}

PluginEditorState PluginHost::editor_state(DeviceId device) const
{
    const std::shared_ptr<HostedPlugin> plugin = find(device);
    return plugin != nullptr ? plugin->sandbox().editor_state(plugin->slot())
                             : PluginEditorState::closed;
}

std::vector<DeviceId> PluginHost::editors() const
{
    std::vector<DeviceId> devices;
    for (const Entry& entry : entries_) {
        if (entry.plugin != nullptr
            && entry.plugin->sandbox().editor_state(entry.plugin->slot())
                   != PluginEditorState::closed) {
            devices.push_back(entry.id);
        }
    }
    return devices;
}

void PluginHost::show_editors(bool show)
{
    std::vector<const Sandbox*> asked;
    for (const DeviceId device : editors()) {
        const std::shared_ptr<HostedPlugin> plugin = find(device);
        if (std::ranges::find(asked, &plugin->sandbox()) == asked.end()) {
            asked.push_back(&plugin->sandbox());
            plugin->sandbox().show_editors(show);
        }
    }
}

bool PluginHost::loading() const noexcept
{
    return std::ranges::any_of(entries_, [](const Entry& entry) { return entry.job != nullptr; });
}

std::vector<DeviceId> PluginHost::loading_devices() const
{
    std::vector<DeviceId> devices;
    for (const Entry& entry : entries_) {
        if (entry.job != nullptr) {
            devices.push_back(entry.id);
        }
    }
    return devices;
}

void PluginHost::end_compile() noexcept
{
    try {
        for (const Entry& entry : entries_) {
            if (!entry.used && entry.plugin != nullptr) {
                // Undo may bring the device back, as the user left it.
                (void)hold_states(entry.id, entry.in_b);
                (void)state(entry.id);
            }
        }
    } catch (...) {
        // Out of memory: it would come back as its file has it.
    }
    std::erase_if(entries_, [](const Entry& entry) { return !entry.used; });
    prune_cells();
    changed_ = false;
    play_in_time(block_time_); // those that are new too
}

void PluginHost::play_in_time(std::chrono::nanoseconds block) noexcept
{
    block_time_ = block;
    for (const Entry& entry : entries_) {
        if (entry.plugin != nullptr) {
            entry.plugin->sandbox().play_in_time(block);
        }
    }
}

std::shared_ptr<HostedPlugin> PluginHost::find(DeviceId device) const
{
    for (const Entry& entry : entries_) {
        if (entry.id == device) {
            return entry.plugin;
        }
    }
    return nullptr;
}

std::vector<DeviceId> PluginHost::missing() const
{
    std::vector<DeviceId> devices;
    for (const Entry& entry : entries_) {
        if (entry.plugin == nullptr && entry.job == nullptr && !entry.crashed) {
            devices.push_back(entry.id);
        }
    }
    return devices;
}

std::vector<std::int64_t> PluginHost::sandbox_processes() const
{
    std::vector<std::int64_t> processes;
    for (const Entry& entry : entries_) {
        if (entry.plugin == nullptr) {
            continue;
        }
        const std::int64_t id = entry.plugin->sandbox().process_id();
        if (std::ranges::find(processes, id) == processes.end()) {
            processes.push_back(id);
        }
    }
    return processes;
}

std::shared_ptr<PluginHost::SandboxCell> PluginHost::cell_for(const PluginInfo& plugin,
                                                              DeviceId device)
{
    // What the instance shares its Sandbox with (PLG-10). A plugin set to run
    // alone has a Sandbox for each instance, whatever the mode.
    std::string key = "all";
    const bool alone = hosting_.sandbox_mode == SandboxMode::each_alone
                       || std::ranges::any_of(hosting_.run_alone, [&](const PluginKey& listed) {
                              return listed.format == plugin.format && listed.id == plugin.id;
                          });
    if (alone) {
        key = "instance " + std::to_string(static_cast<std::uint64_t>(device));
    } else if (hosting_.sandbox_mode == SandboxMode::by_vendor) {
        key = "vendor " + plugin.vendor; // no vendor: all of those share one
    }
    for (const CellEntry& entry : cells_) {
        if (entry.key == key) {
            return entry.cell;
        }
    }
    cells_.push_back({std::move(key), std::make_shared<SandboxCell>()});
    return cells_.back().cell;
}

void PluginHost::prune_cells()
{
    std::erase_if(cells_, [this](const CellEntry& cell) {
        return std::ranges::none_of(entries_, [&](const Entry& entry) {
            return entry.cell == cell.cell && (entry.plugin != nullptr || entry.job != nullptr);
        });
    });
}

std::shared_ptr<PluginHost::LoadJob> PluginHost::start_load(Entry& entry, const PluginDevice& device)
{
    const auto installed = std::ranges::find_if(hosting_.plugins, [&](const PluginInfo& plugin) {
        return plugin.format == device.format && plugin.id == device.plugin_id;
    });
    if (installed == hosting_.plugins.end() || hosting_.sandbox.empty()) {
        return nullptr;
    }
    if (loader_ == nullptr) {
        loader_ = std::make_unique<BackgroundWorker>();
    }
    auto job = std::make_shared<LoadJob>();
    entry.cell = cell_for(*installed, device.id);
    std::vector<std::filesystem::path> folders =
        !entry.reload_folders.empty() ? entry.reload_folders : state_folders();
    const HeldStates* const held = held_states(device.id);
    std::optional<std::string> start =
        held != nullptr ? held->states[device.in_b ? 1 : 0] : std::nullopt;
    loader_->post([job, cell = entry.cell, executable = hosting_.sandbox,
                   offline = hosting_.offline, file = installed->file,
                   format = installed->format, id = installed->id, rate = sample_rate_, frames = max_frames_,
                   folders = std::move(folders), device_id = device.id, in_b = device.in_b,
                   start = std::move(start),
                   sidechain = device.sidechain.source.has_value()] {
        std::shared_ptr<Sandbox> sandbox;
        try {
            {
                const std::lock_guard lock(cell->mutex);
                if (cell->sandbox == nullptr && !cell->failed) {
                    try {
                        cell->sandbox =
                            std::make_shared<Sandbox>(
                                SandboxOptions{.executable = executable, .offline = offline});
                    } catch (const SandboxError&) {
                        cell->failed = true;
                    } catch (const ipc::IpcError&) {
                        cell->failed = true;
                    }
                }
                sandbox = cell->sandbox;
            }
            if (sandbox != nullptr) {
                StateFile file_read;
                if (start) {
                    file_read.found = true;
                    file_read.bytes = *start;
                } else {
                    file_read = read_state_file(folders, device_id, in_b);
                }
                std::optional<PluginState> state = read_plugin_state(file_read.bytes);
                SandboxSlot slot = sandbox->load(format, file, id, rate, frames, sidechain);
                // Its state goes in before it plays: the job is done only after.
                if (file_read.unreadable || !state) {
                    job->state_refused = true;
                } else if (file_read.found) {
                    try {
                        sandbox->load_state(slot, state->bytes);
                    } catch (const SandboxError&) {
                        // A plugin that refused it may be half changed: a new
                        // instance is certain to hold its defaults.
                        job->state_refused = true;
                        state = std::nullopt;
                        sandbox->unload(slot);
                        slot = sandbox->load(format, file, id, rate, frames, sidechain);
                    }
                }
                // Without them it still plays, with no parameters to set.
                std::vector<PluginParameter> parameters;
                try {
                    parameters = sandbox->parameters(slot);
                } catch (const SandboxError&) {
                    parameters.clear();
                }
                std::vector<std::string> outputs;
                try {
                    outputs = sandbox->outputs(slot);
                } catch (const SandboxError&) {
                    outputs.clear();
                }
                job->result = std::make_shared<HostedPlugin>(sandbox, slot, rate, frames,
                                                             parameters, std::move(outputs),
                                                             sidechain);
                if (state) {
                    job->result->parameters().hold(state->values);
                }
            }
        } catch (const SandboxError&) {
            job->result = nullptr;
        } catch (const std::exception&) {
            job->result = nullptr;
        }
        // One that ended while it loaded a plugin took that one with it, and any
        // that was to follow.
        job->crashed = job->result == nullptr && sandbox != nullptr && sandbox->failed();
        sandbox = nullptr;
        job->done.store(true, std::memory_order_release);
    });
    return job;
}

} // namespace evenflow::engine
