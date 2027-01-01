// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/freeze.hpp>

#include "clip_passes.hpp"
#include "rendered.hpp"

#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/consolidate.hpp>
#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace evenflow::engine {
namespace {

constexpr Tick far_away = std::numeric_limits<Tick>::max() / 4;

// The first track of which `has` is true.
std::optional<TrackId> holding(const Project& project, const std::function<bool(const Track&)>& has)
{
    const auto found = std::ranges::find_if(project.tracks(), has);
    return found != project.tracks().end() ? std::optional(found->id) : std::nullopt;
}

// What a curve has at each tick that the clip plays, one pass after the other, from `begin` on.
AutomationPoints as_heard(const AutomationPoints& points, const DestinationRange& range,
                          const ClipPath& path, Tick length, Tick begin)
{
    AutomationPoints heard;
    const auto lasts = static_cast<Tick>(
        std::ceil(path.curve_at(static_cast<double>(length)) - 1.0e-6));
    for_each_pass(path.start, path.loops, path.loop_begin, path.loop_end, lasts,
                  [&](Tick place, Tick at, Tick pass) {
                      append_part(heard, part_of(points, range, place, place + pass), at);
                  });
    return with_ticks(std::move(heard), [&](Tick at) {
        return begin
               + std::min(static_cast<Tick>(std::llround(path.on_at(static_cast<double>(at)))),
                          length);
    });
}

// The clip that plays what was rendered of this one.
AudioClip rendered_clip(const AnyClip& clip, const ClipPath& path)
{
    AudioClip made;
    static_cast<ClipBasics&>(made) = *clip.operator->();
    made.frozen.reset();
    made.groove.reset();
    made.loop = false;
    made.loop_start.reset();
    made.loop_length.reset();
    if (!clip->frozen || !clip->frozen->audio) {
        return made; // which is offline
    }
    const FrozenSound& sound = *clip->frozen;
    made.file = sound.file;
    made.audio = sound.audio;
    made.declick = false; // its ends are as they were rendered
    made.stretch = true;
    made.stretch_mode = StretchMode::high_quality;
    made.stretcher_rests = true;
    made.anchors = sound.anchors;
    made.source_tempo = sound.tempo;
    made.start_tick = sound.begin;
    // What comes next waits for the clip, and not for its tail.
    made.end_tick = made.next_action == NextAction{} ? sound.end : sound.tail;
    if (sound.loop_begin) {
        made.loop = true;
        made.loop_start = sound.loop_begin;
        made.loop_length = sound.end - *sound.loop_begin;
    }
    const Tick length = sound.end - sound.begin;
    for (ClipCurve& curve : made.curves) {
        if (!curve.length) {
            curve.points = std::make_shared<const AutomationPoints>(
                as_heard(*curve.points, ClipCurve::range, path, length, sound.begin));
        }
    }
    return made;
}

// The track that a Source is on, perhaps Main; none for what is the Project's.
std::optional<TrackId> owner_of(const Project& project, const ModulationSource& source)
{
    struct Owner {
        const Project& project;
        std::optional<TrackId> operator()(const ModuleOutput& from) const
        {
            return project.modulator_owner(from.module).track;
        }
        std::optional<TrackId> operator()(const VoiceSource& from) const
        {
            return holding(project, [&](const Track& each) {
                return each.device(from.device) != nullptr;
            });
        }
        std::optional<TrackId> operator()(const OpenGateSource& from) const
        {
            return holding(project, [&](const Track& each) {
                return each.device(from.device) != nullptr;
            });
        }
        std::optional<TrackId> operator()(MacroId from) const
        {
            return holding(project, [&](const Track& each) {
                return find_macro(each.devices, from) != nullptr;
            });
        }
        std::optional<TrackId> operator()(const NoteValueSource& from) const { return from.track; }
        std::optional<TrackId> operator()(const LaunchSource& from) const { return from.track; }
        std::optional<TrackId> operator()(const TransportSource&) const { return std::nullopt; }
    };
    return std::visit(Owner{project}, source);
}

// The Project with nothing but this track and those that it can hear: each track is rendered by
// itself, and 64 of them would otherwise play the Devices of 64 tracks each, with the Groups and
// Returns they go to. Where what it hears is not certain they all stay.
Project with_what_it_hears(const Project& project, TrackId id)
{
    bool certain = project.notes_cables().empty();
    std::vector<std::pair<TrackId, TrackId>> ways; // from one that plays to one that hears it
    const auto add = [&](std::optional<TrackId> from, std::optional<TrackId> to) {
        if (!from || from == to) {
            return;
        }
        if (!to || *from == main_track || *to == main_track) {
            certain = false; // it may come from there to any
        } else {
            ways.emplace_back(*from, *to);
        }
    };
    for (const Track& track : project.tracks()) {
        certain = certain && !track.audio_input.main;
        add(track.audio_input.track, track.id);
        add(track.midi_input.track, track.id);
        if (track.group) {
            add(track.id, track.group);
        }
        for (const Send& send : track.sends) {
            add(track.id, send.to);
        }
        if (track.audio_output.kind == AudioOutput::Kind::track) {
            add(track.id, track.audio_output.track);
        }
        if (track.midi_output && track.midi_output->track) {
            add(track.id, track.midi_output->track);
        }
        for_each_device(track.devices, [&](const Device& device) {
            if (const Sidechain* const sidechain = sidechain_of(device)) {
                add(sidechain->source, track.id);
            }
        });
        for_each_modulators(track, [&](const std::vector<Modulator>& modulators, const auto&) {
            for (const Modulator& modulator : modulators) {
                if (const Follower* const follower = modulator.follower()) {
                    add(follower->source, track.id);
                }
            }
        });
        for (const TimelineClip& clip : track.timeline) {
            for (const ClipAutomation& automation : clip.clip->automation) {
                add(track.id, project.track_of(automation.curve.destination));
            }
        }
    }
    for (const Modulator& modulator : project.modulators()) {
        certain = certain && modulator.follower() == nullptr; // what it hears may move any
    }
    for (const ModulationAmount& amount : project.amounts()) {
        add(owner_of(project, amount.source), project.track_of(amount.destination));
    }
    Project alone = project;
    if (!certain) {
        return alone;
    }
    std::vector<TrackId> heard{id};
    for (std::size_t n = 0; n < heard.size(); ++n) {
        for (const auto& [from, to] : ways) {
            if (to == heard[n] && std::ranges::count(heard, from) == 0) {
                heard.push_back(from);
            }
        }
    }
    std::vector<TrackId> others;
    for (const Track& track : project.tracks()) {
        if (std::ranges::count(heard, track.id) != 0) {
            continue;
        }
        if (track.kind == TrackKind::group) {
            alone.ungroup(track.id); // and what it holds may be heard
        } else {
            others.push_back(track.id);
        }
    }
    for (const TrackId other : others) {
        alone.remove_track(other);
    }
    while (!alone.main().devices.empty()) {
        alone.remove_device(main_track, id_of(alone.main().devices.back()));
    }
    return alone;
}

} // namespace

