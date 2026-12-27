// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/slot_notes.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace evenflow::app {
namespace {

const engine::Track* track_of(const engine::Project& project, engine::TrackId id)
{
    const auto found = std::ranges::find(project.tracks(), id, &engine::Track::id);
    return found != project.tracks().end() ? &*found : nullptr;
}

const engine::MidiClip* clip_of(const engine::Track& track, engine::ClipId id)
{
    for (const engine::Slot& slot : track.slots) {
        if (!slot.empty() && slot.clip->id == id) {
            return slot.clip.midi();
        }
    }
    return nullptr;
}

engine::Tick end_of(const engine::MidiClip& clip)
{
    return clip.loop ? clip.loop_end() : clip.region_end();
}

constexpr engine::Tick same = 64; // less than half a millisecond

} // namespace

SlotNotes::SlotNotes(ProjectEditor& editor, engine::Engine& engine, RecordModel& record)
    : editor_(editor), engine_(engine), record_(record)
{
    record_.add_hearer(this, [this](const engine::RecordedEvent& event) { hear(event); });
    editor_.add_heard(this, {.differs =
                                 [this] {
                                     return std::ranges::any_of(adding_, [](const auto& each) {
                                         return !each.second.notes.empty()
                                                || !each.second.moved.empty();
                                     });
                                 },
                             .change = [this](engine::Project& heard) { put(heard, false); }});
}

SlotNotes::~SlotNotes()
{
    editor_.remove_heard(this);
    record_.remove_hearer(this);
}

bool SlotNotes::can_add(engine::TrackId id, std::size_t scene) const
{
    const engine::Track* const track = track_of(editor_.project(), id);
    return track != nullptr && scene < track->slots.size()
           && track->slots[scene].clip.is_midi() && engine_.recorder().is_armed(id);
}

bool SlotNotes::adds(engine::TrackId id, std::size_t scene) const
{
    const auto found = adding_.find(id);
    const engine::Track* const track = track_of(editor_.project(), id);
    return found != adding_.end() && track != nullptr && scene < track->slots.size()
           && !track->slots[scene].empty() && track->slots[scene].clip->id == found->second.clip;
}

void SlotNotes::press(engine::TrackId track, std::size_t scene)
{
    if (adds(track, scene)) {
        end(track);
        return;
    }
    if (!can_add(track, scene) || editor_.holds_back()) {
        return;
    }
    end(track); // another clip
    const engine::ClipId clip = track_of(editor_.project(), track)->slots[scene].clip->id;
    adding_[track] = {.clip = clip};
    const engine::TrackPlayback playback = engine_.playback(track);
    if (playback.clip != clip && playback.pending != clip) {
        (void)engine_.launch_clip(track, clip);
    }
}

std::int64_t SlotNotes::heard_now() const
{
    return static_cast<std::int64_t>(engine_.recorder().state().told_until)
           - static_cast<std::int64_t>(record_.notes_late());
}

void SlotNotes::hear(const engine::RecordedEvent& event)
{
    using Kind = engine::RecordedEvent::Kind;
    const auto frame = static_cast<std::int64_t>(event.frame);
    const auto adding = adding_.find(event.track);
    if (event.kind == Kind::clip_place) {
        std::deque<Place>& places = places_[event.track];
        places.push_back({.clip = event.clip != engine::ClipId{} ? std::optional(event.clip)
                                                                 : std::nullopt,
                          .frame = frame,
                          .place = event.place,
                          .rate = event.value});
        // What is played now is heard later than it is rendered, and a held key goes by all the
        // places since it was pressed.
        std::int64_t needed = frame - 5 * static_cast<std::int64_t>(engine_.device_rate());
        if (adding != adding_.end()) {
            for (const Key& key : adding->second.held) {
                needed = std::min(needed, key.from);
            }
        }
        while (places.size() > 1 && places[1].frame <= needed) {
            places.pop_front();
        }
        return;
    }
    if (event.kind == Kind::midi && adding != adding_.end()) {
        press_key(event.track, adding->second, event.message,
                  event.from_port ? frame - static_cast<std::int64_t>(record_.notes_late())
                                  : frame);
    }
}

const SlotNotes::Place* SlotNotes::place_at(engine::TrackId track, engine::ClipId clip,
                                            std::int64_t frame) const
{
    const auto found = places_.find(track);
    if (found == places_.end()) {
        return nullptr;
    }
    const auto after = std::ranges::upper_bound(found->second, frame, {}, &Place::frame);
    return after != found->second.begin() && std::prev(after)->clip == clip ? &*std::prev(after)
                                                                            : nullptr;
}

void SlotNotes::press_key(engine::TrackId track, Adding& adding, const engine::MidiMessage& message,
                          std::int64_t frame)
{
    if (const auto controller = engine::MidiController::of(message)) {
        if (const Place* const place = place_at(track, adding.clip, frame)) {
            adding.moved.push_back({.controller = *controller,
                                    .step = engine::MidiController::step_of(message),
                                    .frame = frame,
                                    .place = place->at(frame),
                                    .rate = place->rate});
            editor_.hear_anew(std::chrono::milliseconds(100));
        }
        return;
    }
    if (!message.is_note_on() && !message.is_note_off()) {
        return;
    }
    // It ends, or is pressed again without a word of its end.
    const auto held = std::ranges::find_if(adding.held, [&](const Key& key) {
        return key.channel == message.channel() && key.pitch == message.data1;
    });
    if (held != adding.held.end()) {
        adding.notes.push_back(note_of(track, adding, *held, frame));
        adding.held.erase(held);
        editor_.hear_anew(std::chrono::milliseconds(100));
    }
    if (!message.is_note_on() || message.data2 == 0) {
        return;
    }
    const Place* const place = place_at(track, adding.clip, frame);
    if (place == nullptr) {
        return; // the clip does not play
    }
    adding.held.push_back({.channel = message.channel(),
                           .pitch = message.data1,
                           .velocity = message.data2,
                           .from = frame,
                           .place = place->at(frame)});
}

