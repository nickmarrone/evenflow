// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/consolidator.hpp>

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <exception>
#include <system_error>
#include <utility>

namespace evenflow::app {

using engine::ClipId;
using engine::TimelineClip;
using engine::TrackId;
using engine::TrackSpan;
using State = engine::TimelineExport::State;

Consolidator::Consolidator(ProjectEditor& editor, engine::Engine& engine, TimelineEditor& timeline)
    : editor_(editor), project_(editor.project()), engine_(engine), timeline_(timeline)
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
    parts_ = std::move(parts);
    next_ = 0;
    song_ = project_.tempo_map();
    try {
        render_next();
    } catch (const std::exception& error) {
        cancel();
        return std::string("The clips could not be consolidated: ") + error.what();
    }
    return render_ ? std::string() : finish();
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

void Consolidator::render_next()
{
    render_.reset();
    while (next_ < parts_.size() && parts_[next_].file.empty()) {
        ++next_;
    }
    if (next_ == parts_.size()) {
        return;
    }
    const Part& part = parts_[next_++];
    engine::make_folders_durably(part.file.parent_path());
    auto render = engine::render_of(project_, part.span, part.file,
                                    engine_.prepared() ? engine_.device_rate() : 48'000,
                                    engine_.device_block_frames());
    render_ = std::make_unique<engine::TimelineExport>(std::move(render.project),
                                                       std::move(render.settings));
}

void Consolidator::cancel()
{
    render_.reset(); // which waits until it has ended
    for (const Part& part : parts_) {
        // No clip has them yet.
        if (std::error_code none; !part.file.empty()) {
            std::filesystem::remove(part.file, none);
        }
    }
    parts_.clear();
}

bool Consolidator::changed() const
{
    return !(song_ == project_.tempo_map())
           || std::ranges::any_of(parts_, [this](const Part& part) {
                  return std::ranges::none_of(project_.tracks(),
                                              [&part](const engine::Track& track) {
                                                  return track.id == part.span.track;
                                              })
                         || engine::clips_in(project_, part.span) != part.before;
              });
}

std::string Consolidator::poll()
{
    if (!running()) {
        return {};
    }
    if (changed()) {
        cancel();
        return "The clips were edited meanwhile, and are not consolidated.";
    }
    if (render_->running()) {
        return {};
    }
    if (render_->state() != State::done) {
        const std::string why = render_->failure();
        cancel();
        return "The clips could not be consolidated: " + why;
    }
    try {
        render_next();
    } catch (const std::exception& error) {
        cancel();
        return std::string("The clips could not be consolidated: ") + error.what();
    }
    return render_ ? std::string() : finish();
}

std::string Consolidator::finish()
{
    std::vector<ClipId> made;
    std::string refused;
    try {
        refused = editor_.edit("Consolidate", [&] {
            for (const Part& part : parts_) {
                TimelineClip clip = part.file.empty()
                                        ? engine::consolidated_notes(project_, part.span)
                                        : engine::consolidated_audio(project_, part.span,
                                                                     part.file);
                project_.clear_timeline(part.span.track, part.span.from, part.span.to);
                made.push_back(
                    project_.place_clip(part.span.track, std::move(clip), part.span.from));
            }
        });
    } catch (const std::exception& error) {
        refused = std::string("The clips could not be consolidated: ") + error.what();
    }
    if (!refused.empty()) {
        cancel();
        return refused;
    }
    parts_.clear();
    timeline_.clear_selection();
    for (const ClipId clip : made) {
        timeline_.select(clip, true);
    }
    return {};
}

} // namespace evenflow::app
