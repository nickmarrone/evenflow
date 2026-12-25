// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/timeline_model.hpp>

#include "timeline_loop.hpp"

#include <evenflow/engine/timeline_edit.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::app {

using engine::Tick;

namespace {

// More than are told apart in the widest window.
constexpr std::size_t most_notes = 4000;
constexpr std::size_t most_rounds = 2000;

} // namespace

TimelineModel::TimelineModel(ProjectEditor& editor, engine::Engine& engine, GridModel& grid)
    : editor_(editor), project_(editor.project()), engine_(engine), grid_(grid)
{
}

std::vector<std::size_t> TimelineModel::rows() const
{
    auto rows = grid_.shown_tracks();
    std::erase_if(rows, [this](std::size_t track) { return grid_.is_return(track); });
    return rows;
}

std::vector<TimelineModel::ClipView> TimelineModel::clips(std::size_t track, Tick from, Tick to) const
{
    if (track >= project_.tracks().size()) {
        return {}; // an edit elsewhere took it
    }
    const engine::Track& row = project_.tracks()[track];
    return views(row.timeline, engine_.playback(row.id), from, to);
}

std::vector<TimelineModel::ClipView> TimelineModel::takes(engine::TrackId track, std::size_t row,
                                                          Tick from, Tick to) const
{
    const auto of = std::ranges::find(project_.tracks(), track, &engine::Track::id);
    if (of == project_.tracks().end() || row >= of->takes.size()) {
        return {};
    }
    engine::TrackPlayback playback = engine_.playback(track);
    playback.with_grid = false; // a take waits for nothing
    return views(of->takes[row], playback, from, to);
}

std::vector<TimelineModel::ClipView>
TimelineModel::views(const std::vector<engine::TimelineClip>& row,
                     const engine::TrackPlayback& playback, Tick from, Tick to) const
{
    std::vector<ClipView> views;
    if (row.empty()) {
        return views;
    }
    const engine::TempoMap& song = this->song();
    // The one before may reach into it.
    auto placed = std::ranges::upper_bound(row, from, {}, &engine::TimelineClip::position);
    if (placed != row.begin()) {
        --placed;
    }
    for (; placed != row.end() && placed->position < to; ++placed) {
        const auto next = placed + 1;
        ClipView view;
        view.id = placed->id();
        view.start = placed->position;
        view.end = placed->end(song);
        view.midi = placed->clip.is_midi();
        view.with_grid = playback.with_grid;
        if (next != row.end()) {
            view.end = std::min(view.end, next->position);
        }
        if (view.end <= from) {
            continue;
        }
        view.name = placed->clip->name;
        view.active = placed->clip->active;
        view.colour = placed->clip->colour;
        if (const engine::AudioClip* const audio = placed->clip.audio()) {
            view.offline = audio->offline();
            view.reversed = audio->reversed.has_value();
            const double per_tick =
                audio->stretch
                    ? 1.0
                    : engine::frames_per_tick(view.offline ? 48'000 : audio->audio->sample_rate(),
                                              song.tempo_at(placed->position));
            const auto shown = [per_tick](const engine::Fade& fade) {
                return ClipView::Fade{.ticks = static_cast<double>(fade.length) / per_tick,
                                      .curve = fade.curve};
            };
            view.fade_in = shown(placed->fade_in);
            view.fade_out = shown(placed->fade_out);
            const auto n = static_cast<std::size_t>(placed - row.begin());
            const auto crossfade = [&](std::size_t before) -> std::optional<ClipView::Crossfade> {
                const Tick reach = engine::crossfade_reach(row, before, song);
                if (reach <= 0) {
                    return std::nullopt;
                }
                return ClipView::Crossfade{
                    .reach = reach,
                    .equal_power = row[before].crossfade->shape
                                   == engine::Crossfade::Shape::equal_power};
            };
            view.crossfade_out = crossfade(n);
            if (n > 0) {
                view.crossfade_in = crossfade(n - 1);
            }
            // As it was recorded, forwards; where a clip loops, in the first pass.
            if (!audio->gaps.empty() && !view.offline && !view.reversed) {
                const std::uint32_t rate = audio->audio->sample_rate();
                std::optional<engine::AnchorMap> map;
                if (audio->stretch && !audio->anchors.empty()) {
                    map.emplace(audio->anchors, 1.0,
                                engine::frames_per_tick(rate, audio->source_tempo));
                }
                for (const engine::RecordingGap& gap : audio->gaps) {
                    const auto frame = static_cast<double>(gap.frame);
                    const double into =
                        map ? map->tick_at(frame) - static_cast<double>(TimelineLoop::of(*placed).first)
                            : (frame - static_cast<double>(audio->start)) / per_tick;
                    const Tick at = view.start + static_cast<Tick>(std::llround(into));
                    if (at >= view.start && at < view.end) {
                        view.gaps.push_back({.at = at, .milliseconds = 1000.0 * gap.lost / rate});
                    }
                }
            }
        }
        view.plays = !playback.with_grid && view.active && playback.clip == view.id;
        if (const TimelineLoop loop = TimelineLoop::of(*placed); loop.span > 0) {
            Tick round = placed->position + loop.begin + loop.span - loop.first;
            if (round < from) {
                round += (from - round + loop.span - 1) / loop.span * loop.span;
            }
            for (; round < std::min(view.end, to) && view.comes_round.size() < most_rounds;
                 round += loop.span) {
                view.comes_round.push_back(round);
            }
        }
        views.push_back(std::move(view));
    }
    return views;
}

