// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/render_queue.hpp>

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <system_error>
#include <utility>

namespace evenflow::app {
namespace {

// In real time a tail is as long as it says (EXP-19), and is waited for.
constexpr double live_tail_seconds = 5.0;

// Each has the sounds and plugins of its track for itself, which takes memory.
constexpr std::size_t most_at_once = 16;
constexpr std::size_t most_beside = 8; // a song that plays
// While a song plays, this part of what it leaves free is used: two threads of one core take
// from each other, and so do all from the memory.
constexpr double share_beside = 0.25;
constexpr double rests_below = 0.05; // the load
// Above this load even one is too much at times, and rests more the higher it is.
constexpr double much = 0.7;
constexpr double rest_at_full = 9.0; // times as long as it works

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
    settings.render_threads = 1; // it is one track, and the others need theirs
    if (is_live(job.project, job.track)) {
        settings.on_device = &engine_;
        if (settings.tail) {
            settings.tail = std::min(*settings.tail, live_tail_seconds);
        }
        (void)engine_.transport().stop();
        (void)engine_.transport().locate(settings.from);
    }
}

double RenderQueue::load_now() const
{
    return engine_.prepared() ? engine_.performance().cpu_load() : 0.0;
}

bool RenderQueue::has_room() const
{
    if (renders_.empty()) {
        return true;
    }
    const auto live = [this](std::size_t n) { return is_live(jobs_[n].project, jobs_[n].track); };
    if (live(next_) || live(renders_.front().job)) {
        return false;
    }
    // What is rendered here slows down what plays, and so counts in its load too.
    const double load = load_now();
    const bool alone = load < rests_below;
    const double free = static_cast<double>(engine::default_render_threads())
                        * std::max(0.0, 1.0 - load) * (alone ? 1.0 : share_beside);
    return renders_.size()
           < std::min(alone ? most_at_once : most_beside, static_cast<std::size_t>(free));
}

void RenderQueue::render_next()
{
    Job& job = jobs_[next_];
    for (const engine::ExportFile& file : job.settings.files) {
        engine::make_folders_durably(file.path.parent_path());
    }
    set_up(job);
    renders_.push_back(
        {.job = next_, .now = std::make_unique<engine::TimelineExport>(job.project, job.settings)});
    ++next_;
}

double RenderQueue::progress() const
{
    if (jobs_.empty()) {
        return 0.0;
    }
    auto done = static_cast<double>(next_);
    for (const Render& each : renders_) {
        done -= 1.0 - std::clamp(each.now->progress(), 0.0, 1.0);
    }
    return std::clamp(done / static_cast<double>(jobs_.size()), 0.0, 1.0);
}

double RenderQueue::progress_of(engine::TrackId track) const
{
    double done = 0.0;
    double all = 0.0;
    for (std::size_t n = 0; n < jobs_.size(); ++n) {
        if (jobs_[n].track == track) {
            const auto render = std::ranges::find(renders_, n, &Render::job);
            all += 1.0;
            done += render != renders_.end() ? std::clamp(render->now->progress(), 0.0, 1.0)
                    : n < next_              ? 1.0
                                             : 0.0;
        }
    }
    return all > 0.0 ? done / all : 0.0;
}

engine::TrackId RenderQueue::rendering() const
{
    return renders_.empty() ? engine::TrackId{} : jobs_[renders_.front().job].track;
}

RenderQueue::State RenderQueue::poll()
{
    if (!failure_.empty()) {
        return State::failed;
    }
    for (auto each = renders_.begin(); each != renders_.end();) {
        const engine::TimelineExport& render = *each->now;
        if (render.running()) {
            ++each;
            continue;
        }
        if (render.state() != engine::TimelineExport::State::done) {
            failure_ = render.failure().empty() ? "it was cancelled." : render.failure();
            return State::failed;
        }
        if (!render.spoilt().empty()) {
            failure_ = "a dropout spoilt what came back from the hardware.";
            return State::failed;
        }
        each = renders_.erase(each);
    }
    // With the transport stopped there is no song to hold up, and a track may be frozen because
    // the machine cannot play it.
    const double load = engine_.transport().state().playing ? load_now() : 0.0;
    for (const Render& each : renders_) {
        each.now->rest(std::clamp((load - much) / (1.0 - much), 0.0, 1.0) * rest_at_full);
    }
    // One with each call, so that the window does not wait for many to begin.
    if (next_ < jobs_.size() && has_room()) {
        try {
            render_next();
        } catch (const std::exception& error) {
            failure_ = error.what();
            return State::failed;
        }
    }
    return renders_.empty() ? State::done : State::rendering;
}

void RenderQueue::take()
{
    renders_.clear();
    jobs_.clear();
}

void RenderQueue::cancel()
{
    for (const Render& each : renders_) {
        each.now->cancel(); // all of them, before any is waited for
    }
    renders_.clear();
    for (const Job& job : jobs_) {
        for (const engine::ExportFile& file : job.settings.files) {
            std::error_code none; // no clip has it yet
            std::filesystem::remove(file.path, none);
        }
    }
    jobs_.clear();
}

} // namespace evenflow::app
