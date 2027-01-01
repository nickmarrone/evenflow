// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/record_model.hpp>

#include <evenflow/app/clip_region.hpp>
#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace evenflow::app {
namespace {

// After so many polls without a word from the engine, no audio is running.
constexpr int most_polls = 10;

// Seconds that the disk has room for (REC-31).
constexpr double least_room = 60.0;
constexpr double little_room = 600.0;
constexpr double told_room = 3600.0;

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

// For a Clip Modulation that is to put the same volts out.
engine::OutputRange range_like(const engine::Project& project,
                               const engine::ModulationSource& source)
{
    const auto* const output = std::get_if<engine::ModuleOutput>(&source);
    const engine::Modulator* const module =
        output != nullptr ? project.find_modulator(output->module) : nullptr;
    const engine::CvRange usual = engine::Modulator{.kind = engine::ClipModulation{}}.range();
    const engine::CvRange range = module != nullptr ? module->range(output->output)
                                  : project.goes_one_way(source) ? engine::cv_unipolar
                                                                 : usual;
    const auto same = std::ranges::find_if(engine::output_range_words, [&](const auto& word) {
        const engine::CvRange each = engine::range_for(word.value, usual);
        return each.low == range.low && each.high == range.high;
    });
    return same != engine::output_range_words.end() ? same->value : engine::OutputRange::either_10;
}

// What the output moved the new module does from now on, which has the same volts.
void take_cables(engine::Project& project, const engine::ModulationSource& output,
                 engine::ModulatorId into)
{
    const std::vector<engine::ModulationAmount> all = project.amounts();
    for (const engine::ModulationAmount& cable : all) {
        if (cable.source != output) {
            continue;
        }
        project.remove_amount(cable.id);
        const engine::AmountId made =
            project.add_offset(into, cable.destination, cable.strength);
        project.set_amount_curve(made, cable.curve);
        project.set_amount_unipolar(made, cable.unipolar);
        if (cable.mode == engine::ModulationMode::range) {
            project.set_amount_range(made, cable.minimum, cable.maximum);
        } else if (cable.mode == engine::ModulationMode::octaves) {
            project.set_amount_octaves(made);
        }
    }
}

} // namespace

RecordModel::RecordModel(ProjectEditor& editor, engine::Engine& engine)
    : editor_(editor), engine_(engine)
{
    use(editor_.project().record_settings());
    editor_.add_heard(this, {.differs = [this] { return adds_heard_notes(); },
                             .change = [this](engine::Project& heard) { add_notes(heard); }});
}

RecordModel::~RecordModel()
{
    editor_.remove_heard(this);
    for (const std::shared_ptr<Heard>& heard : voltages_) {
        engine_.recorder().stop_voltage(heard->tape);
    }
    drop_takes();
    std::error_code trouble;
    for (const std::shared_ptr<engine::RecordedSound>& sound : dropped_) {
        std::filesystem::remove(sound->file(), trouble);
    }
}

void RecordModel::use(const engine::RecordSettings& settings) noexcept
{
    engine_.recorder().set_count_in(settings.count_in);
    engine_.recorder().set_punches(settings.punches);
}

void RecordModel::change(const engine::RecordSettings& settings)
{
    if (settings != editor_.project().record_settings()) {
        editor_.project().set_record_settings(settings);
        use(settings);
    }
}

void RecordModel::set_count_in(int bars)
{
    engine::RecordSettings settings = editor_.project().record_settings();
    settings.count_in = bars;
    change(settings);
}

void RecordModel::set_punches(bool on)
{
    if (editor_.holds_back()) {
        return;
    }
    engine::RecordSettings settings = editor_.project().record_settings();
    settings.punches = on;
    change(settings);
}

void RecordModel::set_adds_notes(bool adds)
{
    if (editor_.holds_back()) {
        return;
    }
    engine::RecordSettings settings = editor_.project().record_settings();
    settings.adds_notes = adds;
    change(settings);
}

const engine::RecordSettings& RecordModel::settings() const
{
    return editor_.project().record_settings();
}

RecordModel::State RecordModel::state() const noexcept
{
    return !recording_ || ending_                               ? State::off
           : recording_->begun() && !recording_->pauses() ? State::records
                                                          : State::waits;
}

