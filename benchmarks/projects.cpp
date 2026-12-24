// SPDX-License-Identifier: AGPL-3.0-or-later

#include "projects.hpp"

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/stretch.hpp>

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace evenflow::benchmark {

engine::Project project_in(const WorkFolder& folder)
{
    return engine::Project(
        folder.path() / "project", engine::Project::default_scene_count,
        {.cache = std::make_shared<engine::DecodeCache>(folder.path() / "cache")});
}

std::vector<engine::TrackId> add_loops(engine::Project& project, const WorkFolder& folder,
                                       std::size_t count, JobProgress& progress)
{
    std::vector<engine::TrackId> tracks;
    for (std::size_t t = 0; t < count; ++t) {
        const double bpm = 90.5 + static_cast<double>(t);
        const auto file = folder.path() / ("loop" + std::to_string(t) + ".wav");
        test::write_file(file, loop_file(t % 2 == 0 ? 48000 : 44100, bpm, 16,
                                         static_cast<unsigned>(t)));
        const engine::TrackId track = tracks.emplace_back(project.add_audio_track("Loop"));
        project.set_track_volume(track, -24.0);
        (void)project.import_audio_clip(track, 0, file, true);
        project.set_clip_stretch_mode(project.clip_at(track, 0), engine::StretchMode::high_quality);
        progress.update(0.2 * static_cast<double>(t) / static_cast<double>(count));
    }
    return tracks;
}

std::vector<engine::TrackId> add_grouped_loops(engine::Project& project, const WorkFolder& folder,
                                               const Options& options, JobProgress& progress,
                                               std::size_t count)
{
    using engine::EffectDevice;
    using engine::EffectKind;
    std::vector<engine::TrackId> returns;
    for (const EffectKind effect :
         {EffectKind::reverb, EffectKind::delay, EffectKind::reverb, EffectKind::delay}) {
        returns.push_back(project.add_return("Return"));
        (void)project.add_device(returns.back(), EffectDevice::of(effect));
    }
    auto tracks = add_loops(project, folder, options.brief ? 4 : count, progress);
    const std::size_t in_a_group = options.brief ? 2 : 8;
    for (const engine::TrackId track : tracks) {
        (void)project.add_device(track, working_eq());
        (void)project.add_device(track, working_compressor());
        for (const engine::TrackId to : returns) {
            project.set_send_level(track, to, -18.0);
        }
    }
    for (std::size_t first = 0; first < tracks.size(); first += in_a_group) {
        const auto begin = tracks.begin() + static_cast<std::ptrdiff_t>(first);
        (void)project.group_tracks({begin, begin + static_cast<std::ptrdiff_t>(in_a_group)},
                                   "Group");
    }
    return tracks;
}

void write_projects(const std::filesystem::path& folder, const Options& options,
                    JobProgress& progress)
{
    const WorkFolder files(options.folder);
    for (const bool grouped : {false, true}) {
        engine::Project project(folder / (grouped ? "grouped-mix" : "stretched-tracks"));
        if (grouped) {
            (void)add_grouped_loops(project, files, options, progress);
        } else {
            (void)add_loops(project, files, options.brief ? 4 : 64, progress);
        }
        engine::save_project(project);
    }
}

void lay_out(engine::Project& project, const std::vector<engine::TrackId>& tracks,
             engine::Tick bars)
{
    for (const engine::TrackId track : tracks) {
        engine::TimelineClip placed = project.as_on_timeline(project.clip_at(track, 0));
        if (!placed.loops()) {
            throw std::runtime_error("the clip does not loop");
        }
        placed.length = bars * bar;
        (void)project.place_clip(track, std::move(placed), 0);
    }
}

Song add_song(engine::Project& project, const WorkFolder& folder, std::size_t points,
              const Options& options, JobProgress& progress)
{
    const std::vector<engine::TrackId> returns{project.add_return("One"),
                                               project.add_return("Two")};
    Song song;
    song.tracks = add_loops(project, folder, options.brief ? 4 : 64, progress);
    song.bars = options.brief ? 4 : 32;
    const std::size_t in_a_lane = points / (4 * song.tracks.size()) + 1;
    const engine::Tick step =
        std::max<engine::Tick>(song.bars * bar / static_cast<engine::Tick>(in_a_lane), 1);
    const auto lane = [&](const engine::ModulationDestination& to, double low, double high) {
        engine::AutomationPoints curve;
        for (std::size_t n = 0; n < in_a_lane; ++n) {
            curve.push_back({.tick = static_cast<engine::Tick>(n) * step,
                             .value = n % 2 == 0 ? low : high});
        }
        song.points += curve.size();
        project.set_automation(to, std::move(curve));
    };
    for (const engine::TrackId track : song.tracks) {
        const engine::TimelineClip whole = project.as_on_timeline(project.clip_at(track, 0));
        for (engine::Tick at = 0; at < song.bars; ++at) {
            engine::TimelineClip placed = whole;
            placed.length = bar;
            song.clips.push_back(project.place_clip(track, std::move(placed), at * bar));
        }
        lane(engine::TrackVolumeDestination{track}, -30.0, -24.0);
        lane(engine::TrackPanDestination{track}, -0.5, 0.5);
        for (const engine::TrackId to : returns) {
            lane(engine::SendLevelDestination{track, to}, -18.0, -18.0);
        }
    }
    return song;
}

} // namespace evenflow::benchmark
