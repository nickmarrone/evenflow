// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/timeline_export.hpp>

#include <evenflow/engine/audio_file_writer.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <variant>

namespace evenflow::engine {
namespace {

// How many samples from tick `from` to tick `to`: those on or after `from` and before `to`.
std::uint64_t frames_between(const TempoMap& song, Tick from, Tick to, double sample_rate)
{
    const double seconds =
        song.seconds_at(static_cast<double>(to)) - song.seconds_at(static_cast<double>(from));
    // A millionth of a sample is the rounding of the sum, not one more sample.
    return static_cast<std::uint64_t>(std::max(1.0, std::ceil(seconds * sample_rate - 1e-6)));
}

} // namespace

TimelineExport::TimelineExport(Project project, ExportSettings settings)
    : project_(std::move(project)), settings_(std::move(settings))
{
    if (settings_.from < 0 || settings_.to <= settings_.from || settings_.sample_rate == 0
        || settings_.block_frames == 0) {
        throw std::invalid_argument("TimelineExport: nothing to render");
    }
    thread_ = std::thread([this] { run(); });
}

TimelineExport::~TimelineExport()
{
    cancel();
    thread_.join();
}

void TimelineExport::run() noexcept
{
    State end = State::failed;
    try {
        end = render();
    } catch (const std::exception& error) {
        failure_ = error.what();
    }
    state_.store(end, std::memory_order_release);
}

std::string TimelineExport::names_of(const std::vector<DeviceId>& devices) const
{
    std::string names;
    for (const Track& track : project_.tracks()) {
        for_each_device(track.devices, [&](const Device& device) {
            const auto* const plugin = std::get_if<PluginDevice>(&device);
            if (plugin != nullptr
                && std::find(devices.begin(), devices.end(), plugin->id) != devices.end()) {
                names += (names.empty() ? "\"" : ", \"") + plugin->name + "\" on \"" + track.name
                         + "\"";
            }
        });
    }
    return names;
}

TimelineExport::State TimelineExport::render()
{
    const auto cancelled = [this] { return cancelled_.load(std::memory_order_relaxed); };
    const std::uint64_t frames = frames_between(project_.tempo_map(), settings_.from,
                                                settings_.to, settings_.sample_rate);
    // First, so that a folder that takes no file is known before anything loads.
    AudioFileWriter file(settings_.file, settings_.sample_rate, frames);

    project_.set_loops(false);
    const auto engine = std::make_unique<Engine>();
    engine->set_render_threads(settings_.render_threads);
    settings_.hosting.offline = true;
    settings_.hosting.wait = settings_.plugin_limit;
    settings_.hosting.loading = PluginLoading::background; // so that it can be cancelled
    engine->plugins().set_hosting(settings_.hosting);
    for (auto& [device, states] : settings_.plugin_states) {
        engine->plugins().start_with(device, std::move(states));
    }

    // Main has the first two channels to itself, and each other output its own.
    std::uint32_t channels = 2;
    for (HardwareOutput& output : settings_.hardware) {
        output.left = channels++;
        if (output.right) {
            output.right = channels++;
        }
    }
    engine->set_outputs({.left = 0, .right = 1}, {}, settings_.hardware);
    engine->transport().set_tempo(project_.tempo());
    engine->transport().set_time_signature(project_.time_signature());

    OfflineRenderer renderer(*engine, {.sample_rate = static_cast<double>(settings_.sample_rate),
                                       .max_block_frames = settings_.block_frames,
                                       .output_channels = channels});
    engine->update(project_);
    while (!engine->wait_for_plugin_loads(std::chrono::milliseconds(50))) {
        if (cancelled()) {
            return State::cancelled;
        }
    }
    state_.store(State::rendering, std::memory_order_release);

    (void)engine->transport().locate(settings_.from);
    (void)engine->transport().play();
    std::uint64_t early = engine->compensated_latency();
    for (std::uint64_t done = 0; done < frames;) {
        if (cancelled()) {
            return State::cancelled;
        }
        const RenderedChannels block = renderer.render(settings_.block_frames);
        while (const std::optional<Problem> problem = engine->pop_problem()) {
            if (problem->kind == ProblemKind::sandbox_late) {
                const std::string names = names_of(engine->plugins().running_now());
                throw std::runtime_error((names.empty() ? std::string("A plugin") : names)
                                         + " crashed or did not answer.");
            }
        }
        const auto skipped = static_cast<std::size_t>(
            std::min<std::uint64_t>(early, settings_.block_frames));
        early -= skipped;
        const auto count = static_cast<std::size_t>(
            std::min<std::uint64_t>(settings_.block_frames - skipped, frames - done));
        file.write(std::span(block[0]).subspan(skipped, count),
                   std::span(block[1]).subspan(skipped, count));
        done += count;
        progress_.store(static_cast<double>(done) / static_cast<double>(frames),
                        std::memory_order_relaxed);
    }
    file.finish();
    return State::done;
}

} // namespace evenflow::engine