void RecordModel::toggle()
{
    if (recording_) {
        if (!ending_) {
            engine_.recorder().set_on(false);
            ending_ = 0;
        }
        return;
    }
    if (editor_.holds_back()) {
        return;
    }
    result_.reset();
    if (std::string refused = no_room(); !refused.empty()) {
        result_ = Result{.message = std::move(refused)};
        return;
    }
    drain(); // what was before is not lost with this
    recording_.emplace();
    recording_->set_sample_rate(engine_.device_rate());
    recording_->set_notes(engine_.recorder().notes_late(output_latency_ ? output_latency_() : 0),
                          settings().adds_notes);
    for (const engine::RecordedEvent& event : lately_) {
        recording_->take(event, editor_.project());
    }
    engine_.recorder().set_adds_notes(settings().adds_notes);
    heard_keys_ = recording_->keys_moved();
    not_again_.clear();
    for (const std::shared_ptr<Heard>& heard : voltages_) {
        heard->failed = false;
    }
    follow_armed(); // first, so that they begin with it
    engine_.recorder().set_on(true);
}

std::string RecordModel::no_room()
{
    look_at_disk();
    return seconds_left_ && *seconds_left_ < least_room
               ? "There is room for less than a minute of recording on the disk. Make room there "
                 "first."
               : "";
}

