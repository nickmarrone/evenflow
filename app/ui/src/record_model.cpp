// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/record_model.hpp>

#include <evenflow/app/clip_region.hpp>
#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <chrono>
#include <exception>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace evenflow::app {
namespace {

// After so many polls without a word from the engine, no audio is running.
constexpr int most_polls = 10;

std::string names_of(const engine::Project& project, const engine::Recording::Written& written)
{
    const std::vector<engine::TrackId>& tracks = written.tracks;
    constexpr std::size_t most = 4;
    std::string names;
    for (std::size_t n = 0; n < std::min(tracks.size(), most); ++n) {
        names += n == 0 ? "" : ", ";
        names += tracks[n] == engine::main_track ? "Main" : project.track(tracks[n]).name;
    }
    if (tracks.size() > most) {
        names += " and " + std::to_string(tracks.size() - most) + " more";
    }
    if (written.tempo) {
        names += tracks.empty() ? "the tempo" : ", and the tempo";
    }
    return names;
}

// "0:12", "3:05", "1:02:40".
std::string length_text(double seconds)
{
    const auto whole = static_cast<long long>(seconds + 0.5);
    const auto two = [](long long number) {
        return (number < 10 ? "0" : "") + std::to_string(number);
    };
    const long long hours = whole / 3600;
    const long long minutes = whole / 60 % 60;
    return (hours > 0 ? std::to_string(hours) + ":" + two(minutes) : std::to_string(minutes)) + ":"
           + two(whole % 60);
}

// The track's name with nothing in it that a system does not take in that of a file (REC-27).
std::string file_name_of(const std::string& track)
{
    std::string name;
    for (const char each : track) {
        if (engine::as_file_name(std::string(1, each) + "x").front() == each) {
            name.push_back(each);
        }
    }
    const auto first = name.find_first_not_of(" .");
    if (first == std::string::npos) {
        return "Recording";
    }
    return name.substr(first, name.find_last_not_of(" .") - first + 1);
}

} // namespace

RecordModel::~RecordModel()
{
    drop_takes();
}

RecordModel::State RecordModel::state() const noexcept
{
    return !recording_ || ending_    ? State::off
           : recording_->begun() ? State::records
                                 : State::waits;
}

void RecordModel::toggle()
{
    if (recording_) {
        if (!ending_) {
            engine_.set_recording(false);
            ending_ = 0;
        }
        return;
    }
    if (editor_.holds_back()) {
        return;
    }
    result_.reset();
    drain(); // what was before is not lost with this
    recording_.emplace();
    recording_->set_sample_rate(engine_.device_rate());
    recording_->set_notes(engine_.notes_late(output_latency_ ? output_latency_() : 0),
                          adds_notes_);
    for (const engine::RecordedEvent& event : lately_) {
        recording_->take(event, editor_.project());
    }
    engine_.set_adds_notes(adds_notes_);
    not_again_.clear();
    follow_armed(); // first, so that they begin with it
    engine_.set_recording(true);
}

std::filesystem::path RecordModel::unused_file(const std::string& track) const
{
    const std::string name = file_name_of(track);
    const auto taken = [&](const std::filesystem::path& stored) {
        const auto same = [&](const Take& take) { return take.stored == stored; };
        std::error_code trouble;
        return std::filesystem::exists(editor_.project().folder() / stored, trouble)
               || std::ranges::any_of(takes_, same)
               || std::ranges::any_of(closing_, [&](const Closing& closing) {
                      return std::ranges::any_of(closing.takes, same);
                  });
    };
    for (int number = 1;; ++number) {
        std::filesystem::path stored =
            std::filesystem::path("media")
            / engine::path_from_utf8(name + " " + std::to_string(number) + ".wav");
        if (!taken(stored)) {
            return stored;
        }
    }
}

void RecordModel::begin_take(engine::TrackId track)
{
    Take take{.track = track,
              .sample_rate = engine_.device_rate(),
              .hardware = engine_.taken_hardware(track),
              .channels = engine_.taken_channels(track)};
    if (take.channels == 0 || take.sample_rate == 0) {
        return; // it has nothing to record, or not now
    }
    if (!recorder_ || recorder_rate_ != take.sample_rate) {
        recorder_ = std::make_shared<engine::SoundRecorder>(*disk_, take.sample_rate);
        recorder_rate_ = take.sample_rate;
    }
    const engine::Project& project = editor_.project();
    take.stored = unused_file(project.track(track).name);
    take.recorder = recorder_;
    take.sound = recorder_->begin(project.folder() / take.stored, take.channels);
    if (!take.sound) {
        not_again_.insert(track);
        result_ = Result{.message = "There is no memory left to record "
                                    + project.track(track).name + ".",
                         .by_itself = true};
        return;
    }
    const auto begun = engine_.record_sound(
        track, recorder_, take.sound,
        round_trip_ && !take.hardware.empty() ? round_trip_(take.hardware) : 0);
    if (!begun) {
        recorder_->end(*take.sound);
        not_again_.insert(track);
        return;
    }
    take.number = begun->take;
    take.late = begun->late;
    takes_.push_back(std::move(take));
}