bool can_play(const AnyClip& clip)
{
    return !clip.empty() && clip->active && (clip.audio() == nullptr || !clip.audio()->offline());
}

std::filesystem::path free_name(const std::filesystem::path& folder, const std::string& name,
                                const std::vector<std::filesystem::path>& taken)
{
    for (int n = 1;; ++n) {
        auto file = folder / path_from_utf8(as_file_name(name) + " " + std::to_string(n) + ".wav");
        std::error_code none;
        if (!std::filesystem::exists(file, none) && std::ranges::count(taken, file) == 0) {
            return file;
        }
    }
}

Project grid_alone(const Project& project)
{
    Project grid = project;
    grid.set_tempo_changes({{.tick = 0, .tempo = project.tempo()}});
    for (const Track& each : project.tracks()) {
        if (!each.timeline.empty()) {
            grid.clear_timeline(each.id, 0, far_away);
        }
        for (const Slot& slot : each.slots) {
            if (!slot.empty()) {
                grid.set_clip_launch_quantization(slot.clip->id, std::nullopt);
            }
        }
    }
    grid.set_next_actions(false);
    grid.set_launch_quantization(LaunchQuantization::none());
    return grid;
}

SlotLength slot_length(const Project& project, ClipId clip)
{
    const ClipPath path = path_of(project.as_on_timeline(clip), TempoMap(project.tempo()));
    if (!path.loops) {
        return {.length = path.lasts};
    }
    const Tick first = path.loop_end - path.start;
    return {.length = first + path.loop_end - path.loop_begin,
            .loop_begin = first,
            .before_loop = std::max(path.loop_begin - path.start, Tick{0})};
}

