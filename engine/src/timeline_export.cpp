// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/timeline_export.hpp>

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

// How long the part is, in samples.
double length_of(const TempoMap& song, Tick from, Tick to, double sample_rate)
{
    return (song.seconds_at(static_cast<double>(to)) - song.seconds_at(static_cast<double>(from)))
           * sample_rate;
}

// The samples of a part of that length are those on its first tick or after, and before its end.
std::uint64_t samples_in(double length)
{
    // A millionth of a sample is the rounding of the sum, not one more sample.
    return static_cast<std::uint64_t>(std::max(1.0, std::ceil(length - 1e-6)));
}

// Below -90 dBFS.
constexpr float quiet = 3.1622776e-5F;

// A file being written: where its sound comes out, and what of it has yet to be written.
struct Output {
    std::unique_ptr<AudioFileWriter> file;
    std::uint32_t left = 0;
    std::uint64_t early = 0; // frames to leave out before the first
    std::vector<float> samples[2];

    void take(const RenderedChannels& block)
    {
        const auto skipped =
            static_cast<std::size_t>(std::min<std::uint64_t>(early, block[left].size()));
        early -= skipped;
        for (std::uint32_t side = 0; side < 2; ++side) {
            const std::vector<float>& from = block[left + side];
            samples[side].insert(samples[side].end(),
                                 from.begin() + static_cast<std::ptrdiff_t>(skipped), from.end());
        }
    }
    void write(std::size_t frames)
    {
        file->write(std::span(samples[0]).first(frames), std::span(samples[1]).first(frames));
        for (std::vector<float>& side : samples) {
            side.erase(side.begin(), side.begin() + static_cast<std::ptrdiff_t>(frames));
        }
    }
};

} // namespace

std::vector<TrackId> tracks_to_export(const Project& project, bool inside_groups)
{
    std::vector<TrackId> found;
    for (const Track& track : project.tracks()) {
        if (inside_groups || !track.group) {
            found.push_back(track.id);
        }
    }
    return found;
}

TimelineExport::TimelineExport(Project project, ExportSettings settings)
    : project_(std::move(project)), settings_(std::move(settings))
{
    if (settings_.files.empty() || settings_.from < 0 || settings_.to <= settings_.from || settings_.sample_rate == 0
        || settings_.block_frames == 0
        || (settings_.as_loop && !LoopRange{settings_.from, settings_.to}.valid())) {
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
    const double length = length_of(project_.tempo_map(), settings_.from, settings_.to,
                                    settings_.sample_rate);
    const std::uint64_t frames =
        settings_.as_loop ? static_cast<std::uint64_t>(std::max(1.0, std::round(length)))
                          : samples_in(length);
    // First, so that a folder that takes no file is known before anything loads.
    std::vector<Output> outputs(settings_.files.size());
    for (std::size_t n = 0; n < outputs.size(); ++n) {
        outputs[n].file = std::make_unique<AudioFileWriter>(settings_.files[n].path,
                                                            settings_.sample_rate, settings_.format,
                                                            static_cast<std::uint32_t>(n));
    }

    project_.set_loops(settings_.as_loop);
    if (settings_.as_loop) {
        project_.set_loop_range({settings_.from, settings_.to});
    }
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
    std::vector<Engine::TrackOutput> tracks;
    for (std::size_t n = 0; n < outputs.size(); ++n) {
        if (const std::optional<TrackId> track = settings_.files[n].track) {
            outputs[n].left = channels;
            tracks.push_back({.track = *track,
                              .left = channels,
                              .right = channels + 1,
                              .before_strip = settings_.files[n].before_strip});
            channels += 2;
        }
    }
    engine->set_track_outputs(std::move(tracks));
    if (!settings_.as_loop) {
        engine->stop_at(settings_.to);
    }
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
    for (std::size_t n = 0; n < outputs.size(); ++n) {
        const std::optional<TrackId> track = settings_.files[n].track;
        outputs[n].early = track ? engine->output_latency(*track) : engine->compensated_latency();
        if (settings_.as_loop) {
            outputs[n].early += samples_in(length); // the first time round is not kept
        }
    }

    const double rate = settings_.sample_rate;
    const std::uint64_t most =
        settings_.tail && !settings_.as_loop
            ? frames + static_cast<std::uint64_t>(std::max(0.0, std::round(*settings_.tail * rate)))
            : frames;
    const auto fade = static_cast<std::uint64_t>(0.01 * rate);
    std::uint64_t still = 0; // for how long all of them have been quiet
    for (std::uint64_t done = 0; done < most;) {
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
        std::uint64_t ready = most - done;
        for (Output& output : outputs) {
            output.take(block);
            ready = std::min<std::uint64_t>(ready, output.samples[0].size());
        }
        std::size_t count = 0;
        for (; count < ready; ++count, ++done) {
            if (done < frames) {
                continue;
            }
            if (still >= settings_.sample_rate) {
                break; // nothing sounds any more
            }
            const bool sounds = std::ranges::any_of(outputs, [count](const Output& output) {
                return std::abs(output.samples[0][count]) >= quiet
                       || std::abs(output.samples[1][count]) >= quiet;
            });
            still = sounds ? 0 : still + 1;
            if (most - done <= fade) {
                // It still sounds where it has to end.
                const float part = static_cast<float>(most - done - 1) / static_cast<float>(fade);
                for (Output& output : outputs) {
                    output.samples[0][count] *= part;
                    output.samples[1][count] *= part;
                }
            }
        }
        for (Output& output : outputs) {
            output.write(count);
        }
        progress_.store(std::min(1.0, static_cast<double>(done) / static_cast<double>(frames)),
                        std::memory_order_relaxed);
        if (count < ready) {
            break;
        }
    }
    // All of them before the first is in its place.
    for (Output& output : outputs) {
        output.file->complete();
    }
    for (Output& output : outputs) {
        output.file->finish();
        written_.push_back({.clipped = output.file->clipped(),
                            .peak = output.file->peak(),
                            .frames = output.file->frames()});
    }
    return State::done;
}

} // namespace evenflow::engine