void RecordModel::follow_armed()
{
    const std::vector<engine::TrackId>& armed = engine_.armed_tracks();
    std::erase_if(not_again_, [&](engine::TrackId track) {
        return std::ranges::find(armed, track) == armed.end();
    });
    for (Take& take : takes_) {
        if (take.over) {
            continue;
        }
        const bool changed = take.channels != engine_.taken_channels(take.track)
                             || take.hardware != engine_.taken_hardware(take.track);
        if (std::ranges::find(armed, take.track) == armed.end() || changed) {
            engine_.stop_sound(take.number);
            take.over = true;
            if (changed && recording_->begun()) {
                not_again_.insert(take.track);
            }
        } else if (take.sound->ended() && !recording_->begun()) {
            take.over = true; // the device was opened anew while it waited
        }
    }
    for (const engine::TrackId track : armed) {
        if (!not_again_.contains(track)
            && std::ranges::none_of(takes_, [track](const Take& take) {
                   return take.track == track && !take.over;
               })) {
            begin_take(track);
        }
    }
}

void RecordModel::drop_takes()
{
    for (const Take& take : takes_) {
        engine_.stop_sound(take.number);
    }
    takes_.clear();
}

void RecordModel::drain()
{
    constexpr std::uint64_t remembered = 60; // seconds
    while (const auto event = engine_.take_recorded()) {
        if (event->kind == engine::RecordedEvent::Kind::midi) {
            // The one that has ended takes what was played to its end.
            for (Closing& closing : closing_) {
                closing.recording.take(*event, editor_.project());
            }
            const std::uint64_t oldest = remembered * engine_.device_rate();
            while (!lately_.empty() && lately_.front().frame + oldest < event->frame) {
                lately_.pop_front();
            }
            lately_.push_back(*event);
        }
        if (recording_) {
            recording_->take(*event, editor_.project());
        }
    }
}

void RecordModel::poll()
{
    if (!recording_) {
        drain();
        write_closed(true);
        return;
    }
    // Before what is told: that comes after it, and has the clips as they are now.
    if (recording_->begun() && !ending_) {
        recording_->follow(editor_.project(), engine_.recorded_until());
    }
    const bool overran = engine_.recording_overran();
    (void)engine_.end_recording_without_device();
    drain();
    if (recording_->ended()) {
        close(recording_->lost_device() ? "Recording ended: the audio device went away, or was "
                                          "opened anew."
                                        : "");
    } else if (overran) {
        recording_->end(engine_.recorded_until());
        close("Recording ended: too much happened at once.");
    } else if (ending_ && ++*ending_ > most_polls) {
        finish();
    } else if (!ending_) {
        follow_armed();
    }
    write_closed(true);
}

void RecordModel::finish()
{
    using namespace std::chrono_literals;
    constexpr auto rest = 5ms;
    if (recording_) {
        engine_.set_recording(false);
        drain();
        // The engine is to say where the sounds end.
        for (int n = 0; n < 40 && !takes_.empty() && recording_->begun() && !recording_->ended();
             ++n) {
            std::this_thread::sleep_for(rest);
            (void)engine_.end_recording_without_device();
            drain();
        }
        if (recording_->begun()) {
            recording_->end(engine_.recorded_until());
            close("");
        } else { // it only waited
            drop_takes();
            recording_.reset();
            ending_.reset();
        }
    }
    const auto recorded = [this] {
        std::uint64_t sum = 0;
        for (const Closing& closing : closing_) {
            for (const Take& take : closing.takes) {
                sum += take.sound->frames() + take.sound->written();
            }
        }
        return sum + engine_.told_until();
    };
    const auto begun = std::chrono::steady_clock::now();
    auto moved = begun;
    std::uint64_t seen = recorded();
    while (true) {
        drain();
        write_closed(true);
        const auto now = std::chrono::steady_clock::now();
        if (closing_.empty() || now - begun > 3s || now - moved > 500ms) {
            break;
        }
        std::this_thread::sleep_for(rest);
        if (const std::uint64_t there = recorded(); there != std::exchange(seen, there)) {
            moved = now;
        }
    }
    write_closed(false);
}

void RecordModel::close(std::string why)
{
    for (const Take& take : takes_) {
        engine_.stop_sound(take.number); // one that has not begun
        if (why.empty() && take.sound->cut_short()) {
            why = "There was no memory left to record all of the sound.";
        }
    }
    const bool any_midi = std::ranges::any_of(engine_.armed_tracks(), [&](engine::TrackId id) {
        const auto& tracks = editor_.project().tracks();
        const auto track = std::ranges::find(tracks, id, &engine::Track::id);
        return track != tracks.end() && track->kind == engine::TrackKind::midi;
    });
    closing_.push_back({.recording = std::move(*recording_),
                        .takes = std::exchange(takes_, {}),
                        .until = engine_.recorded_until(),
                        .notes = any_midi,
                        .why = std::move(why)});
    recording_.reset();
    ending_.reset();
    write_closed(true);
}

