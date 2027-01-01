// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/takes_model.hpp>

#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <algorithm>
#include <cctype>
#include <iterator>
#include <ranges>
#include <string_view>
#include <utility>

namespace evenflow::app {

using engine::ClipId;
using engine::TimelineClip;
using engine::TrackId;

namespace {

// Whether the user gave it that name, rather than the recording: "Vox 3", or its file's.
bool was_named(const engine::Track& track, const TimelineClip& take)
{
    const std::string& name = take.clip->name;
    if (name.empty()) {
        return false;
    }
    if (const engine::AudioClip* const audio = take.clip.audio();
        audio != nullptr && engine::utf8(audio->file.stem()) == name) {
        return false;
    }
    const std::string_view text(name);
    if (!text.starts_with(track.name + " ")) {
        return true;
    }
    const std::string_view number = text.substr(track.name.size() + 1);
    return number.empty() || !std::ranges::all_of(number, [](char each) {
        return std::isdigit(static_cast<unsigned char>(each)) != 0;
    });
}

} // namespace

TakesModel::TakesModel(ProjectEditor& editor, engine::Engine& engine, GridModel& grid,
                       TimelineModel& timeline, TimelineEditor& clips)
    : editor_(editor), project_(editor.project()), engine_(engine), grid_(grid),
      timeline_(timeline), clips_(clips)
{
    editor_.add_heard(this, {.differs = [this] { return listening(); },
                             .change = [this](engine::Project& project) { hear(project); }});
}

TakesModel::~TakesModel()
{
    editor_.remove_heard(this);
}

const engine::Track* TakesModel::track_of(TrackId track) const
{
    const auto at = std::ranges::find(project_.tracks(), track, &engine::Track::id);
    return at != project_.tracks().end() ? &*at : nullptr;
}

const std::vector<TimelineClip>* TakesModel::row_of(TrackId track, std::size_t row) const
{
    const engine::Track* const of = track_of(track);
    return of != nullptr && row < of->takes.size() ? &of->takes[row] : nullptr;
}

TakesModel::Tick TakesModel::end_of(const TimelineClip& take) const
{
    return take.end(project_.tempo_map());
}

// ---- What there is -----------------------------------------------------------------------

std::size_t TakesModel::rows(TrackId track) const
{
    const engine::Track* const of = track_of(track);
    return of != nullptr ? of->takes.size() : 0;
}

std::string TakesModel::name(TrackId track, std::size_t row) const
{
    std::string name = "Take " + std::to_string(row + 1);
    if (const auto* const takes = row_of(track, row)) {
        const auto named = std::ranges::find_if(
            *takes, [&](const TimelineClip& take) { return was_named(*track_of(track), take); });
        if (named != takes->end()) {
            name += ", " + named->clip->name;
        }
    }
    return name;
}

std::vector<TakesModel::TakeView> TakesModel::takes(TrackId track, std::size_t row, Tick from,
                                                    Tick to) const
{
    std::vector<TakeView> views;
    const auto* const there = row_of(track, row);
    if (there == nullptr) {
        return views;
    }
    for (TimelineModel::ClipView& clip : timeline_.takes(track, row, from, to)) {
        const auto take = std::ranges::find(*there, clip.id, &TimelineClip::id);
        views.push_back({.clip = std::move(clip),
                         .used = engine::parts_in_use(*track_of(track), *take, project_.tempo_map()),
                         .broken_off = take->broken_off});
    }
    return views;
}

// ---- Which are open ----------------------------------------------------------------------

bool TakesModel::open(TrackId track) const
{
    return open_.contains(track) && rows(track) > 0;
}

void TakesModel::switch_track(TrackId track)
{
    if (rows(track) > 0 && open_.erase(track) == 0) {
        open_.insert(track);
    } else if (selected_ && selected_->track == track) {
        selected_.reset();
    }
}

void TakesModel::switch_tracks(const std::vector<TrackId>& tracks)
{
    const bool all = std::ranges::all_of(
        tracks, [this](TrackId track) { return open(track) || rows(track) == 0; });
    for (const TrackId track : tracks) {
        if (open(track) == all) {
            switch_track(track);
        }
    }
}

std::vector<std::uint64_t> TakesModel::remembered() const
{
    std::vector<std::uint64_t> tracks;
    for (const TrackId track : open_) {
        if (track_of(track) != nullptr) {
            tracks.push_back(static_cast<std::uint64_t>(track));
        }
    }
    return tracks;
}

void TakesModel::open_again(const std::vector<std::uint64_t>& tracks)
{
    open_.clear();
    for (const std::uint64_t track : tracks) {
        open_.insert(TrackId{track});
    }
}

// ---- Selecting ---------------------------------------------------------------------------

const std::optional<TakesModel::Selected>& TakesModel::selected()
{
    if (selected_ && (clips_.anything_selected() || !open(selected_->track)
                      || selected_->row >= rows(selected_->track))) {
        selected_.reset();
    }
    return selected_;
}

void TakesModel::select(ClipId take)
{
    if (const auto place = project_.find_take(take)) {
        select(place->track, place->row, place->take->position, end_of(*place->take));
    }
}

void TakesModel::select(TrackId track, std::size_t row, Tick from, Tick to)
{
    if (const auto at = grid_.track_position(track);
        at && !(grid_.selection().kind == GridModel::Selection::Kind::track
                && grid_.selection().track == *at)) {
        grid_.select_track(*at);
    }
    clips_.clear_selection();
    if (from > to) {
        std::swap(from, to);
    }
    from = std::max<Tick>(from, 0);
    selected_ = from < to ? std::optional(Selected{track, row, from, to}) : std::nullopt;
}

void TakesModel::select_next(TrackId track, std::size_t row, bool forward, Tick at)
{
    const auto* const takes = row_of(track, row);
    if (takes == nullptr || takes->empty()) {
        return;
    }
    const auto& now = selected();
    if (!now || now->track != track || now->row != row) {
        // The one at that place, or else the nearest.
        const auto away = [&](const TimelineClip& take) {
            return at < take.position ? take.position - at : std::max<Tick>(at - end_of(take), 0);
        };
        select(std::ranges::min_element(*takes, {}, away)->id());
        return;
    }
    if (forward) {
        const auto next = std::ranges::find_if(
            *takes, [&](const TimelineClip& take) { return take.position > now->from; });
        if (next != takes->end()) {
            select(next->id());
        }
    } else {
        const auto before = std::ranges::find_if(
            takes->rbegin(), takes->rend(),
            [&](const TimelineClip& take) { return take.position < now->from; });
        if (before != takes->rend()) {
            select(before->id());
        }
    }
}

std::vector<ClipId> TakesModel::within(TrackId track, std::size_t row, Tick from, Tick to) const
{
    std::vector<ClipId> found;
    if (const auto* const takes = row_of(track, row)) {
        for (const TimelineClip& take : *takes) {
            if (take.position < to && end_of(take) > from) {
                found.push_back(take.id());
            }
        }
    }
    return found;
}

// ---- Choosing ----------------------------------------------------------------------------

std::string TakesModel::use()
{
    const auto what = selected();
    if (!what) {
        return "Select a take, or drag over a part of it.";
    }
    const std::vector<ClipId> takes = within(what->track, what->row, what->from, what->to);
    if (takes.empty()) {
        return "There is no take in what is selected.";
    }
    return editor_.edit("Use Take", [&] {
        for (const ClipId take : takes) {
            (void)project_.use_take(take, what->from, what->to);
        }
    });
}

std::optional<ClipId> TakesModel::take_of(TrackId track, std::size_t row) const
{
    const auto* const takes = row_of(track, row);
    if (takes == nullptr || takes->empty()) {
        return std::nullopt;
    }
    if (selected_ && selected_->track == track && selected_->row == row) {
        if (const auto in = within(track, row, selected_->from, selected_->to); !in.empty()) {
            return in.front();
        }
    }
    if (takes->size() == 1) {
        return takes->front().id();
    }
    const Tick now = engine_.transport().state().tick;
    const auto at = within(track, row, now, now + 1);
    return at.empty() ? std::nullopt : std::optional(at.front());
}

std::string TakesModel::use_row(TrackId track, std::size_t row)
{
    if (const auto& what = selected(); what && what->track == track && what->row == row) {
        return use();
    }
    const auto take = take_of(track, row);
    if (!take) {
        return "Select one of the takes in this row first.";
    }
    return editor_.edit("Use Take", [&] {
        const TimelineClip& whole = *project_.find_take(*take)->take;
        (void)project_.use_take(*take, whole.position, end_of(whole));
    });
}

std::optional<std::size_t> TakesModel::played(const Place& place) const
{
    std::optional<std::size_t> found;
    Tick most = 0;
    for (std::size_t row = 0; row < rows(place.track); ++row) {
        Tick plays = 0;
        for (const ClipId take : within(place.track, row, place.from, place.to)) {
            for (const engine::TickSpan& used :
                 engine::parts_in_use(*track_of(place.track), *project_.find_take(take)->take,
                                      project_.tempo_map())) {
                plays += std::max<Tick>(
                    std::min(used.to, place.to) - std::max(used.from, place.from), 0);
            }
        }
        if (plays > most) {
            most = plays;
            found = row;
        }
    }
    return found;
}

std::optional<std::size_t> TakesModel::next_row(const Place& place, std::optional<std::size_t> row,
                                                bool below) const
{
    const auto count = static_cast<std::ptrdiff_t>(rows(place.track));
    const std::ptrdiff_t step = below ? -1 : 1; // the lowest is the first
    std::ptrdiff_t at = row ? static_cast<std::ptrdiff_t>(*row) + step : below ? count - 1 : 0;
    for (; at >= 0 && at < count; at += step) {
        if (!within(place.track, static_cast<std::size_t>(at), place.from, place.to).empty()) {
            return static_cast<std::size_t>(at);
        }
    }
    return std::nullopt;
}

std::string TakesModel::use_next(bool below)
{
    const char* const name = below ? "Next Take" : "Previous Take";
    const std::string none = below ? "There is no take below." : "There is no take above.";
    if (const auto here = selected()) {
        const Place place{here->track, here->from, here->to};
        const auto row = next_row(place, here->row, below);
        if (!row) {
            return none;
        }
        std::string refused = editor_.edit(name, [&] {
            for (const ClipId take : within(place.track, *row, place.from, place.to)) {
                (void)project_.use_take(take, place.from, place.to);
            }
        });
        if (refused.empty()) {
            selected_->row = *row;
        }
        return refused;
    }
    std::vector<Place> places;
    std::vector<std::size_t> put; // there the last time
    const std::vector<ClipId> chosen = clips_.clips();
    const auto time = clips_.time();
    if (time) {
        for (const TrackId track : time->tracks) {
            places.push_back({track, time->from, time->to});
        }
    } else if (!chosen.empty() && chosen == compared_.clips) {
        places = compared_.places;
        put = compared_.rows;
    } else {
        for (const ClipId clip : chosen) {
            const auto there = project_.find_clip(clip);
            places.push_back({there->track, there->timeline->position, end_of(*there->timeline)});
        }
    }
    if (places.empty()) {
        return "Select a clip or a part of the time first.";
    }
    std::vector<std::pair<Place, std::size_t>> steps;
    bool any = false;
    for (std::size_t n = 0; n < places.size(); ++n) {
        const Place& place = places[n];
        any = any || rows(place.track) > 0;
        if (const auto row = next_row(place, put.empty() ? played(place) : put[n], below)) {
            steps.emplace_back(place, *row);
        }
    }
    if (steps.empty()) {
        return any ? none : "This track has no takes.";
    }
    std::vector<ClipId> used;
    std::string refused = editor_.edit(name, [&] {
        for (const auto& [place, row] : steps) {
            for (const ClipId take : within(place.track, row, place.from, place.to)) {
                if (const auto clip = project_.use_take(take, place.from, place.to)) {
                    used.push_back(*clip);
                }
            }
        }
    });
    if (refused.empty() && !time) {
        for (std::size_t n = 0; n < used.size(); ++n) {
            clips_.select(used[n], n > 0);
        }
        compared_ = {.clips = clips_.clips()};
        for (const auto& [place, row] : steps) {
            compared_.places.push_back(place);
            compared_.rows.push_back(row);
        }
    }
    return refused;
}

// ---- Listening ---------------------------------------------------------------------------

bool TakesModel::listens(TrackId track, std::size_t row) const
{
    const auto found = listens_.find(track);
    return found != listens_.end() && found->second == row && row < rows(track);
}

void TakesModel::switch_listening(TrackId track, std::size_t row)
{
    if (listens(track, row)) {
        listens_.erase(track);
    } else if (row < rows(track)) {
        listens_[track] = row;
    } else {
        return;
    }
    editor_.hand_over();
}

bool TakesModel::listening() const
{
    return !engine_.recorder().records_main()
           && std::ranges::any_of(
               listens_, [this](const auto& one) { return one.second < rows(one.first); });
}

void TakesModel::hear(engine::Project& project) const
{
    if (engine_.recorder().records_main()) {
        return; // it would be in the recording (TRK-33)
    }
    for (const auto& [track, row] : listens_) {
        if (row < rows(track)) {
            project.play_takes(track, row);
        }
    }
}

// ---- The takes themselves ----------------------------------------------------------------

std::optional<engine::Colour> TakesModel::colour(ClipId take) const
{
    const auto place = project_.find_take(take);
    return place ? place->take->clip->colour : std::nullopt;
}

std::string TakesModel::own_name(ClipId take) const
{
    const auto place = project_.find_take(take);
    return place && was_named(*track_of(place->track), *place->take) ? place->take->clip->name
                                                                     : std::string();
}

std::string TakesModel::rename(ClipId take, const std::string& name)
{
    if (!project_.find_take(take)) {
        return {};
    }
    return editor_.edit("Rename Take", [&] { project_.set_take_name(take, name); });
}

std::string TakesModel::set_colour(ClipId take, std::optional<engine::Colour> colour)
{
    if (!project_.find_take(take)) {
        return {};
    }
    return editor_.edit("Set Take Colour", [&] { project_.set_take_colour(take, colour); });
}

template <class Make>
std::string TakesModel::remove_by(const char* name, Make make)
{
    // The rows over one that goes are one lower then: a row that is heard is found by its takes.
    std::vector<std::pair<TrackId, std::vector<ClipId>>> heard;
    for (const auto& [track, row] : listens_) {
        std::vector<ClipId>& takes = heard.emplace_back(track, std::vector<ClipId>{}).second;
        if (const auto* const there = row_of(track, row)) {
            std::ranges::transform(*there, std::back_inserter(takes), &TimelineClip::id);
        }
    }
    std::string refused = editor_.edit(name, make);
    if (!refused.empty()) {
        return refused;
    }
    selected_.reset();
    listens_.clear();
    for (const auto& [track, takes] : heard) {
        for (const ClipId take : takes) {
            if (const auto place = project_.find_take(take)) {
                listens_[track] = place->row;
                break;
            }
        }
    }
    if (!heard.empty()) {
        editor_.hand_over();
    }
    return refused;
}

std::string TakesModel::remove(ClipId take)
{
    if (!project_.find_take(take)) {
        return {};
    }
    return remove_by("Delete Take", [&] { project_.remove_take(take); });
}

std::string TakesModel::remove_selected()
{
    const auto what = selected();
    if (!what) {
        return "Select a take first.";
    }
    const std::vector<ClipId> takes = within(what->track, what->row, what->from, what->to);
    return remove_by(takes.size() == 1 ? "Delete Take" : "Delete Takes", [&] {
        for (const ClipId take : takes) {
            project_.remove_take(take);
        }
    });
}

bool TakesModel::can_remove_unused(const std::vector<TrackId>& tracks) const
{
    return std::ranges::any_of(tracks, [this](TrackId track) {
        const engine::Track* const of = track_of(track);
        return of != nullptr && std::ranges::any_of(of->takes, [&](const auto& row) {
                   return std::ranges::any_of(row, [&](const TimelineClip& take) {
                       return engine::parts_in_use(*of, take, project_.tempo_map()).empty();
                   });
               });
    });
}

std::string TakesModel::remove_unused(const std::vector<TrackId>& tracks)
{
    if (!can_remove_unused(tracks)) {
        return "The selected tracks use a part of each of their takes.";
    }
    return remove_by("Delete Unused Takes", [&] {
        for (const TrackId track : tracks) {
            if (track_of(track) != nullptr) {
                (void)project_.remove_unused_takes(track);
            }
        }
    });
}

CopiedClips TakesModel::copied()
{
    CopiedClips copied{.grooves = project_.grooves()};
    const auto what = selected();
    if (!what) {
        return copied;
    }
    const engine::Track& track = *track_of(what->track);
    CopiedClips::Row row{.midi = track.kind == engine::TrackKind::midi, .track = what->track};
    for (const ClipId id : within(what->track, what->row, what->from, what->to)) {
        const TimelineClip& take = *project_.find_take(id)->take;
        const Tick from = std::max(take.position, what->from);
        const Tick to = std::min(end_of(take), what->to);
        if (auto part = engine::with_edges(take, from, to, project_.tempo_map())) {
            if (take.position < from) {
                engine::cut_start(*part);
            }
            if (end_of(take) > to) {
                engine::cut_end(*part);
            }
            part->broken_off = false;
            row.clips.push_back(std::move(*part));
        }
    }
    if (row.clips.empty()) {
        return copied;
    }
    const Tick first = row.clips.front().position;
    for (TimelineClip& clip : row.clips) {
        clip.position -= first;
    }
    copied.rows.push_back(std::move(row));
    return copied;
}

} // namespace evenflow::app