Tick length_with_tail(const TempoMap& song, Tick from, Tick length, const AudioData& audio)
{
    const double seconds = song.seconds_at(static_cast<double>(from))
                           + static_cast<double>(audio.frames())
                                 / static_cast<double>(audio.sample_rate());
    return std::max(length, static_cast<Tick>(std::floor(song.tick_at(seconds))) - from);
}

AudioClip rendered_in_slot(const Project& project, const AnyClip& clip)
{
    if (!clip->frozen) {
        return rendered_clip(clip, {});
    }
    const ClipPath path = path_of(project.as_on_timeline(clip->id), TempoMap(project.tempo()));
    AudioClip made = rendered_clip(clip, path);
    const FrozenSound& sound = *clip->frozen;
    for (ClipAutomation& automation : made.automation) {
        const auto reach = destination_reach(project, {}, automation.curve.destination);
        if (!automation.length && reach) {
            automation.curve = AutomationLane(automation.curve.destination,
                                              as_heard(automation.curve.points(), reach->range, path,
                                                       sound.end - sound.begin, sound.begin));
        }
    }
    return made;
}

std::string freeze_refusal(const Project& project, TrackId id)
{
    const Track& track = project.track(id);
    if (track.kind != TrackKind::audio && track.kind != TrackKind::midi) {
        return "Only a track with clips can be frozen.";
    }
    if (track.frozen) {
        return "The track is frozen already.";
    }
    if (!track.has_sound()) {
        return "The track has no Instrument, so there is no sound of it to freeze.";
    }
    return {};
}

std::string freeze_doubt(const Project& project, TrackId id)
{
    const Track& track = project.track(id);
    std::vector<TrackId> others;
    const auto add = [&](std::optional<TrackId> other) {
        if (other && *other != id && std::ranges::count(others, *other) == 0) {
            others.push_back(*other);
        }
    };
    for_each_device(track.devices, [&add](const Device& device) {
        if (const Sidechain* const sidechain = sidechain_of(device)) {
            add(sidechain->source);
        }
    });
    for (const ModulationAmount& amount : project.amounts()) {
        // Its strip goes on working.
        if (project.track_of(amount.destination) == id
            && !std::holds_alternative<TrackVolumeDestination>(amount.destination)
            && !std::holds_alternative<TrackPanDestination>(amount.destination)
            && !std::holds_alternative<TrackMuteDestination>(amount.destination)
            && !std::holds_alternative<SendLevelDestination>(amount.destination)) {
            add(owner_of(project, amount.source));
        }
    }
    std::string names;
    for (const TrackId other : others) {
        names += (names.empty() ? "\"" : ", \"")
                 + (other == main_track ? std::string("Main") : project.track(other).name) + "\"";
    }
    return names.empty() ? names
                         : "It may sound different: its Devices also follow " + names + ".";
}

bool stretched_since_freezing(const Project& project, TrackId id)
{
    // Whether it takes as long from its start to each Anchor, and to its end, as in the file.
    const auto stretched = [](const FrozenSound& sound, const TempoMap& song, Tick position) {
        if (!sound.audio || sound.anchors.size() < 2) {
            return false;
        }
        const double rate = sound.audio->sample_rate();
        const auto second_in_file = [&](Tick tick) {
            std::size_t n = 1;
            while (n + 1 < sound.anchors.size() && sound.anchors[n].tick < tick) {
                ++n;
            }
            const Anchor& a = sound.anchors[n - 1];
            const Anchor& b = sound.anchors[n];
            const double part =
                static_cast<double>(tick - a.tick) / static_cast<double>(b.tick - a.tick);
            return (static_cast<double>(a.sample)
                    + part * (static_cast<double>(b.sample) - static_cast<double>(a.sample)))
                   / rate;
        };
        const auto differs = [&](Tick tick) {
            const double here = song.seconds_at(static_cast<double>(position + tick - sound.begin))
                                - song.seconds_at(static_cast<double>(position));
            constexpr double nothing_heard = 0.0005;
            return std::abs(here - second_in_file(tick) + second_in_file(sound.begin))
                   > nothing_heard;
        };
        return differs(sound.end) || std::ranges::any_of(sound.anchors, [&](const Anchor& each) {
                   return each.tick > sound.begin && each.tick < sound.end && differs(each.tick);
               });
    };
    const Track& track = project.track(id);
    const TempoMap grid(project.tempo());
    return track.frozen
           && (std::ranges::any_of(track.slots,
                                   [&](const Slot& slot) {
                                       return !slot.empty() && slot.clip->frozen
                                              && stretched(*slot.clip->frozen, grid, 0);
                                   })
               || std::ranges::any_of(track.timeline, [&](const TimelineClip& clip) {
                      return clip.clip->frozen
                             && stretched(*clip.clip->frozen, project.tempo_map(), clip.position);
                  }));
}

