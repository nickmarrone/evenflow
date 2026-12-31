// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/slot_recorder.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <exception>
#include <system_error>
#include <thread>
#include <utility>

namespace evenflow::app {
namespace {

using Clock = std::chrono::steady_clock;
using Recorded = engine::SlotRecording::State;

// How long the engine keeps the sound in memory after the clip is in the Project, to go over
// to the file: many times what that takes.
constexpr auto settles = std::chrono::seconds(3);
// Those that were begun together are written together, unless one has been ready for so long:
// it plays out of memory, which has only its first minute.
constexpr auto most_wait = std::chrono::seconds(20);

const engine::Track* track_of(const engine::Project& project, engine::TrackId id)
{
    const auto found = std::ranges::find(project.tracks(), id, &engine::Track::id);
    return found != project.tracks().end() ? &*found : nullptr;
}

// "Keys 3", as a file would be named.
std::string name_for(const engine::Track& track)
{
    for (int number = 1;; ++number) {
        std::string name = track.name + " " + std::to_string(number);
        if (std::ranges::none_of(track.slots, [&name](const engine::Slot& slot) {
                return !slot.empty() && slot.clip->name == name;
            })) {
            return name;
        }
    }
}

} // namespace

SlotRecorder::SlotRecorder(ProjectEditor& editor, engine::Engine& engine, RecordModel& record)
    : editor_(editor), engine_(engine), record_(record)
{
    record_.add_hearer(this, [this](const engine::RecordedEvent& event) { hear(event); });
    // Record hears of what the clip plays once there is one (GRID-79).
    record_.set_clips_to_come([this](engine::ClipId clip) { return is_to_come(clip); });
}

SlotRecorder::~SlotRecorder()
{
    record_.remove_hearer(this);
    record_.set_clips_to_come({});
    for (Item& item : items_) {
        item.recording->in_project = true; // no graph is to play it any more
        engine_.recorder().forget_slot(item.recording);
        if (item.sound) {
            engine_.recorder().stop_slot(*item.recording);
            record_.drop_sound(item.sound->sound);
        }
    }
    for (const auto& [recording, since] : settling_) {
        engine_.recorder().forget_slot(recording);
    }
}

int SlotRecorder::bars() const
{
    return editor_.project().record_settings().slot_bars;
}

void SlotRecorder::set_bars(int bars)
{
    engine::RecordSettings settings = editor_.project().record_settings();
    settings.slot_bars = bars;
    editor_.project().set_record_settings(settings);
}

std::optional<std::size_t> SlotRecorder::position_of(engine::SceneId scene) const
{
    const auto& scenes = editor_.project().scenes();
    const auto found = std::ranges::find(scenes, scene, &engine::Scene::id);
    return found != scenes.end() ? std::optional(static_cast<std::size_t>(found - scenes.begin()))
                                 : std::nullopt;
}

const SlotRecorder::Item* SlotRecorder::find(engine::TrackId track, std::size_t scene) const
{
    const auto& scenes = editor_.project().scenes();
    if (scene >= scenes.size()) {
        return nullptr;
    }
    // The newest: one that is over may still be on its way out of the Slot.
    const auto found = std::find_if(items_.rbegin(), items_.rend(), [&](const Item& item) {
        return item.track == track && item.scene == scenes[scene].id
               && item.recording->state() != Recorded::dropped;
    });
    return found != items_.rend() ? &*found : nullptr;
}

std::optional<SlotRecorder::Now> SlotRecorder::at(engine::TrackId track, std::size_t scene) const
{
    const Item* const item = find(track, scene);
    if (item == nullptr) {
        return std::nullopt;
    }
    const engine::SlotRecording& recording = *item->recording;
    const Recorded state = recording.state();
    Now now{.state = state == Recorded::waits     ? State::waits
                     : state == Recorded::records ? State::records
                                                  : State::ends,
            .length = recording.length(),
            .wanted = recording.wanted().length,
            .then_stops = recording.then_stops()};
    if (state != Recorded::ended) {
        const engine::TrackPlayback playback = engine_.playback(track);
        if (playback.pending == recording.wanted().clip) {
            now.left = playback.pending_left;
        }
    }
    return now;
}

std::optional<SlotRecorder::Now> SlotRecorder::on(engine::TrackId track) const
{
    for (auto item = items_.rbegin(); item != items_.rend(); ++item) {
        const auto scene = position_of(item->scene);
        if (item->track == track && scene) {
            if (const auto now = at(track, *scene)) {
                return now;
            }
        }
    }
    return std::nullopt;
}

std::optional<engine::ClipId> SlotRecorder::clip_at(engine::TrackId track,
                                                    std::size_t scene) const
{
    const Item* const item = find(track, scene);
    return item != nullptr ? std::optional(item->recording->wanted().clip) : std::nullopt;
}

std::string SlotRecorder::name_at(engine::TrackId track, std::size_t scene) const
{
    const Item* const item = find(track, scene);
    return item == nullptr ? std::string()
           : item->sound   ? engine::utf8(item->sound->stored.stem())
                           : name_for(*track_of(editor_.project(), track));
}

bool SlotRecorder::in_scene(std::size_t scene) const
{
    return std::ranges::any_of(editor_.project().tracks(), [&](const engine::Track& track) {
        return find(track.id, scene) != nullptr;
    });
}

bool SlotRecorder::in_track(engine::TrackId track) const
{
    return on(track).has_value();
}

bool SlotRecorder::can_record(engine::TrackId id, std::size_t scene) const
{
    const engine::Track* const track = track_of(editor_.project(), id);
    return track != nullptr && scene < track->slots.size() && track->slots[scene].empty()
           && engine_.recorder().is_armed(id) && find(id, scene) == nullptr;
}

std::string SlotRecorder::press(engine::TrackId track, std::size_t scene)
{
    Item* const item = find(track, scene);
    if (item == nullptr) {
        if (!can_record(track, scene)) {
            return "Arm the track first: then its empty Slots record.";
        }
        const Place place{.track = track, .scene = scene};
        return begin({&place, 1});
    }
    end(*item);
    return {};
}

void SlotRecorder::end(Item& item)
{
    switch (item.recording->state()) {
    case Recorded::waits: (void)engine_.cancel_launch(item.track); break;
    case Recorded::records:
        (void)engine_.launch_clip(item.track, item.recording->wanted().clip);
        break;
    default: break;
    }
}

bool SlotRecorder::can_record_scene(std::size_t scene) const
{
    return std::ranges::any_of(engine_.recorder().armed_tracks(), [&](engine::TrackId track) {
        return can_record(track, scene);
    });
}

std::string SlotRecorder::press_scene(std::size_t scene)
{
    std::optional<std::uint32_t> records;
    bool any = false;
    for (const engine::Track& track : editor_.project().tracks()) {
        if (Item* const item = find(track.id, scene)) {
            const Recorded state = item->recording->state();
            any = any || state != Recorded::ended;
            if (state == Recorded::waits) {
                end(*item);
            } else if (state == Recorded::records && records != item->group) {
                records = item->group;
                (void)engine_.recorder().end_slots(item->group);
            }
        }
    }
    if (any) {
        return {};
    }
    std::vector<Place> places;
    for (const engine::TrackId track : engine_.recorder().armed_tracks()) {
        if (can_record(track, scene)) {
            places.push_back({.track = track, .scene = scene});
        }
    }
    return places.empty() ? "No armed track has an empty Slot in this Scene." : begin(places);
}

std::string SlotRecorder::record_below(std::span<const engine::TrackId> tracks)
{
    std::vector<Place> places;
    std::size_t needed = 0;
    for (const engine::TrackId id : tracks) {
        const engine::Track* const track = track_of(editor_.project(), id);
        if (track == nullptr || !engine_.recorder().is_armed(id)) {
            continue;
        }
        std::size_t scene = track->slots.size();
        while (scene > 0 && track->slots[scene - 1].empty() && find(id, scene - 1) == nullptr) {
            --scene;
        }
        places.push_back({.track = id, .scene = scene});
        needed = std::max(needed, scene + 1);
    }
    if (places.empty()) {
        return "Select a track that is armed first.";
    }
    if (needed > editor_.project().scenes().size()) {
        if (std::string refused = editor_.edit(
                "Add Scene", [&] { (void)editor_.project().add_scene(); });
            !refused.empty()) {
            return refused;
        }
        if (needed > editor_.project().scenes().size()) {
            return {}; // Lock holds it back, and says so
        }
    }
    return begin(places);
}

void SlotRecorder::set_then_stops(engine::TrackId track, std::size_t scene, bool stops)
{
    if (Item* const item = find(track, scene)) {
        item->recording->set_then_stops(stops);
    }
}

std::string SlotRecorder::begin(std::span<const Place> places)
{
    if (std::string refused = record_.no_room(); !refused.empty()) {
        return refused;
    }
    const engine::Project& project = editor_.project();
    std::vector<engine::Recorder::IntoSlot> into;
    std::vector<Item> items;
    const auto give_up = [&](std::string why) {
        for (const Item& item : items) {
            if (item.sound) {
                item.sound->recorder->end(*item.sound->sound); // unless the engine has
                record_.drop_sound(item.sound->sound);
            }
        }
        return why;
    };
    for (const Place& place : places) {
        const engine::Track& track = *track_of(project, place.track);
        Item& item = items.emplace_back();
        item.track = place.track;
        item.scene = project.scenes()[place.scene].id;
        engine::Recorder::IntoSlot& slot = into.emplace_back();
        slot.track = place.track;
        slot.clip = editor_.project().reserve_clip_id();
        slot.length = bars() * project.time_signature().ticks_per_bar();
        if (track.kind == engine::TrackKind::midi) {
            continue;
        }
        item.sound = record_.begin_sound(place.track);
        if (!item.sound) {
            return give_up(track.name + " has nothing to record now.");
        }
        slot.recorder = item.sound->recorder;
        slot.sound = item.sound->sound;
        slot.round_trip = item.sound->round_trip;
    }
    const auto begun = engine_.recorder().record_into_slots(into);
    if (begun.size() != items.size()) {
        return give_up("The recording could not begin.");
    }
    for (std::size_t n = 0; n < begun.size(); ++n) {
        items[n].recording = begun[n];
        items[n].group = begun[n]->wanted().group;
        items_.push_back(std::move(items[n]));
    }
    return {};
}

bool SlotRecorder::is_to_come(engine::ClipId clip) const noexcept
{
    return std::ranges::any_of(items_, [clip](const Item& item) {
        return item.recording->wanted().clip == clip
               && item.recording->state() != Recorded::dropped;
    });
}

// ---- Notes ---------------------------------------------------------------------------

void SlotRecorder::hear(const engine::RecordedEvent& event)
{
    if (event.kind != engine::RecordedEvent::Kind::midi) {
        return;
    }
    constexpr std::uint64_t remembered = 60; // seconds
    while (!lately_.empty()
           && lately_.front().frame + remembered * engine_.device_rate() < event.frame) {
        lately_.pop_front();
    }
    lately_.push_back(event);
    for (Item& item : items_) {
        if (item.notes) {
            item.notes->take(event, editor_.project());
        }
    }
}

void SlotRecorder::follow_notes(Item& item)
{
    using Kind = engine::RecordedEvent::Kind;
    const engine::SlotRecording& recording = *item.recording;
    if (recording.has_sound() || !recording.begun()) {
        return;
    }
    const engine::Project& project = editor_.project();
    if (!item.notes) {
        // As if the song were at its start where the recording is at its own.
        item.notes.emplace();
        item.notes->set_sample_rate(recording.sample_rate());
        item.notes->set_notes(record_.notes_late(), false);
        for (const engine::RecordedEvent& event : lately_) {
            item.notes->take(event, project);
        }
        item.notes->take({.kind = Kind::begins,
                          .tempo = recording.tempo(),
                          .frame = recording.from_frame()},
                         project);
        item.notes->take({.kind = Kind::notes_begin, .track = item.track}, project);
        item.marks = 1;
    }
    const std::span<const engine::Anchor> anchors = recording.anchors();
    for (; item.marks < anchors.size(); ++item.marks) {
        item.notes->take({.kind = Kind::passes,
                          .tick = anchors[item.marks].tick,
                          .tempo = recording.tempo(),
                          .frame = recording.from_frame() + anchors[item.marks].sample},
                         project);
    }
}

// ---- Until they are clips ------------------------------------------------------------

void SlotRecorder::poll()
{
    std::erase_if(settling_, [this](const auto& each) {
        const bool settled = Clock::now() - each.second > settles;
        if (settled) {
            engine_.recorder().forget_slot(each.first);
        }
        return settled;
    });
    std::erase_if(items_, [this](Item& item) {
        if (item.recording->state() != Recorded::dropped) {
            return false;
        }
        engine_.recorder().forget_slot(item.recording);
        if (item.sound) {
            record_.drop_sound(item.sound->sound);
        }
        return true;
    });
    for (Item& item : items_) {
        follow_notes(item);
        if (item.notes && item.notes->keys_moved() != item.keys) {
            item.keys = item.notes->keys_moved();
            auto played = item.notes->notes_so_far(std::max<engine::Tick>(
                item.recording->length(), 1));
            if (played.empty()) {
                played.emplace_back();
            }
            engine_.recorder().set_slot_notes(*item.recording, std::move(played.front().notes),
                                   std::move(played.front().controllers));
        }
    }
    write_ready(true);
}

bool SlotRecorder::look_at(Item& item, bool patient)
{
    if (item.ready) {
        return true;
    }
    const engine::SlotRecording& recording = *item.recording;
    if (patient && recording.state() != Recorded::ended) {
        return false;
    }
    if (!item.sound) {
        item.ready = !patient
                     || engine_.recorder().state().told_until
                            >= recording.until_frame() + record_.notes_late();
    } else {
        if (patient && !item.sound->sound->finished()) {
            return false;
        }
        if (!item.reading.valid() && !item.audio && item.sound->sound->readable() > 0) {
            item.reading = std::async(
                std::launch::async,
                [file = item.sound->sound->file(), open = editor_.project().sound_opener()] {
                    return open(file);
                });
        }
        if (item.reading.valid()) {
            if (patient
                && item.reading.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
                return false;
            }
            try {
                item.audio = item.reading.get();
            } catch (const std::exception& error) {
                item.trouble = engine::utf8(item.sound->stored.filename())
                               + " could not be read: " + error.what() + ".";
            }
        }
        item.ready = true;
    }
    if (item.ready) {
        item.since = Clock::now();
    }
    return item.ready;
}

void SlotRecorder::write_ready(bool patient)
{
    std::vector<std::uint32_t> groups;
    for (Item& item : items_) {
        (void)look_at(item, patient);
        if (std::ranges::find(groups, item.group) == groups.end()) {
            groups.push_back(item.group);
        }
    }
    for (const std::uint32_t group : groups) {
        const auto in_group = [group](const Item& item) { return item.group == group; };
        const bool whole = std::ranges::all_of(
            items_, [&](const Item& item) { return !in_group(item) || item.ready; });
        const bool late = std::ranges::any_of(items_, [&](const Item& item) {
            return in_group(item) && item.ready && Clock::now() - item.since > most_wait;
        });
        if (!whole && !late) {
            continue;
        }
        const auto rest = std::stable_partition(items_.begin(), items_.end(), [&](const Item& item) {
            return !(in_group(item) && item.ready);
        });
        std::vector<Item> ready(std::make_move_iterator(rest),
                                std::make_move_iterator(items_.end()));
        items_.erase(rest, items_.end());
        write(std::move(ready));
    }
}

std::optional<engine::AnyClip> SlotRecorder::clip_of(const Item& item,
                                                     engine::Project& project) const
{
    const engine::SlotRecording& recording = *item.recording;
    const engine::Tick length = recording.length();
    if (length <= 0 || !recording.begun()) {
        return std::nullopt;
    }
    if (item.sound) {
        if (!item.audio && item.sound->sound->readable() == 0) {
            return std::nullopt;
        }
        engine::AnyClip made = project.recorded_clip(item.sound->stored, item.audio).clip;
        engine::AudioClip& clip = *made.audio();
        clip.stretch = true;
        clip.stretch_mode = stretch_mode_;
        const auto anchors = recording.anchors();
        clip.anchors.assign(anchors.begin(), anchors.end());
        clip.source_tempo = recording.tempo();
        clip.start_tick = 0;
        clip.end_tick = length;
        clip.loop = true;
        const auto gaps = recording.gaps();
        clip.gaps.assign(gaps.begin(), gaps.end());
        return made;
    }
    engine::MidiClip clip;
    clip.scale = project.scale();
    clip.name = name_for(*track_of(project, item.track));
    clip.length = length;
    if (item.notes) {
        std::vector<engine::RecordedNotes> played = item.notes->notes_so_far(length);
        if (!played.empty()) {
            clip.notes = std::move(played.front().notes);
            clip.controllers = std::move(played.front().controllers);
        }
    }
    return clip;
}

void SlotRecorder::write(std::vector<Item> items)
{
    std::string trouble;
    std::string names;
    const std::string refused = editor_.edit(
        played(items.size() > 1 ? "Record Scene" : "Record Clip"), [&] {
            engine::Project& project = editor_.project();
            for (Item& item : items) {
                trouble += (trouble.empty() || item.trouble.empty() ? "" : " ") + item.trouble;
                const engine::Track* const track = track_of(project, item.track);
                if (track == nullptr) {
                    continue; // its file is there still
                }
                std::optional<engine::AnyClip> clip = clip_of(item, project);
                if (!clip) {
                    continue;
                }
                // Where it was, or if something came there, below all there is.
                std::size_t scene = position_of(item.scene).value_or(track->slots.size());
                while (scene < track->slots.size() && !track->slots[scene].empty()) {
                    ++scene;
                }
                if (scene == track->slots.size()) {
                    (void)project.add_scene();
                }
                names += (names.empty() ? "" : ", ") + (*clip)->name;
                project.put_recorded(item.track, scene, item.recording->wanted().clip,
                                     std::move(*clip));
                item.recording->in_project = true; // which the engine is told of after this
            }
        });
    if (!refused.empty()) {
        trouble = "What was recorded could not be written: " + refused;
    }
    for (const Item& item : items) {
        settling_.emplace_back(item.recording, Clock::now());
        item.recording->in_project = true;
        add_file(item, editor_.project(), written_files_);
        if (item.sound && item.sound->sound->cut_short()) {
            trouble += (trouble.empty() ? "" : " ")
                       + std::string("There was no memory left to record all of the sound.");
        }
    }
    ++written_;
    message_ = names.empty() ? trouble
                             : "Recorded into the Grid: " + names + "."
                                   + (trouble.empty() ? "" : " " + trouble);
    if (message_->empty()) {
        message_.reset();
    }
}

void SlotRecorder::finish()
{
    using namespace std::chrono_literals;
    for (const Item& item : items_) {
        engine_.recorder().stop_slot(*item.recording);
    }
    const auto begun = Clock::now();
    while (!items_.empty() && Clock::now() - begun < 3s) {
        (void)engine_.recorder().end_without_device();
        record_.poll();
        poll();
        std::this_thread::sleep_for(5ms);
    }
    write_ready(false);
}

void SlotRecorder::put_so_far(engine::Project& project) const
{
    for (const Item& item : items_) {
        const engine::Track* const track = track_of(project, item.track);
        const auto scene = position_of(item.scene);
        if (track == nullptr || !scene || *scene >= track->slots.size()
            || !track->slots[*scene].empty()) {
            continue;
        }
        if (std::optional<engine::AnyClip> clip = clip_of(item, project)) {
            project.put_recorded(item.track, *scene, item.recording->wanted().clip,
                                 std::move(*clip));
        }
    }
}

void SlotRecorder::add_files(std::vector<engine::ListedRecording>& files) const
{
    files.insert(files.end(), written_files_.begin(), written_files_.end());
    for (const Item& item : items_) {
        add_file(item, editor_.project(), files);
    }
}

void SlotRecorder::add_file(const Item& item, const engine::Project& project,
                            std::vector<engine::ListedRecording>& files)
{
    if (!item.sound || item.sound->sound->frames() == 0) {
        return;
    }
    const engine::Track* const track = track_of(project, item.track);
    files.push_back({.file = item.sound->stored,
                     .track = track != nullptr ? track->name
                                               : engine::utf8(item.sound->stored.stem()),
                     .at = 0, // it has no place in the song
                     .frame = item.recording->late(),
                     .tempo = item.recording->tempo()});
}

std::optional<std::string> SlotRecorder::take_message()
{
    return std::exchange(message_, std::nullopt);
}

} // namespace evenflow::app