const engine::TimelineClip* TimelineModel::find(engine::ClipId clip) const
{
    if (const auto place = project_.find_clip(clip)) {
        return place->timeline;
    }
    const auto take = project_.find_take(clip);
    return take ? take->take : nullptr;
}

std::vector<TimelineModel::NoteMark> TimelineModel::notes(engine::ClipId clip, Tick from,
                                                          Tick to) const
{
    std::vector<NoteMark> marks;
    const engine::TimelineClip* const placed = find(clip);
    if (placed == nullptr || !placed->clip.midi() || placed->clip.midi()->notes.empty()) {
        return marks;
    }
    const engine::MidiClip& notes = *placed->clip.midi();
    const auto [lowest, highest] =
        std::ranges::minmax(notes.notes, {}, &engine::MidiNote::pitch);
    const int range = highest.pitch - lowest.pitch;
    const TimelineLoop loop = TimelineLoop::of(*placed);
    const Tick start = placed->position;
    const Tick end = start + placed->plays_for();
    // The passes: from `first`, then round and round.
    Tick pass_start = start;
    Tick place = loop.first;
    Tick pass_end = loop.span > 0 ? loop.begin + loop.span : loop.first + placed->plays_for();
    const Tick up_to = std::min(end, to);
    if (loop.span > 0 && from > start + pass_end - place) {
        const Tick second = start + pass_end - place;
        pass_start = second + (from - second) / loop.span * loop.span;
        place = loop.begin;
    }
    while (pass_start < up_to && marks.size() < most_notes) {
        for (const engine::MidiNote& note : notes.notes) {
            const Tick on = std::max(note.start, place);
            const Tick off = std::min(note.start + note.length, pass_end);
            if (note.start < place || on >= pass_end) {
                continue; // it began before the part that plays
            }
            const Tick at = pass_start + on - place;
            const Tick until = std::min(pass_start + off - place, end);
            if (at >= up_to || until <= from) {
                continue;
            }
            marks.push_back({at, until,
                             range > 0 ? static_cast<double>(note.pitch - lowest.pitch) / range
                                       : 0.5});
        }
        if (loop.span == 0) {
            break;
        }
        pass_start += pass_end - place;
        place = loop.begin;
    }
    return marks;
}

std::vector<engine::Peak> TimelineModel::sound(engine::ClipId clip, double from, double ticks,
                                               std::size_t columns) const
{
    const engine::TimelineClip* const placed = find(clip);
    if (placed == nullptr || !placed->clip.audio() || placed->clip.audio()->offline()
        || !placed->clip.audio()->overview) {
        return {};
    }
    const engine::AudioClip& audio = *placed->clip.audio();
    const engine::WaveformOverview& overview = *audio.overview;
    std::vector<engine::Peak> peaks(columns);
    const TimelineLoop loop = TimelineLoop::of(*placed);
    const engine::TempoMap& song = this->song();
    const std::uint32_t rate = audio.audio->sample_rate();
    std::optional<engine::AnchorMap> map;
    if (audio.stretch && !audio.anchors.empty()) {
        map.emplace(audio.anchors, 1.0, engine::frames_per_tick(rate, audio.source_tempo));
    }
    const double per_tick = engine::frames_per_tick(rate, song.tempo_at(placed->position));
    const double begins = song.seconds_at(static_cast<double>(placed->position));
    const auto last_frame = static_cast<double>(audio.region_end());
    std::size_t hint = 0;
    const auto frame_at = [&](double into) {
        return map ? map->frame_at(loop.place(into), hint)
               : song.changes_tempo()
                   ? static_cast<double>(audio.start)
                         + (song.seconds_at(static_cast<double>(placed->position) + into) - begins)
                               * static_cast<double>(rate)
                   : static_cast<double>(audio.start) + into * per_tick;
    };
    const std::size_t ready = overview.ready();
    constexpr auto per_peak = static_cast<double>(engine::WaveformOverview::frames_per_peak);
    for (std::size_t column = 0; column < columns; ++column) {
        const double into = from + ticks * static_cast<double>(column)
                            - static_cast<double>(placed->position);
        if (into + ticks <= 0.0) {
            continue;
        }
        double begin = frame_at(std::max(into, 0.0));
        double end = frame_at(std::max(into, 0.0) + ticks);
        if (end < begin) {
            end = begin + 1.0; // the loop comes round in it
        }
        if (begin < 0.0 || (!map && begin >= last_frame)) {
            continue;
        }
        if (audio.reversed) {
            // The peaks are the file's, from its start (TED-10).
            const auto frames = static_cast<double>(audio.audio->frames());
            const double from_start = std::max(frames - end, 0.0);
            end = std::max(frames - begin, 0.0);
            begin = from_start;
        }
        const auto first = static_cast<std::size_t>(begin / per_peak);
        const auto last = std::min(ready, static_cast<std::size_t>(end / per_peak) + 1);
        // Far out, some of many are enough.
        const std::size_t step = last > first ? (last - first) / 32 + 1 : 1;
        engine::Peak& peak = peaks[column];
        for (std::size_t channel = 0; channel < overview.channel_count(); ++channel) {
            for (std::size_t n = first; n < last; n += step) {
                const engine::Peak one = overview.peak(channel, n);
                peak.min = std::min(peak.min, one.min);
                peak.max = std::max(peak.max, one.max);
            }
        }
    }
    return peaks;
}