std::filesystem::path RecordModel::unused_file(const std::string& track) const
{
    const std::string name = file_name_of(track);
    const auto taken = [&](const std::filesystem::path& stored) {
        std::error_code trouble;
        const std::filesystem::path file = editor_.project().folder() / stored;
        return std::filesystem::exists(file, trouble)
               || std::ranges::any_of(begun_, [&](const auto& each) {
                      const auto sound = each.lock();
                      return sound && sound->file() == file;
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

std::optional<RecordModel::NewSound> RecordModel::begin_sound(engine::TrackId track)
{
    NewSound made{.sample_rate = engine_.device_rate(),
                  .channels = engine_.recorder().taken_channels(track),
                  .hardware = engine_.recorder().taken_hardware(track)};
    if (made.channels == 0 || made.sample_rate == 0) {
        return std::nullopt; // it has nothing to record, or not now
    }
    return begin_file(track, std::move(made));
}

std::optional<RecordModel::NewSound> RecordModel::begin_file(engine::TrackId track, NewSound made)
{
    if (!recorder_ || recorder_rate_ != made.sample_rate) {
        recorder_ = {new engine::SoundRecorder(*disk_, made.sample_rate),
                     [disk = disk_](engine::SoundRecorder* recorder) { delete recorder; }};
        recorder_rate_ = made.sample_rate;
    }
    const engine::Project& project = editor_.project();
    made.stored = unused_file(project.track(track).name);
    made.recorder = recorder_;
    made.sound = recorder_->begin(project.folder() / made.stored, made.channels);
    if (!made.sound) {
        result_ = Result{.message = "There is no memory left to record "
                                    + project.track(track).name + ".",
                         .by_itself = true};
        return std::nullopt;
    }
    std::erase_if(begun_, [](const auto& each) { return each.expired(); });
    begun_.push_back(made.sound);
    made.round_trip = round_trip(made.hardware);
    return made;
}

std::uint64_t RecordModel::behind_disk() const noexcept
{
    std::uint64_t most = 0;
    for (const auto& each : begun_) {
        if (const auto sound = each.lock()) {
            const std::uint64_t written = sound->written(); // first: it only grows up to frames()
            most = std::max(most, sound->frames() - written);
        }
    }
    return most;
}

void RecordModel::begin_take(engine::TrackId track)
{
    if (engine_.recorder().taken_channels(track) == 0 || engine_.device_rate() == 0) {
        return;
    }
    std::optional<NewSound> made = begin_sound(track);
    if (!made) {
        not_again_.insert(track);
        return;
    }
    Take take{.track = track,
              .sample_rate = made->sample_rate,
              .stored = std::move(made->stored),
              .recorder = std::move(made->recorder),
              .sound = std::move(made->sound),
              .hardware = std::move(made->hardware),
              .channels = made->channels};
    const auto begun = engine_.recorder().record_sound(track, take.recorder, take.sound,
                                                          made->round_trip);
    if (!begun) {
        recorder_->end(*take.sound);
        not_again_.insert(track);
        return;
    }
    take.number = begun->take;
    take.late = begun->late;
    takes_.push_back(std::move(take));
}

void RecordModel::begin_take(const std::shared_ptr<Heard>& heard)
{
    const engine::TrackId track = heard->of.track;
    std::optional<NewSound> made;
    if (engine_.device_rate() != 0) {
        made = begin_file(track, {.sample_rate = engine_.device_rate(), .channels = 1});
    }
    heard->failed = !made;
    if (!made) {
        return;
    }
    Take take{.voltage = heard,
              .track = track,
              .sample_rate = made->sample_rate,
              .stored = std::move(made->stored),
              .recorder = std::move(made->recorder),
              .sound = std::move(made->sound),
              .channels = made->channels};
    const auto begun =
        engine_.recorder().record_voltage(track, heard->tape, take.recorder, take.sound);
    if (!begun) {
        recorder_->end(*take.sound);
        heard->failed = true;
        return;
    }
    take.number = begun->take;
    take.late = begun->late;
    takes_.push_back(std::move(take));
}

void RecordModel::follow_armed()
{
    const std::vector<engine::TrackId>& armed = engine_.recorder().armed_tracks();
    std::erase_if(not_again_, [&](engine::TrackId track) {
        return std::ranges::find(armed, track) == armed.end();
    });
    for (Take& take : takes_) {
        if (take.over) {
            continue;
        }
        if (take.voltage) {
            if (take.voltage->over) {
                engine_.recorder().stop_sound(take.number);
                take.over = true;
            }
            continue;
        }
        const bool changed = take.channels != engine_.recorder().taken_channels(take.track)
                             || take.hardware != engine_.recorder().taken_hardware(take.track);
        if (std::ranges::find(armed, take.track) == armed.end() || changed) {
            engine_.recorder().stop_sound(take.number);
            take.over = true;
            if (changed && recording_->begun()) {
                not_again_.insert(take.track);
            }
        } else if (take.sound->ended() && !take.sound->cut_short()) {
            // The device was opened anew while it waited, or the range is over (REC-21), or was
            // not reached.
            take.over = true;
        }
    }
    std::erase_if(takes_, [this](const Take& take) {
        const bool useless = take.ended && !recording_->has_sound(take.number);
        if (useless) {
            dropped_.push_back(take.sound);
        }
        return useless;
    });
    for (const engine::TrackId track : armed) {
        if (!not_again_.contains(track)
            && std::ranges::none_of(takes_, [track](const Take& take) {
                   return take.track == track && !take.over && !take.voltage;
               })) {
            begin_take(track);
        }
    }
    for (const std::shared_ptr<Heard>& heard : voltages_) {
        if (heard->of.as == Voltage::As::audio && !heard->failed
            && std::ranges::none_of(takes_, [&](const Take& take) {
                   return take.voltage == heard && !take.over;
               })) {
            begin_take(heard);
        }
    }
}

void RecordModel::drop_takes()
{
    for (const Take& take : takes_) {
        engine_.recorder().stop_sound(take.number);
        dropped_.push_back(take.sound);
    }
    takes_.clear();
}

void RecordModel::remove_dropped()
{
    std::erase_if(dropped_, [](const std::shared_ptr<engine::RecordedSound>& sound) {
        if (!sound->finished()) {
            return false;
        }
        std::error_code trouble;
        std::filesystem::remove(sound->file(), trouble); // what came in before nothing
        return true;
    });
}

void RecordModel::drain()
{
    drain_voltages();
    constexpr std::uint64_t remembered = 60; // seconds
    while (auto event = engine_.recorder().take_event()) {
        if (event->kind == engine::RecordedEvent::Kind::midi && event->from_port) {
            // All who hear it take off how late notes are; one that is placed as heard is less
            // late than that (REC-13).
            if (const auto late = engine_.recorder().heard_late(event->track)) {
                event->frame += notes_late() - std::min(notes_late(), *late);
            }
        }
        if (event->kept || event->kind == engine::RecordedEvent::Kind::clip_place) {
            for (const auto& [whose, hears] : hearers_) {
                hears(*event);
            }
            continue;
        }
        if (event->kind == engine::RecordedEvent::Kind::midi) {
            hear(*event);
            for (const auto& [whose, hears] : hearers_) {
                hears(*event);
            }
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
            held_.push_back(*event);
        }
    }
    while (!held_.empty() && !waits_for_clip(held_.front())) {
        if (recording_) {
            recording_->take(held_.front(), editor_.project());
        }
        held_.pop_front();
    }
}

bool RecordModel::waits_for_clip(const engine::RecordedEvent& event) const
{
    using Kind = engine::RecordedEvent::Kind;
    return (event.kind == Kind::starts || event.kind == Kind::goes_on) && to_come_
           && to_come_(event.clip);
}

bool RecordModel::records(engine::TrackId track) const
{
    return state() == State::records && engine_.recorder().records_sound(track);
}

std::size_t RecordModel::recorded_tracks() const
{
    return static_cast<std::size_t>(std::ranges::count_if(
        engine_.recorder().armed_tracks(), [this](engine::TrackId track) { return records(track); }));
}

void RecordModel::hear(const engine::RecordedEvent& event)
{
    const engine::MidiMessage& message = event.message;
    const bool on = message.is_note_on() && message.data2 > 0;
    if (!on && !message.is_note_on() && !message.is_note_off()) {
        return;
    }
    Keys& keys = keys_[event.track];
    keys.held.set(message.data1 & 0x7FU, on);
    if (on) {
        keys.level = static_cast<double>(message.data2) / 127.0;
        keys.last = std::chrono::steady_clock::now();
    }
}

RecordModel::NotesIn RecordModel::notes_in(engine::TrackId track) const
{
    using namespace std::chrono_literals;
    const auto found = keys_.find(track);
    if (found == keys_.end()) {
        return {};
    }
    // A short one is seen too. The end of one that has stopped being heard never comes.
    const auto ago = std::chrono::steady_clock::now() - found->second.last;
    const bool held = found->second.held.any();
    return {.level = ago < 100ms || (held && ago < 10s) ? found->second.level : 0.0,
            .any = ago < 2s || (held && ago < 10s)};
}

void RecordModel::take_peaks()
{
    const auto from = [](std::vector<Take>& takes) {
        for (Take& take : takes) {
            while (const auto peak = take.sound->take_peak()) {
                take.peaks->add(*peak);
            }
        }
    };
    from(takes_);
    for (Closing& closing : closing_) {
        from(closing.takes);
    }
}

std::vector<engine::Peak> RecordModel::Growing::peaks(double from_tick, double ticks,
                                                      std::size_t columns) const
{
    constexpr auto each = static_cast<double>(engine::WaveformOverview::frames_per_peak);
    std::vector<engine::Peak> found(columns);
    std::size_t hint = 0;
    const auto place = [&](double tick) {
        const double frame = map->frame_at(tick - static_cast<double>(from - before), hint);
        return static_cast<std::size_t>(std::max(frame / each, 0.0));
    };
    for (std::size_t n = 0; sound && map && n < columns; ++n) {
        const double begins = from_tick + static_cast<double>(n) * ticks;
        const double ends = begins + ticks;
        if (ends <= static_cast<double>(from) || begins >= static_cast<double>(until)) {
            continue;
        }
        const std::size_t first = place(std::max(begins, static_cast<double>(from)));
        found[n] = sound->over(first, std::max(place(ends), first + 1));
    }
    return found;
}

std::vector<RecordModel::Growing> RecordModel::growing() const
{
    std::vector<Growing> all;
    const auto add = [&](const engine::Recording& recording, const std::vector<Take>& takes,
                         engine::Tick now, bool adds) {
        for (const Take& take : takes) {
            for (const engine::RecordedPart& part : recording.parts_of(
                     take.number, take.late, take.sample_rate, take.sound->frames(), now)) {
                if (part.beside) {
                    continue; // the track shows what it plays
                }
                Growing one{.track = part.track,
                            .from = part.from,
                            .until = part.until,
                            .sound = take.peaks,
                            .map = engine::AnchorMap(
                                part.anchors, 1.0,
                                engine::frames_per_tick(take.sample_rate, part.tempo))};
                one.before = part.before;
                for (const engine::RecordingGap& gap : part.gaps) {
                    one.gaps.push_back(part.from - part.before
                                       + static_cast<engine::Tick>(std::llround(
                                           one.map->tick_at(static_cast<double>(gap.frame)))));
                }
                all.push_back(std::move(one));
            }
        }
        for (engine::RecordedNotes& notes : recording.notes_so_far(now)) {
            if (notes.beside) {
                continue;
            }
            all.push_back({.track = notes.track,
                           .from = notes.from,
                           .until = notes.until,
                           .midi = true,
                           .adds = adds,
                           .notes = std::move(notes.notes)});
        }
    };
    for (const Closing& closing : closing_) {
        add(closing.recording, closing.takes, closing.until, closing.adds);
    }
    if (recording_ && recording_->begun()) {
        const auto now = engine_.recorder().state();
        add(*recording_, takes_, now.until, now.adds_notes);
    }
    // Of the passes of a loop range, those are seen that no later one covers.
    for (std::size_t n = all.size(); n-- > 0;) {
        const auto covered = [&](const Growing& later) {
            return !all[n].adds && later.track == all[n].track && later.from <= all[n].from
                   && later.until >= all[n].until;
        };
        if (std::any_of(all.begin() + static_cast<std::ptrdiff_t>(n) + 1, all.end(), covered)) {
            all.erase(all.begin() + static_cast<std::ptrdiff_t>(n));
        }
    }
    return all;
}

std::optional<double> RecordModel::room_for_armed() const
{
    std::size_t channels = 0;
    for (const engine::TrackId track : engine_.recorder().armed_tracks()) {
        channels += engine_.recorder().taken_channels(track);
    }
    const std::uint32_t rate = engine_.device_rate();
    if (channels == 0 || rate == 0) {
        return std::nullopt;
    }
    return engine::SoundRecorder::seconds_left(*disk_, editor_.project().folder() / "media",
                                               channels, rate);
}

void RecordModel::look_at_disk()
{
    looked_at_disk_ = std::chrono::steady_clock::now();
    seconds_left_ = room_for_armed();
    if (seconds_left_ && *seconds_left_ >= told_room) {
        seconds_left_.reset();
    }
}

std::optional<std::string> RecordModel::disk_trouble() const
{
    using Disk = engine::SoundRecorder::DiskState;
    if (recorder_ && (recording_ || !closing_.empty())) {
        switch (recorder_->disk_state()) {
        case Disk::keeps_up: break;
        case Disk::behind:
            return "The disk does not keep up with the recording. What comes in waits in memory.";
        case Disk::full:
            return "The disk is full. What is recorded waits in memory until there is room.";
        case Disk::failing:
            return "The disk does not take what is recorded, which waits in memory.";
        }
    }
    if (seconds_left_ && *seconds_left_ < little_room) {
        return "There is room for less than 10 minutes of recording on the disk.";
    }
    return std::nullopt;
}

void RecordModel::poll()
{
    if (std::chrono::steady_clock::now() - looked_at_disk_ > std::chrono::seconds(1)) {
        look_at_disk();
    }
    take_peaks();
    remove_dropped();
    follow_voltages();
    if (!recording_) {
        drain();
        write_closed(true);
        return;
    }
    // Before what is told: that comes after it, and has the clips as they are now.
    if (recording_->begun() && !ending_) {
        recording_->follow(editor_.project(), engine_.recorder().state().until);
    }
    for (Take& take : takes_) {
        take.ended = take.sound->ended();
    }
    const bool overran = engine_.recorder().state().overran;
    (void)engine_.recorder().end_without_device();
    drain();
    if (recording_->ended()) {
        close(recording_->lost_device() ? "Recording ended: the audio device went away, or was "
                                          "opened anew."
                                        : "");
    } else if (overran) {
        recording_->end(engine_.recorder().state().until);
        close("Recording ended: too much happened at once.");
    } else if (ending_ && held_.empty() && ++*ending_ > most_polls) {
        finish();
    } else if (!ending_) {
        follow_armed();
        hear_added_notes();
    }
    write_closed(true);
}

bool RecordModel::adds_heard_notes() const
{
    return (recording_ && recording_->begun() && engine_.recorder().state().adds_notes)
           || std::ranges::any_of(closing_, &Closing::adds);
}

void RecordModel::add_notes(engine::Project& heard) const
{
    for (const Closing& closing : closing_) {
        closing.recording.add_notes_to(heard, closing.until);
    }
    if (recording_ && recording_->begun() && engine_.recorder().state().adds_notes) {
        // What is played now is heard again after the end of the range.
        const engine::Tick now = engine_.recorder().state().until;
        const engine::Tick end = heard.loop_range().end;
        recording_->add_notes_to(heard, heard.loops() ? std::max(now, end) : now);
    }
}

void RecordModel::hear_added_notes()
{
    using namespace std::chrono_literals;
    if (!recording_->begun() || !engine_.recorder().state().adds_notes || !editor_.project().loops()
        || recording_->keys_moved() == heard_keys_) {
        return;
    }
    heard_keys_ = recording_->keys_moved();
    editor_.hear_anew(100ms);
}

void RecordModel::finish()
{
    using namespace std::chrono_literals;
    constexpr auto rest = 5ms;
    if (recording_) {
        engine_.recorder().set_on(false);
        drain();
        // The engine is to say where the sounds end.
        for (int n = 0; n < 40 && !takes_.empty() && recording_->begun() && !recording_->ended();
             ++n) {
            std::this_thread::sleep_for(rest);
            (void)engine_.recorder().end_without_device();
            drain();
        }
        if (recording_->begun()) {
            recording_->end(engine_.recorder().state().until);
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
        return sum + engine_.recorder().state().told_until;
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
        engine_.recorder().stop_sound(take.number); // one that has not begun
        if (why.empty() && take.sound->cut_short()) {
            why = "There was no memory left to record all of the sound.";
        }
    }
    std::erase_if(takes_, [this](const Take& take) {
        const bool useless = !recording_->has_sound(take.number); // it waited for more
        if (useless) {
            dropped_.push_back(take.sound);
        }
        return useless;
    });
    drain_voltages();
    const bool any_midi = std::ranges::any_of(
        engine_.recorder().armed_tracks(), [&](engine::TrackId id) {
        const auto& tracks = editor_.project().tracks();
        const auto track = std::ranges::find(tracks, id, &engine::Track::id);
        return track != tracks.end() && track->kind == engine::TrackKind::midi;
    });
    closing_.push_back({.recording = std::move(*recording_),
                        .takes = std::exchange(takes_, {}),
                        .until = engine_.recorder().state().until,
                        .voltages = voltages_,
                        .notes = any_midi,
                        .adds = engine_.recorder().state().adds_notes,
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
            && next.notes && engine_.recorder().state().told_until < next.recording.notes_until()) {
            return;
        }
        // What the modules make comes later than where the song was.
        if (patient && !next.recording.lost_device()
            && std::ranges::any_of(next.voltages, [&](const std::shared_ptr<Heard>& heard) {
                   return !heard->over
                          && heard->tape->until()
                                 < static_cast<std::int64_t>(next.recording.last_frame());
               })) {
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
                    [file = take.sound->file(), open = editor_.project().sound_opener()] {
                        return open(file);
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
        // The Lane does from now on what the output did, which goes nowhere any more; and what
        // went into a clip has a Clip Modulation there. As a sound it is armed for the next.
        for (const std::shared_ptr<Heard>& heard : closing.voltages) {
            if (heard->of.as != Voltage::As::audio && !heard->over) {
                stop(*heard);
            }
        }
        std::erase_if(voltages_, [](const auto& heard) { return heard->over; });
    }
}

void RecordModel::write_takes(engine::Project& project, const engine::Recording& recording,
                              const std::vector<Take>& takes, engine::Tick until,
                              engine::Recording::Written& written) const
{
    std::vector<RecordedClip> clips;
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
            clips.push_back({take.stored, take.audio, std::move(part), take.voltage != nullptr});
        }
    }
    place(project, std::move(clips), written);
}

void RecordModel::place(engine::Project& project, std::vector<RecordedClip> clips,
                        engine::Recording::Written& written) const
{
    // All that gives way first, so that what is recorded lies above it in one row.
    for (const auto& [stored, audio, part, volts] : clips) {
        if (!part.beside && !part.broken_off) {
            project.keep_as_takes(part.track, part.from, part.until);
        }
    }
    for (auto& [stored, audio, part, volts] : clips) {
        engine::TimelineClip placed = project.recorded_clip(stored, audio);
        engine::AudioClip& clip = *placed.clip.audio();
        if (volts) {
            clip.stretch = false;
            clip.start = part.frame;
            clip.end = part.anchors.back().sample;
        } else {
            clip.stretch = true;
            clip.start_tick = part.before;
            clip.end_tick = part.before + part.until - part.from;
        }
        clip.stretch_mode = stretch_mode_;
        clip.anchors = std::move(part.anchors);
        clip.source_tempo = part.tempo;
        clip.gaps = std::move(part.gaps);
        placed.position = part.from;
        placed.broken_off = part.broken_off;
        (void)project.add_takes(part.track, {placed});
        // Else the track has the clips that it played there (REC-11), or a pass that is whole
        // (TAKE-3).
        if (!part.beside && !part.broken_off) {
            (void)project.place_clip(part.track, std::move(placed), part.from);
        }
        if (std::ranges::find(written.tracks, part.track) == written.tracks.end()) {
            written.tracks.push_back(part.track);
        }
    }
}

void RecordModel::write(Closing& closing)
{
    list(closing.recording, closing.takes, closing.until, written_files_);
    ++written_;
    engine::Recording::Written written;
    std::vector<std::string> too_fast;
    Result result;
    try {
        // What was played is not lost if Lock was switched on in the meantime.
        const std::string refused = editor_.edit(played("Record"), [&] {
            written = closing.recording.write(editor_.project(), around(), closing.until);
            write_takes(editor_.project(), closing.recording, closing.takes, closing.until,
                        written);
            too_fast = write_voltages(editor_.project(), closing.recording, closing.voltages,
                                      closing.until, written);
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
        for (const std::string& name : too_fast) {
            result.message += " " + name + " moves faster than the points of CV: record it as "
                              "audio.";
        }
        if (const auto gap = closing.recording.first_gap()) {
            result.message += " The audio device lost some of it at " + clip_region::format_position(*gap, song)
                              + ".";
        }
    } catch (const std::exception& error) {
        result = Result{.message = std::string("What was recorded could not be written: ")
                                   + error.what()};
    }
    if (closing.adds && !result.written) {
        editor_.hear_anew({}); // without what was heard already
    }
    if (!closing.why.empty()) {
        result.message = closing.why + " " + result.message;
        result.by_itself = true;
    }
    result_ = std::move(result);
}

void RecordModel::list(const engine::Recording& recording, const std::vector<Take>& takes,
                       engine::Tick until, std::vector<engine::ListedRecording>& files) const
{
    const auto& tracks = editor_.project().tracks();
    for (const Take& take : takes) {
        if (take.sound->frames() == 0) {
            continue;
        }
        const auto track = std::ranges::find(tracks, take.track, &engine::Track::id);
        engine::ListedRecording& file = files.emplace_back();
        file.file = take.stored;
        file.track = track != tracks.end() ? track->name : engine::utf8(take.stored.stem());
        const std::vector<engine::RecordedPart> parts = recording.parts_of(
            take.number, take.late, take.sample_rate, take.sound->frames(), until);
        if (!parts.empty()) {
            file.at = parts.front().from;
            file.frame = parts.front().frame;
            file.tempo = parts.front().tempo;
        }
    }
}

std::vector<engine::ListedRecording> RecordModel::files() const
{
    std::vector<engine::ListedRecording> all = written_files_;
    for (const Closing& closing : closing_) {
        list(closing.recording, closing.takes, closing.until, all);
    }
    if (recording_ && recording_->begun()) {
        list(*recording_, takes_, engine_.recorder().state().until, all);
    }
    return all;
}

std::optional<engine::Project> RecordModel::project_so_far() const
{
    const bool goes_on = recording_ && recording_->begun();
    if (!busy()) {
        return std::nullopt;
    }
    engine::Project copy = editor_.project();
    const auto add = [&](const engine::Recording& recording, const std::vector<Take>& takes,
                         const std::vector<std::shared_ptr<Heard>>& voltages, engine::Tick until) {
        engine::Recording::Written written = recording.write(copy, around(), until);
        write_takes(copy, recording, takes, until, written);
        (void)write_voltages(copy, recording, voltages, until, written);
    };
    for (const Closing& closing : closing_) {
        add(closing.recording, closing.takes, closing.voltages, closing.until);
    }
    if (goes_on) {
        add(*recording_, takes_, voltages_, engine_.recorder().state().until);
    }
    return copy;
}

std::vector<RecordModel::Voltage> RecordModel::armed_voltages() const
{
    std::vector<Voltage> all;
    for (const std::shared_ptr<Heard>& heard : voltages_) {
        all.push_back(heard->of);
    }
    return all;
}

const RecordModel::Voltage*
RecordModel::armed_voltage(const engine::ModulationSource& output) const
{
    const auto found = std::ranges::find_if(
        voltages_, [&](const auto& heard) { return heard->of.output == output; });
    return found != voltages_.end() ? &(*found)->of : nullptr;
}

std::string RecordModel::arm_voltage(Voltage voltage)
{
    const engine::Project& project = editor_.project();
    if (!project.has(voltage.output)) {
        return "That output is no longer there.";
    }
    const auto track = std::ranges::find(project.tracks(), voltage.track, &engine::Track::id);
    switch (voltage.as) {
    case Voltage::As::lane:
        if (!project.has(voltage.lane) || !engine::can_be_automated(voltage.lane)) {
            return "What it is to be recorded into is no longer there.";
        }
        break;
    case Voltage::As::clip:
        if (track == project.tracks().end()
            || !project.can_add_clip_modulation(voltage.track)) {
            return "There can be no more Clip Modulation on that track.";
        }
        break;
    case Voltage::As::audio:
        if (track == project.tracks().end() || track->kind != engine::TrackKind::audio) {
            return "A voltage is recorded as audio onto an Audio Track.";
        }
        break;
    }
    disarm_voltage(voltage.output);
    auto heard = std::make_shared<Heard>();
    heard->tape = engine_.recorder().tape_voltage(
        voltage.as == Voltage::As::lane ? engine::TapedSignal{voltage.lane}
                                        : engine::TapedSignal{voltage.output});
    heard->of = std::move(voltage);
    voltages_.push_back(std::move(heard));
    return {};
}

void RecordModel::disarm_voltage(const engine::ModulationSource& output)
{
    for (const std::shared_ptr<Heard>& heard : voltages_) {
        if (heard->of.output == output) {
            stop(*heard);
        }
    }
    std::erase_if(voltages_, [](const auto& heard) { return heard->over; });
}

void RecordModel::stop(Heard& heard)
{
    drain_voltages();
    engine_.recorder().stop_voltage(heard.tape);
    heard.over = true;
}

void RecordModel::follow_voltages()
{
    const engine::Project& project = editor_.project();
    const auto gone = [&](const Voltage& voltage) {
        return !project.has(voltage.output)
               || (voltage.as == Voltage::As::lane
                       ? !project.has(voltage.lane)
                       : std::ranges::none_of(project.tracks(), [&](const engine::Track& track) {
                             return track.id == voltage.track;
                         }));
    };
    for (const std::shared_ptr<Heard>& heard : voltages_) {
        if (gone(heard->of)) {
            stop(*heard);
        }
    }
    std::erase_if(voltages_, [](const auto& heard) { return heard->over; });
}

void RecordModel::drain_voltages()
{
    std::vector<std::shared_ptr<Heard>> all = voltages_;
    for (const Closing& closing : closing_) {
        for (const auto& heard : closing.voltages) {
            if (std::ranges::find(all, heard) == all.end()) {
                all.push_back(heard);
            }
        }
    }
    for (const std::shared_ptr<Heard>& heard : all) {
        while (const auto point = heard->tape->read()) {
            heard->points.push_back(*point);
        }
        if (recording_ || !closing_.empty()) {
            continue;
        }
        // Only of the last seconds, and how the line came to there.
        const std::int64_t least =
            heard->tape->until() - 2 * static_cast<std::int64_t>(engine_.device_rate());
        const auto first = std::ranges::find_if(
            heard->points, [least](const engine::TapedPoint& at) { return at.frame >= least; });
        if (first - heard->points.begin() > 1) {
            heard->points.erase(heard->points.begin(), std::prev(first));
        }
    }
}

std::vector<std::string>
RecordModel::write_voltages(engine::Project& project, const engine::Recording& recording,
                            const std::vector<std::shared_ptr<Heard>>& voltages,
                            engine::Tick until, engine::Recording::Written& written) const
{
    std::vector<std::string> too_fast;
    for (const std::shared_ptr<Heard>& heard : voltages) {
        const Voltage& of = heard->of;
        if (of.as == Voltage::As::audio || heard->points.empty() || !project.has(of.output)) {
            continue;
        }
        engine::RecordedVoltage voltage{.into = of.lane, .points = heard->points};
        std::optional<engine::ModulatorId> made;
        if (of.as == Voltage::As::clip) {
            if (!project.can_add_clip_modulation(of.track)) {
                continue;
            }
            made = project.add_clip_modulation(of.track);
            project.set_output_range(*made, range_like(project, of.output));
            voltage.into = engine::RecordedVoltage::IntoClips{.source = *made};
        }
        if (!recording.write_voltage(project, around(), voltage, until, written)) {
            too_fast.push_back(of.name);
            if (made) {
                project.remove_modulator(*made);
            }
            continue;
        }
        if (made) {
            take_cables(project, of.output, *made);
        }
    }
    return too_fast;
}

std::optional<RecordModel::Result> RecordModel::take_result()
{
    return std::exchange(result_, std::nullopt);
}

} // namespace evenflow::app
