// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/render_queue.hpp>

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/engine.hpp>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <system_error>
#include <utility>

namespace evenflow::app {
namespace {

// In real time a tail is as long as it says (EXP-19), and is waited for.
constexpr double live_tail_seconds = 5.0;

bool is_live(const engine::Project& project, engine::TrackId track)
{
    bool live = false;
    engine::for_each_device(project.track(track).devices, [&live](const engine::Device& device) {
        live = live || engine::sounds_through_hardware(device);
    });
    return live;
}

} // namespace

RenderQueue::RenderQueue(engine::Engine& engine) : engine_(engine) {}

std::string RenderQueue::begin(std::vector<Job> jobs)
{
    const bool live = std::ranges::any_of(
        jobs, [](const Job& job) { return is_live(job.project, job.track); });
    if (live && !engine_.prepared()) {
        return "What sounds through hardware is rendered with the audio device on.";
    }
    failure_.clear();
    jobs_ = std::move(jobs);
    next_ = 0;
    if (live) {
        (void)engine_.stop_all();
        (void)engine_.transport().stop();
    }
    try {
        render_next();
    } catch (const std::exception& error) {
        const std::string why = error.what();
        cancel();
        return why;
    }
    return {};
}

void RenderQueue::set_up(Job& job)
{
    engine::ExportSettings& settings = job.settings;
    settings.hardware = engine_.connections().hardware_outputs;
    settings.hosting = engine_.plugins().hosting();
    for (const engine::Track& track : job.project.tracks()) {
        engine::for_each_device(track.devices, [&](const engine::Device& device) {
            if (const auto* const plugin = std::get_if<engine::PluginDevice>(&device)) {
                settings.plugin_states.emplace(plugin->id,
                                               engine_.plugins().states_to_copy(plugin->id));
            }
        });
    }
    if (is_live(job.project, job.track)) {
        settings.on_device = &engine_;
        if (settings.tail) {
            settings.tail = std::min(*settings.tail, live_tail_seconds);
        }
        (void)engine_.transport().stop();
        (void)engine_.transport().locate(settings.from);
    }
}

void RenderQueue::render_next()
{
    render_.reset();
    if (next_ == jobs_.size()) {
        return;
    }
    Job& job = jobs_[next_++];
    for (const engine::ExportFile& file : job.settings.files) {
        engine::make_folders_durably(file.path.parent_path());
    }
    set_up(job);
    render_ = std::make_unique<engine::TimelineExport>(job.project, job.settings);
}

double RenderQueue::progress() const
{
    if (jobs_.empty()) {
        return 0.0;
    }
    const double done =
        static_cast<double>(next_) - (render_ ? 1.0 - std::clamp(render_->progress(), 0.0, 1.0) : 0.0);
    return std::clamp(done / static_cast<double>(jobs_.size()), 0.0, 1.0);
}

double RenderQueue::progress_of(engine::TrackId track) const
{
    double done = 0.0;
    double all = 0.0;
    for (std::size_t n = 0; n < jobs_.size(); ++n) {
        if (jobs_[n].track == track) {
            all += 1.0;
            done += n + 1 < next_ || (n + 1 == next_ && !render_) ? 1.0
                    : n + 1 == next_ ? std::clamp(render_->progress(), 0.0, 1.0)
                                     : 0.0;
        }
    }
    return all > 0.0 ? done / all : 0.0;
}

engine::TrackId RenderQueue::rendering() const
{
    return next_ > 0 && next_ <= jobs_.size() ? jobs_[next_ - 1].track : engine::TrackId{};
}

RenderQueue::State RenderQueue::poll()
{
    if (!failure_.empty()) {
        return State::failed;
    }
    if (!render_) {
        return State::done;
    }
    if (render_->running()) {
        return State::rendering;
    }
    if (render_->state() != engine::TimelineExport::State::done) {
        failure_ = render_->failure().empty() ? "it was cancelled." : render_->failure();
        return State::failed;
    }
    if (!render_->spoilt().empty()) {
        failure_ = "a dropout spoilt what came back from the hardware.";
        return State::failed;
    }
    try {
        render_next();
    } catch (const std::exception& error) {
        failure_ = error.what();
        return State::failed;
    }
    return render_ ? State::rendering : State::done;
}

void RenderQueue::take()
{
    render_.reset();
    jobs_.clear();
}

void RenderQueue::cancel()
{
    render_.reset();
    for (const Job& job : jobs_) {
        for (const engine::ExportFile& file : job.settings.files) {
            std::error_code none; // no clip has it yet
            std::filesystem::remove(file.path, none);
        }
    }
    jobs_.clear();
}

} // namespace evenflow::app
