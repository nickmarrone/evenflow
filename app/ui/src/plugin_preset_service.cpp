// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/plugin_preset_service.hpp>

#include "background_job.hpp"

#include <algorithm>
#include <exception>
#include <iterator>
#include <tuple>
#include <utility>

namespace evenflow::app {

struct PluginPresetService::Job {
    BackgroundJob<Result> job;
};

namespace {

PluginPresetService::Result find(PluginPresetService::Setup setup,
                                 const std::atomic<bool>& cancel) noexcept
{
    PluginPresetService::Result result;
    try {
        setup.options.cancel = &cancel;
        result.presets = engine::find_vst3_presets(setup.vst3_folders, &cancel);
        for (const std::filesystem::path& file : setup.clap_files) {
            if (cancel) {
                break;
            }
            engine::PresetScan scan = engine::ask_for_presets(file, setup.options);
            if (scan.failure) {
                result.failures.push_back(std::move(*scan.failure));
            }
            std::ranges::move(scan.presets, std::back_inserter(result.presets));
        }
        std::ranges::stable_sort(result.presets, {}, [](const engine::PluginPreset& each) {
            return std::tie(each.format, each.plugin, each.name);
        });
    } catch (const std::exception&) {
        // Out of memory: what was found until then is there.
    }
    return result;
}

} // namespace

PluginPresetService::PluginPresetService() : job_(std::make_unique<Job>()) {}
PluginPresetService::~PluginPresetService() = default;

void PluginPresetService::start(Setup setup)
{
    job_->job.start(
        [setup = std::move(setup)](const std::atomic<bool>& cancel) mutable {
            return find(std::move(setup), cancel);
        },
        {});
}

bool PluginPresetService::busy() const noexcept
{
    return job_->job.busy();
}

std::optional<PluginPresetService::Result> PluginPresetService::take_result()
{
    return job_->job.take();
}

} // namespace evenflow::app
