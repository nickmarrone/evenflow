// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/bounce.hpp>

#include "rendered.hpp"
#include "track_routes.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <stdexcept>
#include <utility>

namespace evenflow::engine {
namespace {

struct SlotPlace {
    TrackId track{};
    std::size_t scene = 0;
    const AnyClip* clip = nullptr;
};
std::optional<SlotPlace> slot_with(const Project& project, ClipId id)
{
    for (const Track& track : project.tracks()) {
        for (std::size_t scene = 0; scene < track.slots.size(); ++scene) {
            const Slot& slot = track.slots[scene];
            if (!slot.empty() && slot.clip->id == id) {
                return SlotPlace{.track = track.id, .scene = scene, .clip = &slot.clip};
            }
        }
    }
    return std::nullopt;
}

// The parts of the Timeline that become a clip each.
std::vector<TrackSpan> parts_of(const Project& project, const TrackSpan& span, bool as_one)
{
    std::vector<TimelineClip> clips = clips_in(project, span);
    std::erase_if(clips, [](const TimelineClip& clip) { return !can_play(clip.clip); });
    if (clips.empty()) {
        return {};
    }
    if (as_one) {
        return {span};
    }
    std::vector<TrackSpan> parts;
    for (std::size_t n = 0; n < clips.size(); ++n) {
        Tick to = std::min(clips[n].end(project.tempo_map()), span.to);
        if (n + 1 < clips.size()) {
            to = std::min(to, clips[n + 1].position);
        }
        parts.push_back(
            {.track = span.track, .from = std::max(clips[n].position, span.from), .to = to});
    }
    return parts;
}

// Whether what is not bounced of the track would sound different, or not at all, once the
// Devices are gone.
bool changes_the_rest(const Track& track, const BounceSettings& settings)
{
    return track.kind == TrackKind::midi
           || (settings.tap == BounceTap::after_effects && !track.devices.empty());
}

std::string refusal_of(const Track& track)
{
    if (track.kind != TrackKind::audio && track.kind != TrackKind::midi) {
        return "Only clips can be bounced.";
    }
    return track.has_sound()
               ? std::string()
               : "\"" + track.name + "\" has no Instrument, so there is no sound of it to bounce.";
}

// As its clips are to be rendered.
Project as_tapped(const Project& project, TrackId id, BounceTap tap)
{
    Project copy = project;
    if (copy.track(id).frozen) {
        copy.unfreeze(id);
    }
    if (tap == BounceTap::before_effects) {
        const std::vector<Device> devices = copy.track(id).devices;
        for (const Device& device : devices) {
            if (is_audio_effect(device)) {
                copy.remove_device(id, id_of(device));
            }
        }
    }
    // After its strip a solo elsewhere silences it, as it does in an export (BNC-3).
    const bool others_count = tap == BounceTap::after_strip
                              && std::ranges::any_of(project.tracks(), [](const Track& track) {
                                     return track.mixer.solo;
                                 });
    return others_count ? copy : with_what_it_hears(copy, id);
}

} // namespace

BounceChoice all_clips_of(const Project& project, TrackId id)
{
    BounceChoice all;
    const Track& track = project.track(id);
    for (const Slot& slot : track.slots) {
        if (can_play(slot.clip)) {
            all.in_slots.push_back(slot.clip->id);
        }
    }
    std::vector<ClipId> placed;
    for (const TimelineClip& clip : track.timeline) {
        if (can_play(clip.clip)) {
            placed.push_back(clip.id());
        }
    }
    if (const auto span = span_of(project, id, placed)) {
        all.spans.push_back(*span);
    }
    return all;
}

std::string bounce_refusal(const Project& project, const BounceChoice& choice,
                           const BounceSettings& settings)
{
    if (settings.in_place && settings.tap == BounceTap::after_strip) {
        return "What is taken after the strip goes to a new track, or it would go through the "
               "strip twice.";
    }
    std::vector<TrackId> tracks;
    const auto add = [&tracks](TrackId track) {
        if (std::ranges::count(tracks, track) == 0) {
            tracks.push_back(track);
        }
    };
    for (const TrackSpan& span : choice.spans) {
        if (!parts_of(project, span, settings.as_one).empty()) {
            add(span.track);
        }
    }
    for (const ClipId clip : choice.in_slots) {
        if (const auto place = slot_with(project, clip); place && can_play(*place->clip)) {
            add(place->track);
        }
    }
    if (tracks.empty()) {
        return "There are no clips to bounce.";
    }
    for (const TrackId id : tracks) {
        const Track& track = project.track(id);
        if (std::string why = refusal_of(track); !why.empty()) {
            return why;
        }
        if (!settings.in_place || !changes_the_rest(track, settings)) {
            continue;
        }
        const BounceChoice all = all_clips_of(project, id);
        const bool slots = std::ranges::all_of(all.in_slots, [&](ClipId clip) {
            return std::ranges::count(choice.in_slots, clip) != 0;
        });
        const bool timeline = std::ranges::all_of(all.spans, [&](const TrackSpan& whole) {
            return std::ranges::any_of(choice.spans, [&whole](const TrackSpan& span) {
                return span.track == whole.track && span.from <= whole.from && span.to >= whole.to;
            });
        });
        if (!slots || !timeline) {
            return "In place, the Devices of \"" + track.name
                   + "\" go, so all its clips have to be bounced. Bounce the track, or these clips "
                     "to a new track.";
        }
    }
    return {};
}

std::vector<BounceJob> bounce_plan(const Project& project, const BounceChoice& choice,
                                   const BounceSettings& settings)
{
    if (const std::string refused = bounce_refusal(project, choice, settings); !refused.empty()) {
        throw std::invalid_argument("Project: " + refused);
    }
    std::vector<BounceJob> jobs;
    std::vector<std::filesystem::path> files;
    const auto add = [&](const Project& from, BouncedPart part, const std::string& name, Tick begin,
                         Tick to) {
        part.file = files.emplace_back(
            free_name(project.folder() / "media", name + " bounced", files));
        ExportSettings render;
        render.files = {{.path = part.file,
                         .track = part.span.track,
                         .before_strip = settings.tap != BounceTap::after_strip}};
        render.from = begin;
        render.to = to;
        if (settings.tail && !part.loop_begin) {
            render.tail = settings.most_tail;
        }
        render.format = {.kind = AudioFileKind::wav, .bits = 32};
        render.sample_rate = settings.sample_rate;
        render.block_frames = settings.block_frames;
        if (part.in_slot) {
            render.launch = ExportSettings::Launch{.track = part.span.track, .clip = *part.in_slot};
        }
        jobs.push_back({.project = from, .settings = std::move(render), .part = std::move(part)});
    };
    for (const TrackSpan& span : choice.spans) {
        const std::vector<TrackSpan> parts = parts_of(project, span, settings.as_one);
        if (parts.empty()) {
            continue;
        }
        const Project tapped = as_tapped(project, span.track, settings.tap);
        for (const TrackSpan& part : parts) {
            add(tapped, {.file = {}, .span = part, .loop_begin = {}},
                clips_in(project, part).front().clip->name, part.from, part.to);
        }
    }
    std::map<TrackId, Project> grids; // of each track
    for (const ClipId clip : choice.in_slots) {
        const auto place = slot_with(project, clip);
        if (!place || !can_play(*place->clip)) {
            continue;
        }
        auto grid = grids.find(place->track);
        if (grid == grids.end()) {
            grid = grids.emplace(place->track,
                                 grid_alone(as_tapped(project, place->track, settings.tap)))
                       .first;
        }
        const SlotLength lasts = slot_length(project, clip);
        add(grid->second,
            {.file = {},
             .span = {.track = place->track},
             .in_slot = clip,
             .length = lasts.length,
             .loop_begin = lasts.loop_begin,
             .before_loop = lasts.before_loop},
            (*place->clip)->name, 0, lasts.length);
    }
    return jobs;
}

std::vector<ClipId> put_bounced(Project& project, const std::vector<BouncedPart>& parts,
                                const BounceSettings& settings)
{
    struct Made {
        const BouncedPart* part = nullptr;
        TimelineClip clip;
        std::size_t scene = 0;
    };
    const TempoMap song = project.tempo_map();
    // All of them first, while what they were made of is there.
    std::vector<Made> made;
    for (const BouncedPart& part : parts) {
        if (!part.in_slot) {
            TimelineClip clip = consolidated_audio(project, part.span, part.file);
            AudioClip& audio = *clip.clip.audio();
            const Tick length = part.span.to - part.span.from;
            Tick whole = length;
            if (settings.tail) {
                whole = length_with_tail(song, part.span.from, length, *audio.audio);
            }
            if (settings.in_place) {
                // As far as the next clip, which stays, or has been bounced itself.
                for (const TimelineClip& next : project.track(part.span.track).timeline) {
                    if (next.position >= part.span.to) {
                        whole = std::min(whole, next.position - part.span.from);
                    }
                }
            } else {
                audio.curves.clear(); // for the Sources of the other track
            }
            audio.anchors = anchors_of_part(song, part.span.from, part.span.from + whole,
                                            audio.audio->sample_rate(), audio.audio->frames());
            audio.end_tick = whole;
            clip.length = whole;
            made.push_back({.part = &part, .clip = std::move(clip)});
            continue;
        }
        const auto place = slot_with(project, *part.in_slot);
        if (!place) {
            throw std::out_of_range("Project: no such clip");
        }
        const TimelineClip read = project.read_audio_clip(part.file, false, MediaStorage::copy);
        const AudioClip& file = *read.clip.audio();
        const TempoMap still({{.tick = 0, .tempo = project.tempo()}}, song.signatures());
        const Tick whole = settings.tail && !part.loop_begin
                               ? length_with_tail(still, 0, part.length, *file.audio)
                               : part.length;
        AnyClip of = *place->clip;
        of->frozen = FrozenSound{.file = file.file,
                                 .audio = file.audio,
                                 .anchors = anchors_of_part(still, 0, whole,
                                                            file.audio->sample_rate(),
                                                            file.audio->frames()),
                                 .tempo = project.tempo(),
                                 .begin = 0,
                                 .end = whole,
                                 .tail = part.length,
                                 .loop_begin = part.loop_begin};
        AudioClip clip = rendered_in_slot(project, of);
        clip.name = file.name;
        clip.overview = file.overview;
        clip.found_transients = file.found_transients;
        if (part.loop_begin && settings.first_pass) {
            clip.loop_start = part.before_loop;
            clip.loop_length = *part.loop_begin - part.before_loop;
            clip.end_tick = part.loop_begin;
        } else if (part.loop_begin) {
            clip.start_tick = *part.loop_begin; // what is before it is still in the file
        }
        if (!settings.in_place) {
            clip.curves.clear();
            clip.automation.clear();
        }
        TimelineClip in_slot;
        in_slot.length = whole;
        in_slot.clip = std::move(clip);
        made.push_back({.part = &part, .clip = std::move(in_slot), .scene = place->scene});
    }

    std::map<TrackId, TrackId> tracks; // where those of a track go
    for (const Made& each : made) {
        const TrackId from = each.part->span.track;
        if (tracks.contains(from)) {
            continue;
        }
        TrackId to = from;
        if (settings.in_place) {
            project.leave_out_bounced(from, settings.tap == BounceTap::after_effects);
        } else {
            to = project.add_track_for_bounce(from, project.track(from).name + " bounced",
                                              settings.tap != BounceTap::after_strip);
        }
        tracks.emplace(from, to);
    }
    std::vector<ClipId> ids;
    for (Made& each : made) {
        const TrackId to = tracks.at(each.part->span.track);
        if (each.part->in_slot) {
            ids.push_back(project.put_in_slot(to, each.scene, each.clip));
        } else {
            project.clear_timeline(to, each.part->span.from, each.part->span.to);
            ids.push_back(project.place_clip(to, std::move(each.clip), each.part->span.from));
        }
    }
    return ids;
}

} // namespace evenflow::engine