bool TimelineModel::sound_complete(engine::ClipId clip) const
{
    const engine::TimelineClip* const placed = find(clip);
    return placed == nullptr || !placed->clip.audio() || !placed->clip.audio()->overview
           || placed->clip.audio()->overview->complete();
}

const engine::TempoMap& TimelineModel::song() const
{
    const engine::TempoMap& song = project_.tempo_map();
    const engine::TransportState state = engine_.transport().state();
    if (song.changes_tempo() || !state.playing || state.tempo == project_.tempo()) {
        return song;
    }
    // A clock that is followed, or a Scene, has another.
    if (played_.tempos().front().tempo != state.tempo || played_.signatures() != song.signatures()) {
        played_ = engine::TempoMap({{.tick = 0, .tempo = state.tempo}}, song.signatures());
    }
    return played_;
}

std::vector<TimelineModel::Voltage>
TimelineModel::voltages(std::size_t track, const std::vector<engine::CvOutput>& outputs) const
{
    std::vector<Voltage> voltages;
    if (track >= project_.tracks().size()
        || project_.tracks()[track].kind != engine::TrackKind::midi) {
        return voltages;
    }
    const engine::Track& row = project_.tracks()[track];
    const auto add = [&](const char* name, const std::optional<std::string>& to) {
        if (!to) {
            return;
        }
        const auto output = std::ranges::find(outputs, *to, &engine::CvOutput::name);
        voltages.push_back({name, output != outputs.end() ? engine_.cv_volts(output->channel)
                                                          : std::nullopt});
    };
    if (row.devices.empty()) {
        return voltages;
    }
    // One that makes notes into CV stands first, and leaves the track silent.
    if (const auto* const gate = std::get_if<engine::PitchGateDevice>(&row.devices.front())) {
        add("pitch", gate->voices.front().pitch);
        add("gate", gate->voices.front().gate);
    }
    return voltages;
}

Tick TimelineModel::end() const
{
    const engine::TempoMap& song = this->song();
    Tick end = 0;
    for (const engine::Track& track : project_.tracks()) {
        if (!track.timeline.empty()) {
            end = std::max(end, track.timeline.back().end(song));
        }
    }
    return end;
}

TimelineModel::Now TimelineModel::now() const
{
    const engine::TransportState state = engine_.transport().state();
    return {.playing = state.playing,
            .position = state.tick,
            .song = song(),
            .signature = project_.tempo_map().meter_at(state.tick).signature};
}

void TimelineModel::locate(Tick tick)
{
    tick = std::max<Tick>(tick, 0);
    if (engine_.transport().locate(tick)) {
        asked_ = Asked{.to = tick,
                       .from = engine_.transport().state().tick,
                       .at = std::chrono::steady_clock::now()};
    }
}

void TimelineModel::step_position(Tick by, Tick step)
{
    // The engine may never go there, as while it records.
    constexpr auto patience = std::chrono::seconds(1);
    Tick now = engine_.transport().state().tick;
    if (asked_ && asked_->from == now && std::chrono::steady_clock::now() - asked_->at < patience) {
        now = asked_->to;
    }
    const Tick line = now / step * step;
    locate(by < 0 && line != now ? line : line + by);
}

std::string TimelineModel::set_loop_range(engine::LoopRange range, Gesture gesture)
{
    range.start = std::max<Tick>(range.start, 0);
    range.end = std::max(range.end, range.start + engine::LoopRange::least);
    return editor_.edit(
        "Set Loop Range", [&] { project_.set_loop_range(range); }, gesture);
}

void TimelineModel::set_loops(bool on)
{
    if (project_.loops() != on) {
        project_.set_loops(on);
        editor_.hand_over();
    }
}

} // namespace evenflow::app
