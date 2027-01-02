// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/consolidator.hpp>

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <system_error>
#include <utility>

namespace evenflow::app {

using engine::ClipId;
using engine::TimelineClip;
using engine::TrackId;
using engine::TrackSpan;

Consolidator::Consolidator(ProjectEditor& editor, engine::Engine& engine, TimelineEditor& timeline)
    : editor_(editor), project_(editor.project()), engine_(engine), timeline_(timeline),
      render_(editor, engine)
{
}

std::string Consolidator::begin()
{
    if (running()) {
        return "Clips are being consolidated already.";
    }
    if (editor_.holds_back()) {
        return EditLock::message;
    }
    std::vector<TrackSpan> spans;
    if (const auto& time = timeline_.time()) {
        for (const TrackId track : time->tracks) {
            spans.push_back({.track = track, .from = time->from, .to = time->to});
        }
    } else {
        for (const engine::Track& track : project_.tracks()) {
            if (const auto span = engine::span_of(project_, track.id, timeline_.clips())) {
                spans.push_back(*span);
            }
        }
    }
    std::vector<Part> parts;
    for (const TrackSpan& span : spans) {
        std::vector<TimelineClip> clips = engine::clips_in(project_, span);
        if (clips.empty()) {
            continue;
        }
        const bool audio = clips.front().clip.is_audio();
        for (const TimelineClip& clip : clips) {
            if (audio && clip.clip.audio()->offline()) {
                return "The file of \"" + clip.clip->name + "\" is missing.";
            }
        }
        Part part{.span = span, .before = std::move(clips)};
        if (audio) {
            part.file = new_file(part.before.front().clip->name);
            if (std::ranges::any_of(parts, [&part](const Part& other) {
                    return other.file == part.file;
                })) {
                part.file = new_file(part.before.front().clip->name + " "
                                     + std::to_string(parts.size() + 1));
            }
        }
        parts.push_back(std::move(part));
    }
    if (parts.empty()) {
        return "Select clips on the Timeline, or time over them, to consolidate them.";
    }
    std::vector<RenderQueue::Job> jobs;
    for (const Part& part : parts) {
        if (!part.file.empty()) {
            auto render = engine::render_of(project_, part.span, part.file,
                                            engine_.prepared() ? engine_.device_rate() : 48'000,
                                            engine_.device_block_frames());
            const TrackId track = render.project.tracks().front().id; // its only one
            jobs.push_back({.project = std::move(render.project),
                            .settings = std::move(render.settings),
                            .track = track});
        }
    }
    return render_.begin({.name = "Consolidate",
                          .jobs = std::move(jobs),
                          .still_so = [this, parts, song = project_.tempo_map()] {
                              return still_so(parts, song);
                          },
                          .put = [this, parts] { put(parts); },
                          .done =
                              [this] {
                                  timeline_.clear_selection();
                                  for (const ClipId clip : made_) {
                                      timeline_.select(clip, true);
                                  }
                              },
                          .edited = "The clips were edited meanwhile, and are not consolidated.",
                          .failed = "The clips could not be consolidated: "});
}

std::filesystem::path Consolidator::new_file(const std::string& name) const
{
    const std::filesystem::path media = project_.folder() / "media";
    for (int n = 1;; ++n) {
        const auto file = media / engine::path_from_utf8(
                              engine::as_file_name(name + " consolidated") + (n > 1 ? " " + std::to_string(n) : "")
                              + ".wav");
        std::error_code none;
        if (!std::filesystem::exists(file, none)) {
            return file;
        }
    }
}

bool Consolidator::still_so(const std::vector<Part>& parts, const engine::TempoMap& song) const
{
    return song == project_.tempo_map() && std::ranges::all_of(parts, [this](const Part& part) {
               return std::ranges::any_of(project_.tracks(),
                                          [&part](const engine::Track& track) {
                                              return track.id == part.span.track;
                                          })
                      && engine::clips_in(project_, part.span) == part.before;
           });
}

void Consolidator::put(const std::vector<Part>& parts)
{
    made_.clear();
    for (const Part& part : parts) {
        TimelineClip clip = part.file.empty()
                                ? engine::consolidated_notes(project_, part.span)
                                : engine::consolidated_audio(project_, part.span, part.file);
        project_.clear_timeline(part.span.track, part.span.from, part.span.to);
        made_.push_back(project_.place_clip(part.span.track, std::move(clip), part.span.from));
    }
}

} // namespace evenflow::app