engine::MidiNote SlotNotes::note_of(engine::TrackId track, const Adding& adding, const Key& key,
                                    std::int64_t until) const
{
    // To where the clip is by then, or as far as it went before it came round, was launched
    // anew, or stopped.
    double end = key.place;
    if (const auto found = places_.find(track); found != places_.end()) {
        const std::deque<Place>& places = found->second;
        auto now = std::ranges::upper_bound(places, key.from, {}, &Place::frame);
        if (now != places.begin()) {
            for (--now;; ++now) {
                const auto next = std::next(now);
                if (next == places.end() || next->frame > until) {
                    end = now->at(until);
                    break;
                }
                end = now->at(next->frame);
                if (next->clip != adding.clip || std::abs(next->place - end) > static_cast<double>(same)) {
                    break;
                }
            }
        }
    }
    const auto start = std::max<engine::Tick>(std::llround(key.place), 0);
    return {.pitch = key.pitch,
            .start = start,
            .length = std::max<engine::Tick>(std::llround(end) - start, 1),
            .velocity = key.velocity};
}

void SlotNotes::put_controllers(engine::Project& project, const engine::MidiClip& clip,
                                const Adding& adding)
{
    using engine::Tick;
    const Tick begin = clip.loop ? clip.loop_begin() : clip.start;
    const Tick end = end_of(clip);
    std::vector<engine::ControllerCurve> curves = clip.controllers;
    std::map<engine::MidiController, std::vector<Moved>> each;
    for (const Moved& moved : adding.moved) {
        each[moved.controller].push_back(moved);
    }
    for (const auto& [controller, all] : each) {
        // What came in one pass is put there together.
        engine::AutomationPoints part;
        Tick from = 0;
        const auto put_part = [&, &which = controller](Tick to) {
            if (!part.empty() && to > from) {
                engine::put_controller(curves, which, from, to, part);
            }
            part.clear();
        };
        const auto add = [&](Tick at, int step) {
            if (part.empty()) {
                from = at;
            } else if (part.back().tick == at - from) {
                part.pop_back(); // only the last of them is left
            }
            part.push_back({.tick = at - from, .value = static_cast<double>(step), .hold = true});
        };
        for (std::size_t n = 0; n < all.size(); ++n) {
            const Tick at = std::clamp<Tick>(std::llround(all[n].place), 0, end - 1);
            if (n > 0) {
                const Moved& before = all[n - 1];
                const double went = static_cast<double>(all[n].frame - before.frame) * before.rate;
                if (went >= static_cast<double>(end - begin)) {
                    // It stayed there for a whole time round.
                    put_part(end);
                    add(begin, before.step);
                    put_part(end);
                    add(begin, before.step);
                } else if (all[n].place < before.place) {
                    put_part(end);
                    add(begin, before.step);
                }
            }
            add(at, all[n].step);
            if (n + 1 == all.size()) {
                put_part(at + 1);
            }
        }
    }
    for (const engine::ControllerCurve& curve : curves) {
        project.set_controller_curve(adding.clip, curve.controller, curve.points());
    }
}

void SlotNotes::put(engine::Project& project, engine::TrackId id, const Adding& adding,
                    bool with_held) const
{
    const engine::Track* const track = track_of(project, id);
    const engine::MidiClip* const clip =
        track != nullptr ? clip_of(*track, adding.clip) : nullptr;
    if (clip == nullptr) {
        return; // it was deleted meanwhile
    }
    if (!adding.moved.empty()) {
        put_controllers(project, *clip, adding);
    }
    const engine::Tick end = end_of(*clip);
    const auto add = [&](engine::MidiNote note) {
        note.start = std::min(note.start, end - 1); // it may have been made shorter
        // To the end if it came round while the key was held, which is told by whole frames.
        note.length = note.end() > end - same ? end - note.start : note.length;
        project.add_midi_note(adding.clip, note);
    };
    for (const engine::MidiNote& note : adding.notes) {
        add(note);
    }
    if (with_held) {
        for (const Key& key : adding.held) {
            add(note_of(id, adding, key, heard_now()));
        }
    }
}

void SlotNotes::put(engine::Project& project, bool with_held) const
{
    for (const auto& [track, adding] : adding_) {
        put(project, track, adding, with_held);
    }
}

void SlotNotes::end(engine::TrackId track)
{
    const auto found = adding_.find(track);
    if (found == adding_.end()) {
        return;
    }
    const Adding adding = std::move(found->second);
    adding_.erase(found);
    if (adding.notes.empty() && adding.held.empty() && adding.moved.empty()) {
        return;
    }
    (void)editor_.edit(played("Add Notes"),
                       [&] { put(editor_.project(), track, adding, true); });
    ++written_;
}

void SlotNotes::poll()
{
    std::vector<engine::TrackId> over;
    for (const auto& [id, adding] : adding_) {
        const engine::Track* const track = track_of(editor_.project(), id);
        if (track == nullptr || clip_of(*track, adding.clip) == nullptr
            || !engine_.recorder().is_armed(id)) {
            over.push_back(id);
        }
    }
    for (const engine::TrackId id : over) {
        end(id);
    }
}

void SlotNotes::finish()
{
    record_.poll(); // what was played last
    while (!adding_.empty()) {
        end(adding_.begin()->first);
    }
}

bool SlotNotes::busy() const
{
    return std::ranges::any_of(adding_, [](const auto& each) {
        return !each.second.notes.empty() || !each.second.held.empty()
               || !each.second.moved.empty();
    });
}

} // namespace evenflow::app