void RecordModel::write_closed(bool patient)
{
    while (!closing_.empty()) {
        const Closing& next = closing_.front();
        if (patient && !next.recording.lost_device()
            && next.notes && engine_.told_until() < next.recording.notes_until()) {
            return;
        }
        for (Take& take : closing_.front().takes) {
            if (take.audio || take.reading.valid()) {
                continue;
            }
            if (patient && !take.sound->finished()) {
                return;
            }
            if (take.sound->readable() > 0) {
                take.reading = std::async(
                    std::launch::async,
                    [file = take.sound->file()]() -> std::shared_ptr<const engine::AudioData> {
                        return std::make_shared<const engine::AudioData>(
                            engine::read_audio_file(file));
                    });
            }
        }
        for (Take& take : closing_.front().takes) {
            if (!take.reading.valid()) {
                continue;
            }
            if (patient
                && take.reading.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
                return;
            }
            try {
                take.audio = take.reading.get();
            } catch (const std::exception& error) {
                closing_.front().why += (closing_.front().why.empty() ? "" : " ")
                                        + engine::utf8(take.stored.filename())
                                        + " could not be read: " + error.what() + ".";
            }
        }
        Closing closing = std::move(closing_.front());
        closing_.pop_front();
        write(closing);
    }
}

void RecordModel::write_takes(engine::Project& project, const engine::Recording& recording,
                              const std::vector<Take>& takes, engine::Tick until,
                              engine::Recording::Written& written) const
{
    for (const Take& take : takes) {
        if (std::ranges::none_of(project.tracks(), [&](const engine::Track& track) {
                return track.id == take.track;
            })) {
            continue; // its file is there still
        }
        const std::uint64_t frames =
            take.audio ? take.audio->frames() : take.sound->readable();
        for (engine::RecordedPart& part :
             recording.parts_of(take.number, take.late, take.sample_rate, frames, until)) {
            engine::TimelineClip placed = project.recorded_clip(take.stored, take.audio);
            engine::AudioClip& clip = *placed.clip.audio();
            clip.stretch = true;
            clip.stretch_mode = stretch_mode_;
            clip.anchors = std::move(part.anchors);
            clip.source_tempo = part.tempo;
            clip.start_tick = 0;
            clip.end_tick = part.until - part.from;
            clip.gaps = std::move(part.gaps);
            project.clear_timeline(part.track, part.from, part.until);
            (void)project.place_clip(part.track, std::move(placed), part.from);
            if (std::ranges::find(written.tracks, part.track) == written.tracks.end()) {
                written.tracks.push_back(part.track);
            }
        }
    }
}

void RecordModel::write(Closing& closing)
{
    engine::Recording::Written written;
    Result result;
    try {
        // What was played is not lost if Lock was switched on in the meantime.
        const std::string refused = editor_.edit(played("Record"), [&] {
            written = closing.recording.write(editor_.project(), around(), closing.until);
            write_takes(editor_.project(), closing.recording, closing.takes, closing.until,
                        written);
        });
        const engine::TempoMap& song = editor_.project().tempo_map();
        result.written = refused.empty() && written.anything();
        result.message =
            !refused.empty() ? refused
            : !written.anything()
                ? "Nothing was recorded: no track was armed or with the Grid, and no control was "
                  "moved."
                : "Recorded into the Timeline: " + names_of(editor_.project(), written) + ", "
                      + length_text(closing.recording.seconds(song, closing.until)) + ".";
        if (const auto gap = closing.recording.first_gap()) {
            result.message += " The audio device lost some of it at " + clip_region::format_position(*gap, song)
                              + ".";
        }
    } catch (const std::exception& error) {
        result = Result{.message = std::string("What was recorded could not be written: ")
                                   + error.what()};
    }
    if (!closing.why.empty()) {
        result.message = closing.why + " " + result.message;
        result.by_itself = true;
    }
    result_ = std::move(result);
}

std::optional<engine::Project> RecordModel::project_so_far() const
{
    const bool goes_on = recording_ && recording_->begun();
    if (!goes_on && closing_.empty()) {
        return std::nullopt;
    }
    engine::Project copy = editor_.project();
    const auto add = [&](const engine::Recording& recording, const std::vector<Take>& takes,
                         engine::Tick until) {
        engine::Recording::Written written = recording.write(copy, around(), until);
        write_takes(copy, recording, takes, until, written);
    };
    for (const Closing& closing : closing_) {
        add(closing.recording, closing.takes, closing.until);
    }
    if (goes_on) {
        add(*recording_, takes_, engine_.recorded_until());
    }
    return copy;
}

std::optional<RecordModel::Result> RecordModel::take_result()
{
    return std::exchange(result_, std::nullopt);
}

} // namespace evenflow::app
