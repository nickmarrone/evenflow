// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/plugin_host.hpp>

#include <evenflow/engine/ipc.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <mutex>
#include <thread>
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

PluginHost::PluginHost() = default;

PluginHost::~PluginHost()
{
    // The load in progress ends first, so nothing uses the entries or the
    // Sandbox after them.
    loader_.reset();
}

void PluginHost::set_hosting(PluginHosting hosting)
{
    hosting_ = std::move(hosting);
    std::erase_if(entries_, [](const Entry& entry) {
        return entry.plugin == nullptr && entry.job == nullptr;
    });
    const std::lock_guard lock(sandbox_->mutex);
    sandbox_->failed = false;
}

void PluginHost::begin_compile(double sample_rate, std::uint32_t max_frames) noexcept
{
    sample_rate_ = sample_rate;
    max_frames_ = max_frames;
    for (Entry& entry : entries_) {
        entry.used = false;
    }
}

ResolvedPlugin PluginHost::resolve(const PluginDevice& device)
{
    if (sample_rate_ <= 0.0 || max_frames_ == 0) {
        return {}; // the graph is compiled again once the device is known
    }
    for (Entry& entry : entries_) {
        if (entry.id != device.id || entry.plugin_id != device.plugin_id) {
            continue;
        }
        entry.used = true;
        if (entry.job != nullptr) {
            return {.plugin = nullptr, .loading = true};
        }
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
        return {.plugin = entry.plugin, .loading = false};
    }
    Entry entry{.id = device.id, .plugin_id = device.plugin_id, .plugin = nullptr, .job = nullptr,
                .used = true};
    entry.job = start_load(device);
    if (entry.job != nullptr && hosting_.loading == PluginLoading::blocking) {
        // Waits for it here, on this thread.
        while (!entry.job->done.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        entry.plugin = std::move(entry.job->result);
        entry.job = nullptr;
    }
    entries_.push_back(std::move(entry));
    const Entry& added = entries_.back();
    return {.plugin = added.plugin, .loading = added.job != nullptr};
}

bool PluginHost::collect_loads()
{
    bool any = false;
    for (Entry& entry : entries_) {
        if (entry.job != nullptr && entry.job->done.load(std::memory_order_acquire)) {
            entry.plugin = std::move(entry.job->result);
            entry.job = nullptr;
            any = true;
        }
    }
    return any;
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
        if (entry.plugin == nullptr && entry.job == nullptr) {
            devices.push_back(entry.id);
        }
    }
    return devices;
}

std::shared_ptr<PluginHost::LoadJob> PluginHost::start_load(const PluginDevice& device)
{
    const auto installed = std::ranges::find_if(hosting_.plugins, [&](const PluginInfo& plugin) {
        return plugin.format == device.format && plugin.id == device.plugin_id;
    });
    if (installed == hosting_.plugins.end() || device.format != PluginFormat::clap
        || hosting_.sandbox.empty()) {
        return nullptr;
    }
    if (loader_ == nullptr) {
        loader_ = std::make_unique<BackgroundWorker>();
    }
    auto job = std::make_shared<LoadJob>();
    loader_->post([job, cell = sandbox_, executable = hosting_.sandbox, file = installed->file,
                   id = installed->id, rate = sample_rate_, frames = max_frames_] {
        try {
            std::shared_ptr<Sandbox> sandbox;
            {
                const std::lock_guard lock(cell->mutex);
                if (cell->sandbox == nullptr && !cell->failed) {
                    try {
                        cell->sandbox =
                            std::make_shared<Sandbox>(SandboxOptions{.executable = executable});
                    } catch (const SandboxError&) {
                        cell->failed = true;
                    } catch (const ipc::IpcError&) {
                        cell->failed = true;
                    }
                }
                sandbox = cell->sandbox;
            }
            if (sandbox != nullptr) {
                const SandboxSlot slot = sandbox->load_clap(file, id, rate, frames);
                job->result = std::make_shared<HostedPlugin>(sandbox, slot, rate, frames);
            }
        } catch (const SandboxError&) {
            job->result = nullptr;
        } catch (const std::exception&) {
            job->result = nullptr;
        }
        job->done.store(true, std::memory_order_release);
    });
    return job;
}

} // namespace evenflow::engine