FreezePlan freeze_plan(const Project& project, TrackId id, const FreezeSettings& settings)
{
    if (const std::string refused = freeze_refusal(project, id); !refused.empty()) {
        throw std::invalid_argument("Project: " + refused);
    }
    const Track& track = project.track(id);
    const std::filesystem::path folder = project.folder() / "media" / "frozen";
    FreezePlan plan;
    std::vector<std::filesystem::path> files = settings.taken;
    const auto add = [&](Project copy, RenderedPart part, Tick to) {
        part.file = files.emplace_back(free_name(folder, track.name, files));
        ExportSettings render;
        render.files = {{.path = part.file, .track = id, .before_strip = true}};
        render.to = to;
        if (!part.loop_begin) {
            render.tail = settings.tail;
        }
        render.format = {.kind = AudioFileKind::wav, .bits = 32};
        render.sample_rate = settings.sample_rate;
        render.block_frames = settings.block_frames;
        if (part.in_slot) {
            render.launch = ExportSettings::Launch{.track = id, .clip = *part.in_slot};
        }
        plan.jobs.push_back(
            {.project = std::move(copy), .settings = std::move(render), .part = std::move(part)});
    };

    const TempoMap& song = project.tempo_map();
    Tick end = 0;
    for (const TimelineClip& clip : track.timeline) {
        if (can_play(clip.clip)) {
            end = std::max(end, clip.end(song));
        }
    }
    if (end > 0) {
        add(with_what_it_hears(project, id), {.file = {}, .length = end}, end);
    }

    // A clip in a Slot is played at the tempo that the Project begins with, and nothing else.
    std::optional<Project> grid;
    for (const Slot& slot : track.slots) {
        if (!can_play(slot.clip)) {
            continue;
        }
        if (!grid) {
            grid = with_what_it_hears(grid_alone(project), id);
        }
        const SlotLength lasts = slot_length(project, slot.clip->id);
        add(*grid,
            {.file = {},
             .in_slot = slot.clip->id,
             .length = lasts.length,
             .loop_begin = lasts.loop_begin},
            lasts.length);
    }
    return plan;
}

void Project::freeze(TrackId id, const std::vector<RenderedPart>& parts)
{
    if (const std::string refused = freeze_refusal(*this, id); !refused.empty()) {
        throw std::invalid_argument("Project: " + refused);
    }
    Track frozen = track(id); // so that nothing is done when a file cannot be read
    const SoundOpener open = sound_opener();
    for (const RenderedPart& part : parts) {
        FrozenSound sound;
        sound.file = part.file.lexically_relative(folder_);
        sound.audio = open(part.file);
        sound.tempo = tempo();
        const TempoMap still({{.tick = 0, .tempo = tempo()}}, tempo_map_.signatures());
        const TempoMap& song = part.in_slot ? still : tempo_map_;
        const Tick whole = length_with_tail(song, 0, part.length, *sound.audio);
        sound.anchors = anchors_of_part(song, 0, whole, sound.audio->sample_rate(),
                                        sound.audio->frames());
        if (part.in_slot) {
            sound.tail = part.length;
            sound.end = part.loop_begin ? part.length : whole;
            sound.loop_begin = part.loop_begin;
            for (Slot& slot : frozen.slots) {
                if (!slot.empty() && slot.clip->id == *part.in_slot) {
                    slot.clip->frozen = sound;
                }
            }
            continue;
        }
        // Each has what is heard until the next begins.
        Tick until = whole;
        for (auto clip = frozen.timeline.rbegin(); clip != frozen.timeline.rend(); ++clip) {
            if (can_play(clip->clip)) {
                sound.begin = clip->position;
                sound.end = until;
                sound.tail = std::min(until, clip->end(song));
                clip->clip->frozen = sound;
                until = clip->position;
            }
        }
    }
    frozen.frozen = true;
    tracks_[position_of(id)] = std::move(frozen);
}

