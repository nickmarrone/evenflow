// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/rendered_from.hpp>

#include "track_routes.hpp"

#include <algorithm>
#include <utility>

namespace evenflow::engine {
namespace {

template <typename Named> void unname(Named& each)
{
    each.name.clear();
    each.colour.reset();
}

void leave_out_looks(Track& track)
{
    unname(track);
    track.takes.clear();
    track.placed_as_heard = false;
    track.perform_controls.clear();
    // What is played live is not rendered; the notes of another track are.
    track.midi_input.port.reset();
    track.midi_input.channel.reset();
    const auto of_clip = [](AnyClip& clip) {
        if (!clip.empty()) {
            unname(*clip.operator->());
            clip->time_signature.reset();
            // Each is launched by itself, at once (FRZ-3).
            clip->launch_quantization.reset();
            clip->launch_mode = {};
            clip->legato = false;
            clip->next_action = {};
        }
    };
    for (Slot& slot : track.slots) {
        of_clip(slot.clip);
        slot.stop_mark = true;
    }
    for (TimelineClip& clip : track.timeline) {
        of_clip(clip.clip);
    }
    for_each_modulators(track, [](std::vector<Modulator>& modulators, const auto&) {
        std::ranges::for_each(modulators, unname<Modulator>);
    });
    for_each_device(track.devices, [](Device& device) {
        if (auto* const stack = std::get_if<StackDevice>(&device)) {
            unname(*stack);
            std::ranges::for_each(stack->macros, unname<Macro>);
            std::ranges::for_each(stack->layers, unname<Layer>);
        }
    });
}

// A track without what goes on working when it is frozen.
void leave_out_strip(Track& track)
{
    track.mixer = {};
    track.sends.clear();
    track.audio_output = {};
    track.group.reset();
}

} // namespace

RenderedFrom::Contents RenderedFrom::contents_of(const Project& project,
                                                 std::span<const TrackId> tracks, Tap tap)
{
    const std::vector<Route> ways = routes(project);
    std::vector<TrackId> heard;
    bool all = false;
    for (const TrackId id : tracks) {
        if (const auto of_it = heard_by(ways, id); of_it) {
            heard.insert(heard.end(), of_it->begin(), of_it->end());
        } else {
            all = true;
        }
    }
    const auto counts = [&](std::optional<TrackId> track) {
        return all || (track && std::ranges::count(heard, *track) != 0);
    };
    // Whether the strips are heard: of the tracks themselves, or of one that another hears. Of
    // several that are rendered each by itself none hears another by being one of them.
    const bool strips = all || tap == Tap::after_strip
                        || heard.size() > tracks.size();

    Contents found;
    found.strips = strips;
    found.song = project.tempo_map();
    found.tuning = project.tuning();
    found.scale = project.scale();
    found.groove_amount = project.groove_amount();
    found.cv_limit = project.cv_limit();
    for (const Track& track : project.tracks()) {
        if (counts(track.id)) {
            found.tracks.push_back(&track);
        }
        // After the strip a solo elsewhere silences it (BNC-3).
        if (tap == Tap::after_strip && track.mixer.solo) {
            found.soloed.push_back(track.id);
        }
    }
    if (all) {
        found.tracks.push_back(&project.main());
    }
    if (strips) {
        found.crossfader = project.crossfader();
    }
    const auto moves_it = [&](const ModulationDestination& destination) {
        if (!strips && is_of_strip(destination)) {
            return false;
        }
        const std::optional<TrackId> track = project.track_of(destination);
        if (track == main_track && !all) {
            return std::holds_alternative<GrooveAmountDestination>(destination)
                   || (strips && std::holds_alternative<CrossfaderDestination>(destination));
        }
        return !track || counts(track); // what is no track's may reach any
    };
    bool of_the_project = all;
    for (const ModulationAmount& amount : project.amounts()) {
        if (moves_it(amount.destination)) {
            found.amounts.push_back(amount);
            of_the_project = of_the_project || !track_of_source(project, amount.source);
        }
    }
    if (of_the_project) {
        found.modulators = project.modulators();
        std::ranges::for_each(found.modulators, unname<Modulator>);
    }
    for (const AutomationLane& lane : project.lanes()) {
        if (moves_it(lane.destination)) {
            found.lanes.push_back(lane);
        }
    }
    for (const NotesCable& cable : project.notes_cables()) {
        if (moves_it(NotesJackDestination{.to = cable.to})) {
            found.cables.push_back(cable);
        }
    }
    const auto uses = [&found](GrooveId groove) {
        const auto in = [groove](const auto& holder) {
            return !holder.clip.empty() && holder.clip->groove
                   && holder.clip->groove->groove == groove;
        };
        return std::ranges::any_of(found.tracks, [&in](const Track* track) {
            return std::ranges::any_of(track->slots, in)
                   || std::ranges::any_of(track->timeline, in);
        });
    };
    for (const Groove& groove : project.grooves()) {
        if (uses(groove.id)) {
            found.grooves.push_back(groove);
            found.grooves.back().name.clear();
        }
    }
    return found;
}

RenderedFrom::RenderedFrom(const Project& project, std::vector<TrackId> tracks, Tap tap)
    : ids_(std::move(tracks)), tap_(tap), was_(contents_of(project, ids_, tap_))
{
    tracks_.reserve(was_.tracks.size());
    for (const Track* const track : std::exchange(was_.tracks, {})) {
        tracks_.push_back(*track);
    }
}

bool RenderedFrom::same_in(const Project& project) const
{
    if (!std::ranges::all_of(ids_, [&project](TrackId id) {
            return std::ranges::find(project.tracks(), id, &Track::id) != project.tracks().end();
        })) {
        return false;
    }
    Contents now = contents_of(project, ids_, tap_);
    const std::vector<const Track*> tracks = std::exchange(now.tracks, {});
    const auto same_sound = [this](const Track& was, const Track* is) {
        if (was == *is) {
            return true; // without a copy of it, as nearly always
        }
        const auto heard_of = [this](Track track) {
            leave_out_looks(track);
            if (std::ranges::count(ids_, track.id) == 0) {
                track.slots.clear(); // it is only heard: nothing launches them
            }
            if (!was_.strips) {
                leave_out_strip(track);
            }
            return track;
        };
        return heard_of(was) == heard_of(*is);
    };
    return was_ == now && std::ranges::equal(tracks_, tracks, same_sound);
}

} // namespace evenflow::engine
