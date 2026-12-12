// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/plugin_host.hpp>

#include <evenflow/engine/ipc.hpp>

#include <algorithm>
#include <atomic>
#include <utility>

namespace evenflow::engine {

namespace {

std::uint64_t next_serial() noexcept
{
    static std::atomic<std::uint64_t> last{0};
    return last.fetch_add(1, std::memory_order_relaxed) + 1;
}

} // namespace

HostedPlugin::HostedPlugin(std::shared_ptr<Sandbox> sandbox, SandboxSlot slot, double sample_rate,
                           std::uint32_t max_frames) noexcept
    : sandbox_(std::move(sandbox)),
      slot_(slot),
      serial_(next_serial()),
      sample_rate_(sample_rate),
      max_frames_(max_frames)
{
}

HostedPlugin::~HostedPlugin()
{
    sandbox_->unload(slot_);
}

void PluginHost::set_hosting(PluginHosting hosting)
{
    hosting_ = std::move(hosting);
    std::erase_if(entries_, [](const Entry& entry) { return entry.plugin == nullptr; });
    sandbox_failed_ = false;
}

void PluginHost::begin_compile(double sample_rate, std::uint32_t max_frames) noexcept
{
    sample_rate_ = sample_rate;
    max_frames_ = max_frames;
    for (Entry& entry : entries_) {
        entry.used = false;
    }
}

std::shared_ptr<HostedPlugin> PluginHost::resolve(const PluginDevice& device)
{
    if (sample_rate_ <= 0.0 || max_frames_ == 0) {
        return nullptr; // the graph is compiled again once the device is known
    }
    for (Entry& entry : entries_) {
        if (entry.id != device.id || entry.plugin_id != device.plugin_id) {
            continue;
        }
        entry.used = true;
        HostedPlugin* plugin = entry.plugin.get();
        if (plugin != nullptr
            && (plugin->sample_rate_ != sample_rate_ || plugin->max_frames_ != max_frames_)) {
            try {
                plugin->sandbox_->activate(plugin->slot_, sample_rate_, max_frames_);
                plugin->sample_rate_ = sample_rate_;
                plugin->max_frames_ = max_frames_;
            } catch (const SandboxError&) {
                entry.plugin = nullptr;
            }
        }
        return entry.plugin;
    }
    entries_.push_back(Entry{
        .id = device.id, .plugin_id = device.plugin_id, .plugin = load(device), .used = true});
    return entries_.back().plugin;
}

void PluginHost::end_compile() noexcept
{
    std::erase_if(entries_, [](const Entry& entry) { return !entry.used; });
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
        if (entry.plugin == nullptr) {
            devices.push_back(entry.id);
        }
    }
    return devices;
}

std::shared_ptr<HostedPlugin> PluginHost::load(const PluginDevice& device)
{
    const auto installed = std::ranges::find_if(hosting_.plugins, [&](const PluginInfo& plugin) {
        return plugin.format == device.format && plugin.id == device.plugin_id;
    });
    if (installed == hosting_.plugins.end() || device.format != PluginFormat::clap
        || hosting_.sandbox.empty()) {
        return nullptr;
    }
    if (sandbox_ == nullptr) {
        if (sandbox_failed_) {
            return nullptr;
        }
        try {
            sandbox_ = std::make_shared<Sandbox>(SandboxOptions{.executable = hosting_.sandbox});
        } catch (const SandboxError&) {
            sandbox_failed_ = true;
            return nullptr;
        } catch (const ipc::IpcError&) {
            sandbox_failed_ = true;
            return nullptr;
        }
    }
    try {
        const SandboxSlot slot =
            sandbox_->load_clap(installed->file, installed->id, sample_rate_, max_frames_);
        return std::make_shared<HostedPlugin>(sandbox_, slot, sample_rate_, max_frames_);
    } catch (const SandboxError&) {
        return nullptr;
    }
}

} // namespace evenflow::engine
