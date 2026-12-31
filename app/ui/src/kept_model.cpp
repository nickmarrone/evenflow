// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/kept_model.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/stretch.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <utility>

namespace evenflow::app {

using engine::RecordedEvent;
using engine::Tick;
using Kind = engine::RecordedEvent::Kind;

namespace {

const engine::Track* track_of(const engine::Project& project, engine::TrackId id)
{
    const auto found = std::ranges::find(project.tracks(), id, &engine::Track::id);
    return found != project.tracks().end() ? &*found : nullptr;
}

std::uint64_t less(std::uint64_t a, std::uint64_t b)
{
    return a - std::min(a, b);
}

} // namespace

KeptModel::KeptModel(ProjectEditor& editor, engine::Engine& engine, RecordModel& record)
    : editor_(editor), engine_(engine), record_(record)
{
    record_.add_hearer(this, [this](const RecordedEvent& event) { hear(event); });
}

KeptModel::~KeptModel()
{
    record_.remove_hearer(this);
    for (const Remembered& each : sounds_) {
        engine_.recorder().stop_sound(each.take);
    }
}

void KeptModel::set_minutes(int minutes)
{
    minutes = std::clamp(minutes, 0, most_minutes);
    if (minutes == minutes_) {
        return;
    }
    minutes_ = minutes;
    while (!sounds_.empty()) {
        forget(sounds_.back().track);
    }
    follow_armed();
}

bool KeptModel::remembers() const
{
    return minutes_ > 0 && !engine_.recorder().armed_tracks().empty();
}

std::size_t KeptModel::bytes(int minutes) const
{
    std::uint32_t channels = 0;
    for (const engine::TrackId track : engine_.recorder().armed_tracks()) {
        channels += engine_.recorder().taken_channels(track);
    }
    return engine::SoundMemory::bytes(channels > 0 ? channels : 2, rate() > 0 ? rate() : 48'000,
                                      60.0 * minutes);
}

// ---- What is remembered --------------------------------------------------------------

void KeptModel::hear(const RecordedEvent& event)
{
    if (minutes_ == 0) {
        return;
    }
    if (event.kept) {
        song_.push_back(event);
    } else if (event.kind == Kind::midi && engine_.recorder().is_armed(event.track)) {
        notes_.push_back(event);
        if (event.from_port) { // as what it was played to was heard
            notes_.back().frame = less(event.frame, record_.notes_late());
            notes_.back().from_port = false;
        }
    }
}

void KeptModel::forget(engine::TrackId track)
{
    std::erase_if(sounds_, [&](const Remembered& each) {
        if (each.track == track) {
            engine_.recorder().stop_sound(each.take);
        }
        return each.track == track;
    });
    std::erase_if(notes_, [&](const RecordedEvent& event) { return event.track == track; });
    since_.erase(track);
}

void KeptModel::follow_armed()
{
    const std::vector<engine::TrackId>& armed = engine_.recorder().armed_tracks();
    std::vector<engine::TrackId> gone;
    for (const auto& [track, since] : since_) {
        if (minutes_ == 0 || std::ranges::find(armed, track) == armed.end()) {
            gone.push_back(track);
        }
    }
    for (const Remembered& each : sounds_) {
        if (each.memory->ended() || each.memory->sample_rate() != rate()
            || each.memory->channels() != engine_.recorder().taken_channels(each.track)
            || each.hardware != engine_.recorder().taken_hardware(each.track)) {
            gone.push_back(each.track);
        }
    }
    for (const engine::TrackId track : gone) {
        forget(track);
    }
    if (minutes_ == 0 || rate() == 0) {
        return;
    }
    for (const engine::TrackId track : armed) {
        if (since_.contains(track)) {
            continue;
        }
        if (const std::uint32_t channels = engine_.recorder().taken_channels(track); channels > 0) {
            Remembered made{.track = track,
                            .hardware = engine_.recorder().taken_hardware(track),
                            .memory = std::make_shared<engine::SoundMemory>(channels, rate(),
                                                                            60.0 * minutes_)};
            const auto begun =
                engine_.recorder().remember_sound(track, made.memory,
                                                  record_.round_trip(made.hardware));
            if (!begun) {
                continue;
            }
            made.take = begun->take;
            made.late = begun->late;
            sounds_.push_back(std::move(made));
        }
        since_.emplace(track, engine_.recorder().state().told_until);
    }
}

void KeptModel::trim()
{
    const std::uint64_t oldest =
        less(engine_.recorder().state().told_until,
             std::uint64_t{60} * static_cast<unsigned>(minutes_) * rate());
    while (!notes_.empty() && notes_.front().frame < oldest) {
        notes_.pop_front();
    }
    while (song_.size() > 1 && song_[1].frame <= oldest) {
        song_.pop_front();
    }
    if (since_.empty()) {
        song_.clear();
    }
}

// ---- What is kept --------------------------------------------------------------------

KeptModel::Lately KeptModel::lately(std::uint64_t now) const
{
    Lately found;
    std::uint64_t stopped = 0; // since when it stands
    bool round = false;        // it is about to go on at the start of the loop range
    for (const RecordedEvent& event : song_) {
        if (event.frame > now) {
            break;
        }
        const bool begins = event.kind == Kind::begins
                            || (found.song.empty() && event.kind == Kind::passes);
        if (begins && !round) {
            found.song.clear();
            found.ran = {.from = event.frame, .until = now};
            found.stood = {.from = stopped, .until = event.frame};
            found.runs = true;
        }
        if (found.song.empty() && !begins) {
            stopped = event.frame;
            found.at = event.tick;
            continue; // of what is forgotten
        }
        found.song.push_back(event);
        if (begins) {
            found.song.back().kind = Kind::begins;
        }
        round = event.kind == Kind::breaks && event.round;
        if (event.kind == Kind::ends || (event.kind == Kind::breaks && !event.round)) {
            found.ran.until = event.frame;
            found.runs = false;
            stopped = event.frame;
            found.at = event.tick;
        }
    }
    if (!found.runs) {
        found.stood = {.from = stopped, .until = now};
    } else if (!found.song.empty()) {
        // Up to now, by the place it was at last.
        const auto last = std::find_if(
            found.song.rbegin(), found.song.rend(),
            [](const RecordedEvent& event) { return event.tempo.has_value(); });
        const Tick on = std::llround(static_cast<double>(now - last->frame)
                                     / engine::frames_per_tick(rate(), *last->tempo));
        found.song.push_back(
            {.kind = Kind::ends, .tick = last->tick + on, .frame = now, .kept = true});
    }
    found.stood.from = std::max(found.stood.from, kept_to_);
    return found;
}

KeptModel::Span KeptModel::there_of(const Remembered& from, const Span& span) const
{
    const auto begins = from.memory->from_frame();
    if (!begins) {
        return {};
    }
    // Where the sound was heard that came in on the memory's frame.
    const auto heard = [&](std::uint64_t frame) { return less(*begins + frame, from.late); };
    return {.from = std::max(span.from, heard(from.memory->oldest())),
            .until = std::min(span.until, heard(from.memory->frames()))};
}

KeptModel::Sound KeptModel::read(const Remembered& from, const Span& span, bool trims) const
{
    const engine::Project& project = editor_.project();
    Sound sound{.track = from.track,
                .take = from.take,
                .late = from.late,
                .stored = record_.unused_file(project.track(from.track).name)};
    const std::filesystem::path file = project.folder() / sound.stored;
    std::error_code trouble;
    std::filesystem::create_directories(file.parent_path(), trouble);
    std::ofstream(file, std::ios::binary).flush(); // so that no other gets the name
    const std::uint64_t first = less(span.from + from.late, *from.memory->from_frame());
    sound.reading = std::async(
        std::launch::async,
        [memory = from.memory, first, count = static_cast<std::size_t>(span.until - span.from),
         file, trims]() -> Found {
            Found found;
            try {
                auto channels = memory->read(first, count);
                if (!channels) {
                    found.trouble = "Some of what was played is gone from the memory already.";
                }
                std::size_t from_loud = count;
                std::size_t to_loud = 0;
                for (const std::vector<float>& channel :
                     channels ? *channels : std::vector<std::vector<float>>{}) {
                    const auto loud = [](float sample) { return std::abs(sample) > silence; };
                    const auto begin = std::ranges::find_if(channel, loud);
                    if (begin != channel.end()) {
                        from_loud = std::min(
                            from_loud, static_cast<std::size_t>(begin - channel.begin()));
                        to_loud = std::max(
                            to_loud, static_cast<std::size_t>(
                                         std::find_if(channel.rbegin(), channel.rend(), loud).base()
                                         - channel.begin()));
                    }
                }
                if (to_loud > from_loud) {
                    if (trims) {
                        // What is quiet around it belongs to it.
                        const std::size_t before = memory->sample_rate() / 100;
                        const std::size_t after = memory->sample_rate() / 10;
                        from_loud -= std::min(from_loud, before);
                        to_loud = std::min(to_loud + after, count);
                        for (std::vector<float>& channel : *channels) {
                            channel = {channel.begin() + static_cast<std::ptrdiff_t>(from_loud),
                                       channel.begin() + static_cast<std::ptrdiff_t>(to_loud)};
                        }
                    }
                    auto audio = std::make_shared<const engine::AudioData>(memory->sample_rate(),
                                                                           std::move(*channels));
                    engine::write_audio_file(file, *audio);
                    found.audio = std::move(audio);
                    return found;
                }
            } catch (const std::exception& error) {
                found.trouble = error.what();
            }
            std::error_code gone;
            std::filesystem::remove(file, gone);
            return found;
        });
    return sound;
}

void KeptModel::keep_song(Job& job, Lately lately)
{
    std::vector<RecordedEvent>& song = lately.song;
    const auto tick_at = [&](std::uint64_t frame) {
        const auto after = std::ranges::upper_bound(song, frame, {}, &RecordedEvent::frame);
        for (auto mark = after; mark != song.begin();) {
            --mark;
            if (mark->tempo) {
                return mark->tick
                       + static_cast<Tick>(
                           std::llround(static_cast<double>(frame - mark->frame)
                                        / engine::frames_per_tick(rate(), *mark->tempo)));
            }
        }
        return song.front().tick;
    };
    const auto put_in = [&](RecordedEvent event) {
        event.tick = tick_at(event.frame);
        song.insert(std::ranges::upper_bound(song, event.frame, {}, &RecordedEvent::frame),
                    event);
    };
    std::vector<engine::TrackId> tracks;
    for (const Remembered& each : sounds_) {
        const Span span = there_of(each, lately.ran);
        if (span.empty()) {
            continue;
        }
        put_in({.kind = Kind::sound_begins,
                .track = each.track,
                .frame = span.from,
                .take = each.take,
                .file_frame = span.from + each.late});
        tracks.push_back(each.track);
        job.sounds.push_back(read(each, span, false));
    }
    std::vector<RecordedEvent> played;
    for (const auto& [track, since] : since_) {
        const std::uint64_t from = std::max(lately.ran.from, since);
        const auto of_track = [&, id = track](const RecordedEvent& event) {
            return event.track == id && event.frame < lately.ran.until;
        };
        if (from < lately.ran.until
            && std::ranges::any_of(notes_, [&](const RecordedEvent& event) {
                   return of_track(event) && event.frame >= from && event.message.is_note_on();
               })) {
            put_in({.kind = Kind::notes_begin, .track = track, .frame = from});
            tracks.push_back(track);
            std::ranges::copy_if(notes_, std::back_inserter(played), of_track);
        }
    }
    if (tracks.empty()) {
        return;
    }
    // What is there stays (REC-38).
    const engine::Project& project = editor_.project();
    std::erase_if(tracks, [&](engine::TrackId id) {
        const auto& clips = project.track(id).timeline;
        Tick from = song.front().tick;
        Tick until = song.front().tick;
        for (const RecordedEvent& event : song) {
            from = std::min(from, event.tick);
            until = std::max(until, event.tick);
        }
        return std::ranges::none_of(clips, [&](const engine::TimelineClip& clip) {
            return clip.position < until && clip.end(project.tempo_map()) > from;
        });
    });
    engine::Recording& recording = job.song.emplace();
    recording.set_sample_rate(rate());
    recording.set_notes(0, false);
    recording.set_beside(std::move(tracks));
    for (const RecordedEvent& event : played) {
        recording.take(event, project);
    }
    for (const RecordedEvent& event : song) {
        recording.take(event, project);
    }
    job.until = song.back().tick;
}

std::optional<engine::MidiClip> KeptModel::notes_of(engine::TrackId track, const Span& span,
                                                    engine::Tempo tempo) const
{
    struct Key {
        engine::MidiMessage message{};
        std::uint64_t from = 0;
        std::uint64_t until = 0;
        bool held = true;
    };
    std::vector<Key> keys;
    std::vector<const RecordedEvent*> moves;
    for (const RecordedEvent& event : notes_) {
        const engine::MidiMessage& message = event.message;
        if (event.track != track || event.frame < span.from || event.frame >= span.until) {
            continue;
        }
        if (engine::MidiController::of(message)) {
            moves.push_back(&event);
        }
        if (!message.is_note_on() && !message.is_note_off()) {
            continue;
        }
        for (Key& key : keys) {
            if (key.held && key.message.channel() == message.channel()
                && key.message.data1 == message.data1) {
                key.held = false;
                key.until = event.frame;
            }
        }
        if (message.is_note_on() && message.data2 > 0) {
            keys.push_back({.message = message, .from = event.frame, .until = span.until});
        }
    }
    if (keys.empty()) {
        return std::nullopt;
    }
    const auto tick_of = [&, begins = keys.front().from](std::uint64_t frame) {
        return static_cast<Tick>(std::llround(static_cast<double>(less(frame, begins))
                                              / engine::frames_per_tick(rate(), tempo)));
    };
    engine::MidiClip clip;
    clip.scale = editor_.project().scale();
    for (const Key& key : keys) {
        const Tick start = tick_of(key.from);
        clip.notes.push_back({.pitch = key.message.data1,
                              .start = start,
                              .length = std::max<Tick>(tick_of(key.until) - start, 1),
                              .velocity = key.message.data2});
        clip.length = std::max(clip.length, clip.notes.back().end());
    }
    engine::normalize_notes(clip.notes);
    engine::ControllerTake controllers;
    for (const RecordedEvent* const move : moves) {
        if (const Tick at = tick_of(move->frame); at < clip.length) {
            controllers.add(at, move->message);
        }
    }
    clip.controllers = controllers.curves();
    clip.loop = false;
    return clip;
}

void KeptModel::keep_stood(Job& job, const Lately& lately)
{
    if (lately.stood.empty()) {
        return;
    }
    for (const Remembered& each : sounds_) {
        if (const Span span = there_of(each, lately.stood); !span.empty()) {
            job.stood.push_back(read(each, span, true));
        }
    }
    const engine::Tempo tempo = editor_.project().tempo_map().tempo_at(lately.at);
    for (const auto& [track, since] : since_) {
        const Span span{.from = std::max(lately.stood.from, since), .until = lately.stood.until};
        if (auto clip = notes_of(track, span, tempo)) {
            job.notes.push_back({.track = track, .clip = std::move(*clip)});
        }
    }
}

void KeptModel::keep()
{
    if (!remembers()) {
        message_ = minutes_ == 0 ? "The memory for what was played is switched off in the audio "
                                   "settings."
                                 : "Arm a track first: what comes in on it is remembered.";
        return;
    }
    if (std::string refused = record_.no_room(); !refused.empty()) {
        message_ = std::move(refused);
        return;
    }
    record_.poll(); // what was played last
    std::uint64_t late = record_.notes_late();
    for (const Remembered& each : sounds_) {
        late = std::max(late, each.late);
    }
    // Of what is played now nothing has come in yet.
    const std::uint64_t now = less(engine_.recorder().state().told_until, late);
    Lately found = lately(now);
    Job job;
    keep_stood(job, found);
    if (!found.song.empty() && !found.ran.empty() && (found.runs || found.ran.until > kept_to_)
        && !editor_.holds_back()) {
        keep_song(job, std::move(found));
    }
    kept_to_ = std::max(kept_to_, now);
    jobs_.push_back(std::move(job));
    poll();
}

void KeptModel::poll()
{
    for (const Remembered& each : sounds_) {
        each.memory->make_room();
    }
    follow_armed();
    trim();
    using namespace std::chrono_literals;
    while (!jobs_.empty()) {
        Job& job = jobs_.front();
        for (std::vector<Sound>* const sounds : {&job.sounds, &job.stood}) {
            for (Sound& sound : *sounds) {
                if (sound.reading.valid()) {
                    if (sound.reading.wait_for(0s) != std::future_status::ready) {
                        return;
                    }
                    sound.found = sound.reading.get();
                }
            }
        }
        Job ready = std::move(job);
        jobs_.pop_front();
        write(ready);
    }
}

void KeptModel::finish()
{
    for (Job& job : jobs_) {
        for (std::vector<Sound>* const sounds : {&job.sounds, &job.stood}) {
            for (Sound& sound : *sounds) {
                if (sound.reading.valid()) {
                    sound.reading.wait();
                }
            }
        }
    }
    poll();
}

void KeptModel::write(Job& job)
{
    std::string trouble;
    for (std::vector<Sound>* const sounds : {&job.sounds, &job.stood}) {
        for (const Sound& sound : *sounds) {
            if (trouble.empty()) {
                trouble = sound.found.trouble;
            }
        }
        std::erase_if(*sounds, [this](const Sound& sound) {
            return sound.found.audio == nullptr
                   || track_of(editor_.project(), sound.track) == nullptr;
        });
    }
    std::erase_if(job.notes, [this](const Notes& notes) {
        return track_of(editor_.project(), notes.track) == nullptr;
    });
    std::vector<std::string> names; // of the tracks
    const auto say = [&](engine::TrackId id) {
        const std::string& name = editor_.project().track(id).name;
        if (std::ranges::find(names, name) == names.end()) {
            names.push_back(name);
        }
    };
    const auto into_slot = [](engine::Project& project, engine::TrackId id, engine::AnyClip clip) {
        const engine::Track& track = *track_of(project, id);
        std::size_t scene = track.slots.size();
        while (scene > 0 && track.slots[scene - 1].empty()) {
            --scene;
        }
        if (scene == track.slots.size()) {
            (void)project.add_scene();
        }
        project.put_recorded(id, scene, project.reserve_clip_id(), std::move(clip));
    };
    std::string refused;
    if (job.song || !job.stood.empty() || !job.notes.empty()) {
        refused = editor_.edit(played("Keep What Was Played"), [&] {
            engine::Project& project = editor_.project();
            if (job.song) {
                engine::Recording::Written written = job.song->write(project, {}, job.until);
                std::vector<RecordModel::RecordedClip> clips;
                for (const Sound& sound : job.sounds) {
                    for (engine::RecordedPart& part : job.song->parts_of(
                             sound.take, sound.late, sound.found.audio->sample_rate(),
                             sound.found.audio->frames(), job.until)) {
                        clips.push_back({sound.stored, sound.found.audio, std::move(part)});
                    }
                }
                record_.place(project, std::move(clips), written);
                std::ranges::for_each(written.tracks, say);
            }
            for (const Sound& sound : job.stood) {
                engine::AnyClip clip =
                    project.recorded_clip(sound.stored, sound.found.audio).clip;
                clip.audio()->loop = false;
                into_slot(project, sound.track, std::move(clip));
                say(sound.track);
            }
            for (Notes& notes : job.notes) {
                notes.clip.name = project.track(notes.track).name;
                into_slot(project, notes.track, std::move(notes.clip));
                say(notes.track);
            }
        });
    }
    ++written_;
    std::string all;
    for (const std::string& name : names) {
        all += (all.empty() ? "" : ", ") + name;
    }
    message_ = !refused.empty() ? "What was played could not be kept: " + refused
               : all.empty()    ? (trouble.empty() ? "Nothing came in on the armed tracks." : "")
                                : "Kept what was played: " + all + ".";
    if (!trouble.empty()) {
        *message_ += (message_->empty() ? "" : " ") + trouble;
    }
}

std::optional<std::string> KeptModel::take_message()
{
    return std::exchange(message_, std::nullopt);
}

} // namespace evenflow::app