void Project::unfreeze(TrackId id)
{
    Track& track = tracks_[position_of(id)];
    track.frozen = false;
    for (Slot& slot : track.slots) {
        if (!slot.empty()) {
            slot.clip->frozen.reset();
        }
    }
    for (TimelineClip& clip : track.timeline) {
        clip.clip->frozen.reset();
    }
}

void Project::load_frozen()
{
    const SoundOpener open = sound_opener();
    std::map<std::filesystem::path, std::shared_ptr<const AudioData>> opened;
    const auto load = [&](auto& holder) {
        if (holder.clip.empty() || !holder.clip->frozen) {
            return;
        }
        FrozenSound& sound = *holder.clip->frozen;
        const auto [there, first] = opened.try_emplace(sound.file);
        if (first) {
            try {
                there->second = open(folder_ / sound.file);
            } catch (const std::exception&) {
                there->second = nullptr; // it is made again
            }
        }
        sound.audio = there->second;
    };
    for (Track& track : tracks_) {
        std::ranges::for_each(track.slots, load);
        std::ranges::for_each(track.timeline, load);
    }
}

std::vector<TrackId> Project::tracks_to_freeze_again() const
{
    std::vector<TrackId> found;
    const auto lacks = [](const auto& holder) {
        return can_play(holder.clip) && (!holder.clip->frozen || !holder.clip->frozen->audio);
    };
    for (const Track& track : tracks_) {
        if (track.frozen
            && (std::ranges::any_of(track.slots, lacks)
                || std::ranges::any_of(track.timeline, lacks))) {
            found.push_back(track.id);
        }
    }
    return found;
}

std::set<std::filesystem::path> Project::frozen_files() const
{
    std::set<std::filesystem::path> files;
    const auto add = [&files](const auto& holder) {
        if (!holder.clip.empty() && holder.clip->frozen) {
            files.insert(holder.clip->frozen->file);
        }
    };
    for (const Track& track : tracks_) {
        std::ranges::for_each(track.slots, add);
        std::ranges::for_each(track.timeline, add);
    }
    return files;
}

bool Project::any_frozen() const noexcept
{
    return std::ranges::any_of(tracks_, &Track::frozen);
}

Project Project::as_played() const
{
    Project played = *this;
    for (Track& track : played.tracks_) {
        if (!track.frozen) {
            continue;
        }
        track.frozen = false;
        track.kind = TrackKind::audio;
        track.devices.clear();
        track.takes.clear();
        track.midi_input = {};
        track.midi_output.reset();
        track.audio_input = {};
        // No notes come out of it, nor go into it.
        for (Track& other : played.tracks_) {
            if (other.midi_input.track == track.id) {
                other.midi_input.track.reset();
            }
            if (other.midi_output && other.midi_output->track == track.id) {
                other.midi_output.reset();
            }
        }
    }
    for (std::size_t n = 0; n < tracks_.size(); ++n) {
        if (!tracks_[n].frozen) {
            continue;
        }
        Track& track = played.tracks_[n];
        for (Slot& slot : track.slots) {
            if (slot.empty()) {
                continue;
            }
            slot.clip = rendered_in_slot(*this, slot.clip);
        }
        for (TimelineClip& clip : track.timeline) {
            const Tick length = clip.clip->frozen
                                    ? clip.clip->frozen->end - clip.clip->frozen->begin
                                    : clip.end(tempo_map_) - clip.position;
            clip.clip = rendered_clip(clip.clip, path_of(clip, tempo_map_));
            clip.length = length;
            clip.fade_in = {};
            clip.fade_out = {};
            clip.crossfade.reset();
        }
    }
    played.make_whole();
    return played;
}

} // namespace evenflow::engine
