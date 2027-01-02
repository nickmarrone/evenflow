// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/timeline_editor.hpp>

#include <evenflow/engine/stretch.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <limits>

namespace evenflow::app {
namespace {

using engine::ClipId;
using engine::Tick;
using engine::TimelineClip;
using engine::TrackId;

// So near a dragged edge is drawn to another one, in points.
constexpr double pull = 6.0;

} // namespace

TimelineEditor::TimelineEditor(ProjectEditor& editor, GridModel& grid, TimelineModel& timeline)
    : editor_(editor), project_(editor.project()), grid_(grid), timeline_(timeline),
      clips_(grid.timeline_clips())
{
}

// ---- Selecting ---------------------------------------------------------------------------

const std::vector<ClipId>& TimelineEditor::clips()
{
    std::erase_if(clips_, [this](ClipId clip) { return find(clip) == nullptr; });
    return clips_;
}

const std::optional<TimelineEditor::TimeSelection>& TimelineEditor::time()
{
    if (time_) {
        std::erase_if(time_->tracks,
                      [this](TrackId track) { return !grid_.track_position(track); });
        if (time_->tracks.empty()) {
            time_.reset();
        }
    }
    return time_;
}

bool TimelineEditor::anything_selected()
{
    return time().has_value() || !clips().empty();
}

bool TimelineEditor::is_selected(ClipId clip) const
{
    return std::ranges::find(clips_, clip) != clips_.end();
}

void TimelineEditor::select(ClipId clip, bool toggled)
{
    time_.reset();
    if (!toggled) {
        clips_ = {clip};
    } else if (std::erase(clips_, clip) == 0) {
        clips_.push_back(clip);
    }
    show_selected();
}

void TimelineEditor::show_selected()
{
    if (clips_.empty() || grid_.selection().kind == GridModel::Selection::Kind::track) {
        return;
    }
    if (const auto place = project_.find_clip(clips_.back())) {
        const auto clips = clips_;
        grid_.select_track(*grid_.track_position(place->track)); // which lets go of them
        clips_ = clips;
    }
}

void TimelineEditor::select_up_to(ClipId clip)
{
    const auto to = project_.find_clip(clip);
    const auto from = clips().empty() ? std::nullopt : project_.find_clip(clips_.back());
    if (!to || !from || to->timeline == nullptr || from->timeline == nullptr) {
        select(clip);
        return;
    }
    const ClipId last = clips_.back();
    const auto all = tracks();
    auto first_track = std::ranges::find(all, from->track);
    auto last_track = std::ranges::find(all, to->track);
    if (last_track < first_track) {
        std::swap(first_track, last_track);
    }
    const Tick begin = std::min(from->timeline->position, to->timeline->position);
    const Tick end = std::max(from->timeline->position, to->timeline->position);
    for (auto track = first_track; track != all.end() && track <= last_track; ++track) {
        for (const TimelineClip& one : project_.track(*track).timeline) {
            if (one.position >= begin && one.position <= end && !is_selected(one.id())) {
                clips_.push_back(one.id());
            }
        }
    }
    // The next goes on from the same one.
    std::erase(clips_, last);
    clips_.push_back(last);
}

void TimelineEditor::select_within(Tick from, Tick to, std::size_t row, std::size_t other_row,
                                   bool added)
{
    time_.reset();
    if (!added) {
        clips_.clear();
    }
    for (const TrackId track : tracks_in(row, other_row)) {
        for (const TimelineClip& one : project_.track(track).timeline) {
            if (one.position < to && end_of(one) > from && !is_selected(one.id())) {
                clips_.push_back(one.id());
            }
        }
    }
    show_selected();
}

bool TimelineEditor::select_all()
{
    std::vector<ClipId> all;
    for (const engine::Track& track : project_.tracks()) {
        for (const TimelineClip& clip : track.timeline) {
            all.push_back(clip.id());
        }
    }
    if (all.empty()) {
        return false;
    }
    time_.reset();
    // The one that was shown stays so.
    if (!clips().empty()) {
        std::erase(all, clips_.back());
        all.push_back(clips_.back());
    }
    clips_ = std::move(all);
    show_selected();
    return true;
}

void TimelineEditor::select_time(Tick from, Tick to, std::size_t row, std::size_t other_row)
{
    clips_.clear();
    time_.reset();
    if (from > to) {
        std::swap(from, to);
    }
    from = std::max<Tick>(from, 0);
    auto over = tracks_in(row, other_row);
    if (from < to && !over.empty()) {
        time_ = TimeSelection{from, to, std::move(over)};
    }
}

void TimelineEditor::clear_selection()
{
    clips_.clear();
    time_.reset();
}

// ---- Snapping ----------------------------------------------------------------------------

std::vector<std::pair<Tick, std::string>> TimelineEditor::steps() const
{
    const Tick bar = project_.time_signature().ticks_per_bar();
    std::vector<std::pair<Tick, std::string>> steps{
        {8 * bar, "8 bars"}, {4 * bar, "4 bars"}, {2 * bar, "2 bars"}, {bar, "1 bar"}};
    for (int part = 2; part <= 64; part *= 2) {
        const Tick straight = 4 * engine::ticks_per_quarter_note / part;
        const std::string name = "1/" + std::to_string(part);
        steps.emplace_back(straight, name);
        steps.emplace_back(straight * 2 / 3, name + " T");
    }
    return steps;
}

Tick TimelineEditor::step(const timeline_layout::Sight& sight) const
{
    if (step_) {
        if (const auto all = steps(); *step_ < all.size()) {
            return all[*step_].first;
        }
    }
    return timeline_layout::finest_step(
        sight, project_.tempo_map().meter_at(static_cast<Tick>(sight.first)).signature);
}

std::optional<Tick> TimelineEditor::near(Tick tick, const std::vector<ClipId>& but,
                                         const timeline_layout::Sight& sight) const
{
    const auto reach = static_cast<Tick>(sight.ticks_in(pull));
    std::optional<Tick> best;
    const auto offer = [&](Tick to) {
        if (std::abs(to - tick) <= reach
            && (!best || std::abs(to - tick) < std::abs(*best - tick))) {
            best = to;
        }
    };
    for (const TrackId track : tracks()) {
        for (const TimelineClip& one : project_.track(track).timeline) {
            if (std::ranges::find(but, one.id()) == but.end()) {
                offer(one.position);
                offer(end_of(one));
            }
        }
    }
    offer(timeline_.now().position);
    offer(timeline_.loop_range().start);
    offer(timeline_.loop_range().end);
    return best;
}

Tick TimelineEditor::snapped(Tick tick, const timeline_layout::Sight& sight) const
{
    const Tick line = to_line(tick, sight);
    const auto edge = near(tick, {}, sight);
    return edge && std::abs(*edge - tick) < std::abs(line - tick) ? *edge : line;
}

Tick TimelineEditor::to_line(Tick tick, const timeline_layout::Sight& sight) const
{
    return timeline_layout::to_line(tick, step(sight), project_.tempo_map());
}

Tick TimelineEditor::snapped_move(Tick by, const std::vector<Tick>& edges,
                                  const std::vector<ClipId>& moved,
                                  const timeline_layout::Sight& sight, bool to_lines) const
{
    const Tick grid = step(sight);
    Tick best = 0;
    Tick least = std::numeric_limits<Tick>::max();
    const auto offer = [&](Tick to) {
        if (std::abs(to - by) < least) {
            least = std::abs(to - by);
            best = to;
        }
    };
    const auto rounded = [grid](Tick tick) {
        const Tick half = tick < 0 ? -grid / 2 : grid / 2;
        return (tick + half) / grid * grid;
    };
    if (to_lines) {
        offer(timeline_layout::to_line(edges.front() + by, grid, project_.tempo_map())
              - edges.front());
    } else {
        offer(rounded(by)); // each keeps its offset from the lines
    }
    for (const Tick edge : edges) {
        if (const auto to = near(edge + by, moved, sight)) {
            offer(*to - edge);
        }
    }
    return best;
}

// ---- Dragging ----------------------------------------------------------------------------

void TimelineEditor::begin_drag(ClipId clip, Grip grip, Tick at)
{
    if (find(clip) == nullptr || grid_.held_back()) {
        return;
    }
    if (!is_selected(clip)) {
        select(clip);
    }
    drag_ = Drag{.grip = grip, .held = clip, .clips = clips(), .at = at};
}

void TimelineEditor::drag(Tick to, int rows, bool copy, bool free,
                          const timeline_layout::Sight& sight)
{
    if (!drag_) {
        return;
    }
    // An edit elsewhere may have taken some of them.
    std::erase_if(drag_->clips, [this](ClipId clip) { return find(clip) == nullptr; });
    const TimelineClip* const held = find(drag_->held);
    if (held == nullptr) {
        drag_.reset();
        return;
    }
    Tick by = to - drag_->at;
    const Tick start = held->position;
    const Tick end = end_of(*held);
    switch (drag_->grip) {
    case Grip::move: {
        if (!free) {
            by = snapped_move(by, {start, end}, copy ? std::vector<ClipId>{} : drag_->clips, sight,
                              false);
        }
        for (const ClipId clip : drag_->clips) {
            by = std::max(by, -find(clip)->position); // none before tick 0
        }
        drag_->rows = rows_for(drag_->clips, rows);
        drag_->copy = copy;
        break;
    }
    case Grip::start:
    case Grip::end:
        if (!free) {
            by = snapped_move(by, {drag_->grip == Grip::start ? start : end}, drag_->clips, sight,
                              true);
        }
        break;
    case Grip::slip:
        if (!free) {
            const Tick grid = step(sight);
            by = (by + (by < 0 ? -grid / 2 : grid / 2)) / grid * grid;
        }
        break;
    }
    drag_->by = by;
}

std::vector<TimelineEditor::Ghost> TimelineEditor::ghosts() const
{
    std::vector<Ghost> ghosts;
    if (!drag_) {
        return ghosts;
    }
    if (drag_->grip == Grip::move) {
        for (const auto& move : moves(drag_->clips, drag_->by, drag_->rows)) {
            const TimelineClip* const clip = find(move.clip);
            ghosts.push_back({.clip = move.clip,
                              .track = move.track,
                              .start = move.position,
                              .end = move.position + end_of(*clip) - clip->position,
                              .from = project_.find_clip(move.clip)->track,
                              .from_start = clip->position,
                              .slid = move.position - clip->position});
        }
        return ghosts;
    }
    for (const ClipId one : drag_->clips) {
        const auto place = project_.find_clip(one);
        if (!place || place->timeline == nullptr) {
            continue;
        }
        const TimelineClip& clip = *place->timeline;
        Tick start = clip.position;
        Tick end = end_of(clip);
        Tick slid = 0;
        if (drag_->grip == Grip::slip) {
            slid = slides(clip, drag_->by);
        } else {
            // As far as Project::trim_clip() would let it.
            const engine::ClipReach reach = engine::reach_of(clip, project_.tempo_map());
            const auto& timeline = project_.track(place->track).timeline;
            const auto at = std::ranges::find(timeline, one, &TimelineClip::id);
            if (drag_->grip == Grip::start) {
                const Tick before = at == timeline.begin() ? 0 : end_of(*std::prev(at));
                start = std::clamp(start + drag_->by,
                                   std::max(reach.first, std::min(before, clip.position)),
                                   end - 1);
            } else {
                const Tick after = std::next(at) == timeline.end()
                                       ? reach.last
                                       : std::min(reach.last, std::next(at)->position);
                end = std::clamp(end + drag_->by, start + 1, std::max(after, start + 1));
            }
        }
        ghosts.push_back({.clip = one,
                          .track = place->track,
                          .start = start,
                          .end = end,
                          .from = place->track,
                          .from_start = clip.position,
                          .slid = slid});
    }
    return ghosts;
}

std::string TimelineEditor::finish_drag()
{
    if (!drag_) {
        return {};
    }
    const std::vector<Ghost> land = ghosts();
    const Drag drag = std::move(*drag_);
    drag_.reset();
    if (drag.by == 0 && drag.rows == 0 && !drag.copy) {
        return {};
    }
    switch (drag.grip) {
    case Grip::move: {
        const auto to = moves(drag.clips, drag.by, drag.rows);
        std::vector<ClipId> moved;
        std::string refused = editor_.edit(
            drag.copy ? "Copy Clip" : "Move Clip",
            [&] { moved = carry(to, drag.copy); });
        if (!moved.empty()) {
            clips_ = std::move(moved);
        }
        return refused;
    }
    case Grip::start:
    case Grip::end:
        return editor_.edit("Trim Clip", [&] {
            for (const Ghost& one : land) {
                project_.trim_clip(one.clip, one.start, one.end);
            }
        });
    case Grip::slip:
        return editor_.edit("Slide Clip", [&] {
            for (const ClipId clip : drag.clips) {
                project_.slip_clip(clip, drag.by);
            }
        });
    }
    return {};
}

// ---- Automation ----------------------------------------------------------------------------

engine::DestinationSurroundings TimelineEditor::around() const
{
    return around_ ? around_() : engine::DestinationSurroundings{};
}

void TimelineEditor::put_parts(const std::vector<engine::LanePart>& parts, TrackId from,
                               TrackId to, Tick start, Tick end)
{
    for (const engine::LanePart& part : parts) {
        const auto destination =
            from == to ? std::optional(part.destination) : engine::on_track(part.destination, to);
        if (destination) {
            engine::put_automation(project_, around(), *destination, start, end, part.points);
        }
    }
}

std::vector<ClipId> TimelineEditor::carry(const std::vector<engine::Project::ClipMove>& moves,
                                          bool copy)
{
    struct Taken {
        TrackId from;
        Tick start = 0;
        Tick end = 0;
        std::vector<engine::LanePart> parts;
    };
    std::vector<Taken> taken;
    if (follows_) {
        for (const auto& move : moves) {
            const TrackId from = project_.find_clip(move.clip)->track;
            const TimelineClip& clip = *find(move.clip);
            taken.push_back({from, clip.position, end_of(clip),
                             engine::automation_of(project_, around(), from, clip.position,
                                                   end_of(clip))});
        }
    }
    auto moved = project_.move_clips(moves, copy);
    if (!copy) {
        for (std::size_t n = 0; n < taken.size(); ++n) {
            const Taken& one = taken[n];
            for (const engine::LanePart& part : one.parts) {
                // What does not go along stays where it was.
                if (moves[n].track == one.from || engine::on_track(part.destination, one.from)) {
                    engine::put_automation(project_, around(), part.destination, one.start,
                                           one.end, {});
                }
            }
        }
    }
    for (std::size_t n = 0; n < taken.size(); ++n) {
        put_parts(taken[n].parts, taken[n].from, moves[n].track, moves[n].position,
                  moves[n].position + taken[n].end - taken[n].start);
    }
    return moved;
}

bool TimelineEditor::takes(const engine::ModulationDestination& lane) const
{
    return follows_ || (is_open_ && is_open_(lane));
}

// ---- Fades ---------------------------------------------------------------------------------

void TimelineEditor::begin_fade(ClipId clip, bool at_end)
{
    const TimelineClip* const there = find(clip);
    if (there != nullptr && there->clip.audio() && !grid_.held_back()) {
        const engine::Fade& fade = at_end ? there->fade_out : there->fade_in;
        fade_ = HeldFade{.clip = clip,
                         .at_end = at_end,
                         .ticks = static_cast<double>(fade.length) / fade_units_per_tick(*there)};
    }
}

double TimelineEditor::fade_units_per_tick(const TimelineClip& clip) const
{
    if (clip.by_ticks()) {
        return 1.0;
    }
    const engine::AudioClip& audio = *clip.clip.audio();
    return engine::frames_per_tick(audio.offline() ? 48'000 : audio.audio->sample_rate(),
                                   project_.tempo_map().tempo_at(clip.position));
}

void TimelineEditor::drag_fade(Tick to, bool free, const timeline_layout::Sight& sight)
{
    const TimelineClip* const clip = fade_ ? find(fade_->clip) : nullptr;
    if (clip == nullptr || !clip->clip.audio()) {
        fade_.reset(); // an edit elsewhere took it
        return;
    }
    const double per_tick = fade_units_per_tick(*clip);
    const std::int64_t other = fade_->at_end ? clip->fade_in.length : clip->fade_out.length;
    if (!free) {
        to = snapped(to, sight);
    }
    fade_->ticks = std::clamp(
        static_cast<double>(fade_->at_end ? end_of(*clip) - to : to - clip->position), 0.0,
        static_cast<double>(clip->plays_for() - other) / per_tick);
}

std::string TimelineEditor::finish_fade()
{
    const auto held = std::exchange(fade_, std::nullopt);
    const TimelineClip* const clip = held ? find(held->clip) : nullptr;
    if (clip == nullptr || !clip->clip.audio()) {
        return {};
    }
    engine::Fade fade = held->at_end ? clip->fade_out : clip->fade_in;
    const std::int64_t length = std::llround(held->ticks * fade_units_per_tick(*clip));
    if (length == fade.length) {
        return {};
    }
    fade.length = length;
    return editor_.edit(held->at_end ? "Change Fade Out" : "Change Fade In", [&] {
        held->at_end ? project_.set_clip_fade_out(held->clip, fade)
                     : project_.set_clip_fade_in(held->clip, fade);
    });
}

std::string TimelineEditor::crossfade()
{
    std::vector<ClipId> cuts; // the clips before them
    bool all = true;
    const bool one = clips().size() == 1;
    for (const TrackId track : tracks()) {
        const auto& timeline = project_.track(track).timeline;
        for (std::size_t n = 0; n + 1 < timeline.size(); ++n) {
            const TimelineClip& clip = timeline[n];
            const TimelineClip& next = timeline[n + 1];
            if (clip.clip.audio() && is_selected(clip.id()) && (one || is_selected(next.id()))
                && engine::clips_touch(clip, next, project_.tempo_map())) {
                cuts.push_back(clip.id());
                all = all && clip.crossfade.has_value();
            }
        }
    }
    if (cuts.empty()) {
        return "Select audio clips that touch to crossfade them.";
    }
    return editor_.edit(all ? "Remove Crossfade" : "Crossfade", [&] {
        for (const ClipId cut : cuts) {
            if (all) {
                project_.set_crossfade(cut, std::nullopt);
            } else if (!find(cut)->crossfade) {
                project_.set_crossfade(
                    cut, engine::Crossfade{.length = project_.time_signature().ticks_per_beat()});
            }
        }
    });
}

std::string TimelineEditor::reverse()
{
    std::vector<ClipId> turned;
    for (const ClipId id : clips()) {
        if (const TimelineClip* const clip = find(id);
            clip != nullptr && clip->clip.audio() && !clip->clip.audio()->offline()) {
            turned.push_back(id);
        }
    }
    if (turned.empty()) {
        return "Select audio clips to reverse them.";
    }
    return editor_.edit("Reverse Clip", [&] {
        for (const ClipId clip : turned) {
            project_.reverse_clip(clip);
        }
    });
}

bool TimelineEditor::can_dismiss_gaps() const
{
    return std::ranges::any_of(clips_, [this](ClipId id) {
        const TimelineClip* const clip = find(id);
        return clip != nullptr && clip->clip.audio() && !clip->clip.audio()->gaps.empty();
    });
}

std::string TimelineEditor::dismiss_gaps()
{
    if (!can_dismiss_gaps()) {
        return "Select a clip with the mark of a dropout to dismiss it.";
    }
    return editor_.edit("Dismiss Dropout Marks", [&] {
        for (const ClipId id : clips()) {
            if (const TimelineClip* const clip = find(id);
                clip != nullptr && clip->clip.audio() && !clip->clip.audio()->gaps.empty()) {
                project_.dismiss_gaps(id);
            }
        }
    });
}

std::string TimelineEditor::take_tempo()
{
    const TimelineClip* const clip = clips().size() == 1 ? find(clips().front()) : nullptr;
    if (clip == nullptr) {
        return "Select one audio clip to take its tempo.";
    }
    engine::TakenTempo taken = engine::tempo_taken_from(*clip, project_.tempo_map());
    if (!taken.refusal.empty()) {
        return taken.refusal;
    }
    return editor_.edit("Take Tempo from Clip",
                        [&] { project_.set_tempo_changes(std::move(taken.changes)); });
}

// ---- Keys and commands -------------------------------------------------------------------

std::string TimelineEditor::move_by(int steps, int rows, const timeline_layout::Sight& sight)
{
    if (clips().empty()) {
        return {};
    }
    Tick by = steps * step(sight);
    for (const ClipId clip : clips_) {
        by = std::max(by, -find(clip)->position);
    }
    // Over the rows between to the next of the kind.
    const int down = rows < 0 ? -1 : 1;
    const auto most = static_cast<int>(timeline_.rows().size());
    int to_row = rows;
    while (std::abs(to_row) < most && rows_for(clips_, to_row) != to_row) {
        to_row += down;
    }
    rows = rows != 0 && std::abs(to_row) < most ? to_row : 0;
    if (by == 0 && rows == 0) {
        return {};
    }
    const auto to = moves(clips_, by, rows);
    return editor_.edit("Move Clip", [&] { (void)carry(to, false); });
}

std::string TimelineEditor::change_by(Grip grip, int steps, const timeline_layout::Sight& sight)
{
    if (clips().empty() || dragging()) {
        return {};
    }
    const TimelineClip& last = *find(clips_.back());
    const Tick at = grip == Grip::end ? end_of(last) : last.position;
    begin_drag(last.id(), grip, at);
    drag(at + steps * step(sight), 0, false, false, sight);
    return finish_drag();
}

std::optional<engine::LoopRange> TimelineEditor::selected_range()
{
    if (const auto& over = time()) {
        return engine::LoopRange{over->from, over->to};
    }
    std::optional<engine::LoopRange> range;
    for (const ClipId id : clips()) {
        const TimelineClip& clip = *find(id);
        range = range ? engine::LoopRange{std::min(range->start, clip.position),
                                          std::max(range->end, end_of(clip))}
                      : engine::LoopRange{clip.position, end_of(clip)};
    }
    return range;
}

std::string TimelineEditor::split()
{
    std::vector<std::pair<ClipId, Tick>> cuts;
    (void)time();
    const auto cut = [&](const TimelineClip& clip, Tick at) {
        if (clip.position < at && at < end_of(clip)) {
            cuts.emplace_back(clip.id(), at);
        }
    };
    if (time_) {
        for (const TrackId track : time_->tracks) {
            for (const TimelineClip& clip : project_.track(track).timeline) {
                cut(clip, time_->to); // so that the first piece keeps the id for the other cut
                cut(clip, time_->from);
            }
        }
        if (cuts.empty()) {
            return "No clip goes across an end of the time selection.";
        }
    } else {
        const Tick at = timeline_.now().position;
        for (const ClipId clip : clips()) {
            cut(*find(clip), at);
        }
        if (cuts.empty()) {
            return clips_.empty() ? "Select the clips to split first."
                                  : "No selected clip is at the position.";
        }
    }
    return editor_.edit("Split Clip", [&] {
        for (const auto& [clip, at] : cuts) {
            (void)project_.split_clip(clip, at);
        }
    });
}

CopiedClips TimelineEditor::copied()
{
    CopiedClips copied{.grooves = project_.grooves()};
    if (!anything_selected()) {
        return copied;
    }
    Tick first = time_ ? time_->from : std::numeric_limits<Tick>::max();
    for (const TrackId id : time_ ? time_->tracks : tracks()) {
        const engine::Track& track = project_.track(id);
        CopiedClips::Row row{.midi = track.kind == engine::TrackKind::midi, .track = id};
        const auto take = [&](Tick from, Tick to) {
            auto parts = engine::automation_of(
                project_, around(), id, from, to,
                [this](const engine::ModulationDestination& lane) { return takes(lane); });
            if (!parts.empty()) {
                row.automation.push_back({from, to, std::move(parts)});
            }
        };
        if (time_) {
            take(time_->from, time_->to);
        }
        for (const TimelineClip& clip : track.timeline) {
            if (time_) {
                if (clip.position >= time_->to || end_of(clip) <= time_->from) {
                    continue;
                }
                if (auto part = engine::with_edges(clip, std::max(clip.position, time_->from),
                                                   std::min(end_of(clip), time_->to),
                                                   project_.tempo_map())) {
                    if (clip.position < time_->from) {
                        engine::cut_start(*part);
                    }
                    if (end_of(clip) > time_->to) {
                        engine::cut_end(*part);
                    }
                    row.clips.push_back(std::move(*part));
                }
            } else if (is_selected(clip.id())) {
                row.clips.push_back(clip);
                if (follows_) {
                    take(clip.position, end_of(clip));
                }
                first = std::min(first, clip.position);
            }
        }
        for (std::size_t n = 0; n < row.clips.size(); ++n) {
            // A crossfade comes along with both of its clips (TED-14).
            if (n + 1 == row.clips.size()
                || !engine::clips_touch(row.clips[n], row.clips[n + 1], project_.tempo_map())) {
                row.clips[n].crossfade.reset();
            }
        }
        if (!row.clips.empty() || !row.automation.empty()) {
            copied.rows.push_back(std::move(row));
        }
    }
    for (CopiedClips::Row& row : copied.rows) {
        for (TimelineClip& clip : row.clips) {
            clip.position -= first;
        }
        for (CopiedClips::Row::Automation& one : row.automation) {
            one.from -= first;
            one.to -= first;
        }
    }
    return copied;
}

std::string TimelineEditor::remove(const char* name)
{
    if (!anything_selected()) {
        return {};
    }
    return editor_.edit(name, [&] {
        if (time_) {
            for (const TrackId track : time_->tracks) {
                project_.clear_timeline(track, time_->from, time_->to);
                // Deleting clips leaves the automation; an open lane is selected itself.
                for (const engine::LanePart& part :
                     engine::automation_of(project_, around(), track, time_->from, time_->to,
                                           is_open_ ? is_open_ : [](const auto&) {
                                               return false;
                                           })) {
                    engine::put_automation(project_, around(), part.destination, time_->from,
                                           time_->to, {});
                }
            }
        } else {
            for (const ClipId clip : clips_) {
                project_.remove_clip(clip);
            }
        }
    });
}

std::vector<TrackId> TimelineEditor::tracks_from(TrackId from) const
{
    std::vector<TrackId> all = tracks();
    const auto top = grid_.track_position(from).value_or(0);
    std::erase_if(all, [&](TrackId track) { return grid_.track_position(track) < top; });
    return all;
}

std::vector<TrackId> TimelineEditor::tracks_for(const CopiedClips& clips,
                                                const std::vector<TrackId>& onto) const
{
    std::vector<TrackId> tracks;
    auto next = onto.begin();
    for (const CopiedClips::Row& row : clips.rows) {
        next = std::find_if(next, onto.end(), [&](TrackId track) {
            return (project_.track(track).kind == engine::TrackKind::midi) == row.midi;
        });
        if (next == onto.end()) {
            break; // and those of another kind go no further up
        }
        tracks.push_back(*next++);
    }
    return tracks;
}

std::vector<ClipId> TimelineEditor::place(const CopiedClips& clips, Tick at,
                                          const std::vector<TrackId>& onto)
{
    std::vector<ClipId> placed;
    const auto tracks = tracks_for(clips, onto);
    for (std::size_t n = 0; n < tracks.size(); ++n) {
        // The last first, so that a crossfade finds the clip that it is to.
        const std::size_t before = placed.size();
        for (auto clip = clips.rows[n].clips.rbegin(); clip != clips.rows[n].clips.rend(); ++clip) {
            const ClipId put = project_.place_clip(tracks[n], *clip, at + clip->position);
            bring_groove(project_, put, clips.grooves);
            placed.push_back(put);
            // What it had in its Slot is the Lanes' now (CLA-5).
            put_parts(engine::automation_in(project_, around(), *clip), clips.rows[n].track,
                      tracks[n], at + clip->position, end_of(*find(put)));
        }
        std::reverse(placed.begin() + static_cast<std::ptrdiff_t>(before), placed.end());
        for (const CopiedClips::Row::Automation& one : clips.rows[n].automation) {
            put_parts(one.parts, clips.rows[n].track, tracks[n], at + one.from, at + one.to);
        }
    }
    return placed;
}

std::string TimelineEditor::duplicate()
{
    if (!anything_selected()) {
        return {};
    }
    const CopiedClips clips = copied();
    if (clips.rows.empty()) {
        return "Nothing is in the time selection.";
    }
    Tick at = 0;
    std::vector<TrackId> onto; // the same tracks
    if (time_) {
        at = time_->to;
    } else {
        for (const ClipId clip : clips_) {
            at = std::max(at, end_of(*find(clip)));
        }
    }
    for (const TrackId track : time_ ? time_->tracks : tracks()) {
        if (std::ranges::any_of(clips.rows, [&](const CopiedClips::Row& row) {
                return row.track == track;
            })) {
            onto.push_back(track);
        }
    }
    std::vector<ClipId> made;
    std::string refused = editor_.edit("Duplicate Clip", [&] { made = place(clips, at, onto); });
    if (!made.empty() || (time_ && refused.empty() && !editor_.holds_back())) {
        if (time_) {
            // The copy, so that doing it again goes on.
            const Tick lasts = time_->to - time_->from;
            time_->from += lasts;
            time_->to += lasts;
        } else {
            clips_ = std::move(made);
        }
    }
    return refused;
}

std::string TimelineEditor::crop()
{
    constexpr const char* none = "Select time over the clips to crop first.";
    if (!time()) {
        return none;
    }
    std::vector<std::pair<ClipId, std::pair<Tick, Tick>>> trims;
    for (const TrackId track : time_->tracks) {
        for (const TimelineClip& clip : project_.track(track).timeline) {
            const Tick start = std::max(clip.position, time_->from);
            const Tick end = std::min(end_of(clip), time_->to);
            if (start < end) {
                trims.push_back({clip.id(), {start, end}});
            }
        }
    }
    if (trims.empty()) {
        return none;
    }
    return editor_.edit("Crop", [&] {
        for (const auto& [clip, edges] : trims) {
            project_.trim_clip(clip, edges.first, edges.second);
        }
    });
}

std::string TimelineEditor::insert_time()
{
    if (!time()) {
        return "Select as much time as to insert first.";
    }
    return editor_.edit("Insert Time",
                        [&] {
                            const Tick lasts = time_->to - time_->from;
                            project_.insert_time(time_->from, lasts);
                            engine::insert_automation_time(project_, around(), time_->from,
                                                           lasts);
                        });
}

std::string TimelineEditor::remove_time()
{
    if (!time()) {
        return "Select the time to remove first.";
    }
    std::string refused =
        editor_.edit("Remove Time", [&] {
            project_.remove_time(time_->from, time_->to);
            engine::remove_automation_time(project_, around(), time_->from, time_->to);
        });
    if (refused.empty()) {
        time_.reset(); // what is there now is something else
    }
    return refused;
}

std::string TimelineEditor::paste(const CopiedClips& clips)
{
    if (clips.rows.empty()) {
        return "Nothing has been copied yet.";
    }
    using Kind = GridModel::Selection::Kind;
    const auto selected = grid_.selected_tracks();
    const GridModel::Selection slot = grid_.selection();
    std::optional<std::size_t> top;
    if (!selected.empty()) {
        top = *std::ranges::min_element(selected);
    } else if (slot.kind == Kind::clip || slot.kind == Kind::empty_slot) {
        top = slot.track;
    }
    if (!top) {
        return "Select the track to paste onto first.";
    }
    return put(clips, grid_.track_id(*top), timeline_.now().position);
}

std::string TimelineEditor::put(const CopiedClips& clips, TrackId from, Tick at)
{
    std::vector<ClipId> made;
    std::string refused =
        editor_.edit("Paste Clip", [&] { made = place(clips, at, tracks_from(from)); });
    if (!refused.empty() || editor_.holds_back()) {
        return refused;
    }
    const std::size_t left = clips.count() - made.size();
    std::size_t behind = 0;
    for (std::size_t n = 0; n < made.size() && left == 0;) {
        for (const CopiedClips::Row& row : clips.rows) {
            for (const TimelineClip& clip : row.clips) {
                const TrackId track = project_.find_clip(made[n++])->track;
                for (const engine::LanePart& part :
                     engine::automation_in(project_, around(), clip)) {
                    behind += track == row.track || engine::on_track(part.destination, track) ? 0U
                                                                                             : 1U;
                }
            }
        }
    }
    if (!made.empty()) {
        time_.reset();
        clips_ = std::move(made);
    }
    return left > 0 ? left_out(left) : left_behind(behind);
}

std::vector<TimelineEditor::Landing>
TimelineEditor::landings(const CopiedClips& clips, TrackId from, Tick at) const
{
    std::vector<Landing> landings;
    const auto tracks = tracks_for(clips, tracks_from(from));
    for (std::size_t n = 0; n < tracks.size(); ++n) {
        for (TimelineClip clip : clips.rows[n].clips) {
            clip.position += at;
            landings.push_back({tracks[n], clip.position, end_of(clip),
                                clip.clip->name});
        }
    }
    return landings;
}

std::string TimelineEditor::import(const std::vector<std::filesystem::path>& files, TrackId from,
                                   Tick at)
{
    std::vector<ClipId> made;
    std::string messages;
    std::string refused = editor_.edit(files.size() > 1 ? "Import Files" : "Import File", [&] {
        std::vector<TrackId> onto = tracks_from(from);
        std::size_t next = 0;
        for (const std::filesystem::path& file : files) {
            GridModel::ReadFile read = grid_.read_file(file);
            if (!read.message.empty()) {
                messages += (messages.empty() ? "" : "\n") + read.message;
            }
            for (const TimelineClip& clip : read.clips) {
                const bool midi = clip.clip.is_midi();
                while (next < onto.size()
                       && (project_.track(onto[next]).kind == engine::TrackKind::midi) != midi) {
                    ++next;
                }
                if (next == onto.size()) {
                    const std::string& name = clip.clip->name;
                    onto.push_back(midi ? project_.add_midi_track(name)
                                        : project_.add_audio_track(name));
                }
                made.push_back(project_.place_clip(onto[next++], clip, at));
            }
        }
    });
    if (!refused.empty()) {
        return refused;
    }
    if (!made.empty()) {
        time_.reset();
        clips_ = std::move(made);
        show_selected();
    }
    return messages;
}

std::string TimelineEditor::replace(ClipId old, const std::filesystem::path& file, Gesture gesture)
{
    std::optional<ClipId> made;
    std::string refused = editor_.edit("Swap Sound", [&]() -> std::string {
        const auto place = project_.find_clip(old);
        if (!place || place->timeline == nullptr) {
            return "The clip is no longer there.";
        }
        const bool midi = place->midi != nullptr;
        const Tick from = place->timeline->position;
        const Tick to = place->timeline->end(project_.tempo_map());
        const TrackId track = place->track;
        GridModel::ReadFile read = grid_.read_file(file);
        if (read.clips.empty()) {
            return read.message.empty() ? "There is nothing in this file." : read.message;
        }
        TimelineClip& clip = read.clips.front();
        if (clip.clip.is_midi() != midi) {
            return midi ? "A MIDI clip takes MIDI files only." : "An audio clip takes sounds only.";
        }
        if (clip.by_ticks()) {
            clip.clip->loop = true;
            clip.length = to - from;
        }
        project_.remove_clip(old);
        made = project_.place_clip(track, clip, from);
        return {};
    }, gesture);
    if (made && refused.empty()) {
        time_.reset();
        clips_ = {*made};
        show_selected();
    }
    return refused;
}

std::string TimelineEditor::add_clip(TrackId id, Tick at, const std::optional<TimeSelection>& span,
                                     const timeline_layout::Sight& sight)
{
    const engine::Track& track = project_.track(id);
    if (track.kind != engine::TrackKind::midi) {
        return {};
    }
    const Tick grid = step(sight);
    Tick from = span ? span->from : std::max<Tick>(at, 0) / grid * grid;
    Tick to = span ? span->to : from + project_.tempo_map().meter_at(from).signature.ticks_per_bar();
    if (!span) {
        for (const TimelineClip& clip : track.timeline) {
            if (clip.position > at) {
                to = std::min(to, clip.position);
                break;
            }
            from = std::max(from, end_of(clip));
        }
    }
    if (from >= to) {
        return {};
    }
    std::optional<ClipId> made;
    std::string refused = editor_.edit(
        "Add Clip", [&] { made = project_.create_midi_clip_at(id, from, to - from); });
    if (made) {
        select(*made);
    }
    return refused;
}

// ---- Where things are --------------------------------------------------------------------

Tick TimelineEditor::slides(const TimelineClip& clip, Tick by) const
{
    const TimelineClip there = engine::slipped(clip, by, project_.tempo_map());
    if (clip.clip.midi()) {
        return clip.clip.midi()->loop ? by : clip.clip.midi()->start - there.clip.midi()->start;
    }
    const engine::AudioClip& audio = *clip.clip.audio();
    if (audio.stretch) {
        return audio.loop ? by : audio.start_tick - there.clip.audio()->start_tick;
    }
    if (audio.offline()) {
        return 0;
    }
    const auto frames =
        static_cast<double>(audio.start) - static_cast<double>(there.clip.audio()->start);
    return static_cast<Tick>(
        frames / engine::frames_per_tick(audio.audio->sample_rate(),
                                           project_.tempo_map().tempo_at(there.position)));
}

const TimelineClip* TimelineEditor::find(ClipId clip) const
{
    const auto place = project_.find_clip(clip);
    return place ? place->timeline : nullptr;
}

Tick TimelineEditor::end_of(const TimelineClip& clip) const
{
    return clip.end(project_.tempo_map());
}

std::vector<TrackId> TimelineEditor::tracks() const
{
    std::vector<TrackId> tracks;
    for (const engine::Track& track : project_.tracks()) {
        if (track.kind == engine::TrackKind::audio || track.kind == engine::TrackKind::midi) {
            tracks.push_back(track.id);
        }
    }
    return tracks;
}

std::vector<TrackId> TimelineEditor::tracks_in(std::size_t row, std::size_t other) const
{
    if (row > other) {
        std::swap(row, other);
    }
    const auto rows = timeline_.rows();
    if (rows.empty() || row >= rows.size()) {
        return {};
    }
    const std::size_t first = rows[row];
    const std::size_t end = project_.track_end(rows[std::min(other, rows.size() - 1)]);
    std::vector<TrackId> in;
    for (const TrackId track : tracks()) {
        const std::size_t at = grid_.track_position(track).value_or(end);
        if (at >= first && at < end) {
            in.push_back(track);
        }
    }
    return in;
}

std::optional<TrackId> TimelineEditor::track_below(TrackId from, int rows) const
{
    // Rows are counted as they are seen; a clip lands on one of its kind.
    const auto shown = timeline_.rows();
    const auto position = grid_.track_position(from);
    if (!position) {
        return std::nullopt;
    }
    if (rows == 0) {
        return from;
    }
    const auto at = std::ranges::find(shown, *position);
    if (at == shown.end()) {
        return std::nullopt; // folded away
    }
    const auto to = (at - shown.begin()) + rows;
    if (to < 0 || to >= std::ssize(shown)) {
        return std::nullopt;
    }
    const TrackId there = grid_.track_id(shown[static_cast<std::size_t>(to)]);
    return project_.track(there).kind == project_.track(from).kind ? std::optional(there)
                                                                   : std::nullopt;
}

int TimelineEditor::rows_for(const std::vector<ClipId>& clips, int rows) const
{
    const auto all_can = [&](int by) {
        return std::ranges::all_of(clips, [&](ClipId clip) {
            return track_below(project_.find_clip(clip)->track, by).has_value();
        });
    };
    const int back = rows < 0 ? 1 : -1;
    while (rows != 0 && !all_can(rows)) {
        rows += back;
    }
    return rows;
}

std::vector<engine::Project::ClipMove> TimelineEditor::moves(const std::vector<ClipId>& clips,
                                                             Tick by, int rows) const
{
    std::vector<engine::Project::ClipMove> moves;
    for (const ClipId clip : clips) {
        const auto place = project_.find_clip(clip);
        if (!place || place->timeline == nullptr) {
            continue;
        }
        moves.push_back({clip, track_below(place->track, rows).value_or(place->track),
                         std::max<Tick>(place->timeline->position + by, 0)});
    }
    return moves;
}

} // namespace evenflow::app
