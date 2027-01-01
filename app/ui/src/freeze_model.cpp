// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/freeze_model.hpp>

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/freeze.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <optional>
#include <utility>

namespace evenflow::app {

using engine::TrackId;

namespace {

std::string percent(double part)
{
    return std::to_string(static_cast<int>(std::floor(part * 100.0))) + " %";
}

// "124", "124.5"
std::string bpm_text(engine::Tempo tempo)
{
    char text[16];
    (void)std::snprintf(text, sizeof text, "%.2f", tempo.bpm());
    std::string shown = text;
    shown.erase(shown.find_last_not_of('0') + 1);
    if (shown.back() == '.') {
        shown.pop_back();
    }
    return shown;
}

} // namespace

namespace {

std::string clips_text(std::size_t count)
{
    return std::to_string(count) + (count == 1 ? " clip" : " clips");
}

bool is_looped(const engine::Project& project, engine::ClipId clip)
{
    for (const engine::Track& track : project.tracks()) {
        for (const engine::Slot& slot : track.slots) {
            if (!slot.empty() && slot.clip->id == clip) {
                return slot.clip.audio() != nullptr ? slot.clip.audio()->loop
                                                    : slot.clip.midi()->loop;
            }
        }
    }
    return false;
}

std::size_t clips_of(const engine::Project& project, const engine::BounceChoice& choice)
{
    std::size_t count = choice.in_slots.size();
    for (const engine::TrackSpan& span : choice.spans) {
        count += engine::clips_in(project, span).size();
    }
    return count;
}

// Whether any of the parts has more than one clip.
bool has_several(const engine::Project& project, const engine::BounceChoice& choice)
{
    return std::ranges::any_of(choice.spans, [&project](const engine::TrackSpan& span) {
        return engine::clips_in(project, span).size() > 1;
    });
}

} // namespace

BounceOffer offer_of_clip(const engine::Project& project, engine::ClipId clip)
{
    return {.choice = {.spans = {}, .in_slots = {clip}},
            .what = clips_text(1),
            .loops = is_looped(project, clip)};
}

BounceOffer offer_of_spans(const engine::Project& project, std::vector<engine::TrackSpan> spans)
{
    BounceOffer offer{.choice = {.spans = std::move(spans), .in_slots = {}}, .what = {}};
    offer.what = clips_text(clips_of(project, offer.choice));
    offer.several = has_several(project, offer.choice);
    return offer;
}

BounceOffer offer_of_tracks(const engine::Project& project, const std::vector<TrackId>& tracks)
{
    BounceOffer offer;
    std::vector<TrackId> inside = tracks;
    for (const engine::Track& track : project.tracks()) {
        if (std::ranges::count(inside, track.id) == 0
            && (!track.group || std::ranges::count(inside, *track.group) == 0)) {
            continue;
        }
        inside.push_back(track.id); // what is in it comes later
        engine::BounceChoice all = engine::all_clips_of(project, track.id);
        std::ranges::move(all.spans, std::back_inserter(offer.choice.spans));
        std::ranges::move(all.in_slots, std::back_inserter(offer.choice.in_slots));
    }
    if (!tracks.empty()) {
        offer.what = project.track(tracks.front()).name;
        if (tracks.size() > 1) {
            offer.what += " and " + std::to_string(tracks.size() - 1)
                          + (tracks.size() == 2 ? " other" : " others");
        }
        offer.what += ", " + clips_text(clips_of(project, offer.choice));
    }
    offer.several = has_several(project, offer.choice);
    offer.loops = std::ranges::any_of(offer.choice.in_slots, [&project](engine::ClipId clip) {
        return is_looped(project, clip);
    });
    return offer;
}

FreezeModel::FreezeModel(ProjectEditor& editor, engine::Engine& engine)
    : project_(editor.project()), freezer_(editor, engine), bouncer_(editor, engine)
{
}

FreezeModel::State FreezeModel::state(TrackId id) const
{
    if (freezer_.is_waiting(id)) {
        return freezer_.progress_of(id) > 0.0 || freezer_.rendering() == id ? State::freezing
                                                                           : State::waits;
    }
    const auto track = std::ranges::find(project_.tracks(), id, &engine::Track::id);
    if (track == project_.tracks().end() || !track->frozen) {
        return State::not_frozen;
    }
    if (std::ranges::count(project_.tracks_to_freeze_again(), id) != 0) {
        return State::missing;
    }
    return engine::stretched_since_freezing(project_, id) ? State::stretched : State::frozen;
}

std::string FreezeModel::words(TrackId track) const
{
    switch (state(track)) {
    case State::not_frozen: return {};
    case State::waits: return "Waits";
    case State::freezing: return "Freezing " + percent(freezer_.progress_of(track));
    case State::frozen: return "Frozen";
    case State::stretched: return "Frozen, stretched";
    case State::missing: return "Frozen, missing";
    }
    return {};
}

std::vector<TrackId> FreezeModel::those(const std::vector<TrackId>& tracks, bool frozen) const
{
    std::vector<TrackId> found = freezer_.with_clips(tracks);
    std::erase_if(found, [&](TrackId id) { return project_.track(id).frozen != frozen; });
    return found;
}

bool FreezeModel::can_freeze(const std::vector<TrackId>& tracks) const
{
    return !busy() && !those(tracks, false).empty();
}

bool FreezeModel::can_unfreeze(const std::vector<TrackId>& tracks) const
{
    return !those(tracks, true).empty();
}

std::string FreezeModel::begin(const std::vector<TrackId>& tracks)
{
    if (bouncer_.running()) {
        return "Clips are being bounced. Freeze once that is done.";
    }
    doubt_.clear();
    for (const TrackId track : tracks) {
        if (const std::string doubt = engine::freeze_doubt(project_, track);
            !doubt.empty() && doubt_.empty()) {
            doubt_ = "\"" + project_.track(track).name + "\": " + doubt;
        }
    }
    const std::string refused = freezer_.begin(tracks);
    return !refused.empty() ? refused : "Frozen in the background. The tracks play on meanwhile.";
}

std::string FreezeModel::freeze(const std::vector<TrackId>& tracks)
{
    const std::vector<TrackId> found = those(tracks, false);
    return found.empty() ? "There is nothing to freeze." : begin(found);
}

std::string FreezeModel::freeze_again(const std::vector<TrackId>& tracks)
{
    const std::vector<TrackId> found = those(tracks, true);
    return found.empty() ? "Nothing there is frozen." : begin(found);
}

std::string FreezeModel::unfreeze(const std::vector<TrackId>& tracks)
{
    return freezer_.unfreeze(tracks);
}

std::string FreezeModel::remark(TrackId id) const
{
    switch (state(id)) {
    case State::missing: return "What was rendered of it is missing. Freeze it again.";
    case State::stretched: {
        const engine::Track& track = project_.track(id);
        const auto made_at = [&]() -> std::optional<engine::Tempo> {
            for (const engine::Slot& slot : track.slots) {
                if (!slot.empty() && slot.clip->frozen) {
                    return slot.clip->frozen->tempo;
                }
            }
            for (const engine::TimelineClip& clip : track.timeline) {
                if (clip.clip->frozen) {
                    return clip.clip->frozen->tempo;
                }
            }
            return std::nullopt;
        }();
        return made_at && *made_at != project_.tempo()
                   ? "Made at " + bpm_text(*made_at) + " BPM, now " + bpm_text(project_.tempo())
                         + ": stretched until it is frozen again"
                   : "Made at other tempos: stretched until it is frozen again";
    }
    case State::frozen: return engine::freeze_doubt(project_, id);
    default: return {};
    }
}

std::string FreezeModel::bounce(const engine::BounceChoice& choice,
                                const engine::BounceSettings& settings)
{
    if (freezer_.running()) {
        return "Tracks are being frozen. Bounce once that is done.";
    }
    const std::string refused = bouncer_.begin(choice, settings);
    return !refused.empty() ? refused : "Bounced in the background. Everything plays on meanwhile.";
}

double FreezeModel::progress() const
{
    return freezer_.running() ? freezer_.progress() : bouncer_.progress();
}

std::string FreezeModel::progress_words() const
{
    if (!busy()) {
        return {};
    }
    const TrackId id = freezer_.running() ? freezer_.rendering() : bouncer_.rendering();
    const auto track = std::ranges::find(project_.tracks(), id, &engine::Track::id);
    return std::string(freezer_.running() ? "Freezing" : "Bouncing")
           + (track != project_.tracks().end() ? " " + track->name : "") + ", "
           + percent(progress());
}

void FreezeModel::cancel()
{
    freezer_.cancel();
    bouncer_.cancel();
}

std::string FreezeModel::poll()
{
    if (freezer_.running()) {
        const std::string said = freezer_.poll();
        return freezer_.running() ? ""
               : !said.empty()    ? said
               : doubt_.empty()   ? "Frozen."
                                  : "Frozen. " + doubt_;
    }
    if (bouncer_.running()) {
        const std::string said = bouncer_.poll();
        return bouncer_.running() ? "" : !said.empty() ? said : "The clips are bounced.";
    }
    return {};
}

std::string FreezeModel::make_missing()
{
    const std::vector<TrackId> missing = project_.tracks_to_freeze_again();
    if (missing.empty() || busy()) {
        return {};
    }
    const std::string refused = freezer_.begin(missing);
    return !refused.empty() ? refused : "What was rendered of frozen tracks is missing, and is made again.";
}

} // namespace evenflow::app
