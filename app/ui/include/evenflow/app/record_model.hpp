// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_editor.hpp>
#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/recorder_disk.hpp>
#include <evenflow/engine/recording.hpp>
#include <evenflow/engine/recording_list.hpp>
#include <evenflow/engine/sound_peaks.hpp>
#include <evenflow/engine/sound_recorder.hpp>
#include <evenflow/engine/stretch.hpp>

#include <cstdint>
#include <map>
#include <cstddef>
#include <chrono>
#include <bitset>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

// Record (REC-1, REC-10, UI-130): takes down what is played in the Grid and what the armed
// tracks take in, and writes it into the Timeline as one undo step when it ends (REC-6,
// REC-35).
//
// UI thread only. The editor and the engine must outlive it.
class RecordModel {
public:
    enum class State : std::uint8_t {
        off,
        waits,   // for the transport to run, or to come into the range that is recorded
        records,
    };
    using Surroundings = std::function<engine::DestinationSurroundings()>;

    RecordModel(ProjectEditor& editor, engine::Engine& engine);
    // What is recorded still is given up: finish() keeps it.
    ~RecordModel();
    RecordModel(const RecordModel&) = delete;
    RecordModel& operator=(const RecordModel&) = delete;
    RecordModel(RecordModel&&) = delete;
    RecordModel& operator=(RecordModel&&) = delete;

    // What the values of the controls depend on.
    void set_surroundings(Surroundings around) { around_ = std::move(around); }

    // How many frames a sound takes from the outputs to the input channels of the device
    // (LAT-6); 0 without one.
    using RoundTripSource = std::function<std::uint64_t(const std::vector<std::uint32_t>&)>;
    void set_round_trip(RoundTripSource source) { round_trip_ = std::move(source); }
    // How many frames after it was rendered a sound leaves the device, for the notes that are
    // played to it; 0 without one.
    using OutputLatencySource = std::function<std::uint64_t()>;
    void set_output_latency(OutputLatencySource source) { output_latency_ = std::move(source); }
    // The Project's settings of it, which are no undo step (PRJ-48): how many bars are counted
    // in (REC-19), whether only the loop range is recorded (REC-21), which Lock holds back, and
    // whether notes are added to the clips there are (REC-25), from the next recording on.
    [[nodiscard]] const engine::RecordSettings& settings() const;
    void set_count_in(int bars);
    void set_punches(bool on);
    void set_adds_notes(bool adds);
    // That of the clips it makes (AUD-31).
    void set_default_stretch_mode(engine::StretchMode mode) noexcept { stretch_mode_ = mode; }
    // Where the sounds are written, for a test, from the next recorder on.
    void set_disk(std::shared_ptr<engine::RecorderDisk> disk) noexcept { disk_ = std::move(disk); }

    // ---- For what is recorded into the Grid (SlotRecorder) --------------------------
    struct NewSound {
        std::filesystem::path stored{}; // relative to the Project's folder
        std::uint32_t sample_rate = 0;
        std::uint32_t channels = 0;
        std::vector<std::uint32_t> hardware{};
        std::shared_ptr<engine::SoundRecorder> recorder{}; // which writes what is left of it
        std::shared_ptr<engine::RecordedSound> sound{};
        std::uint64_t round_trip = 0;
    };
    // Begins a file for what the track takes in; none if that is nothing, or not now, or there
    // is no memory left, which take_result() then says.
    [[nodiscard]] std::optional<NewSound> begin_sound(engine::TrackId track);
    // A name in the media folder that no file has, as stored in the Project.
    [[nodiscard]] std::filesystem::path unused_file(const std::string& track) const;
    [[nodiscard]] std::uint64_t round_trip(const std::vector<std::uint32_t>& hardware) const
    {
        return round_trip_ && !hardware.empty() ? round_trip_(hardware) : 0;
    }
    // A sound that was recorded, of which `part` is a clip.
    struct RecordedClip {
        std::filesystem::path stored{};
        std::shared_ptr<const engine::AudioData> audio{};
        engine::RecordedPart part{};
        bool volts = false; // which are not stretched
    };
    // Puts them on the Timelines, and into take rows with what gives way to them (TAKE-1).
    void place(engine::Project& project, std::vector<RecordedClip> clips,
               engine::Recording::Written& written) const;
    // Nothing came of it: its file goes once it is finished.
    void drop_sound(std::shared_ptr<engine::RecordedSound> sound)
    {
        dropped_.push_back(std::move(sound));
    }
    // Why nothing can be recorded for want of room on the disk; empty if it can.
    [[nodiscard]] std::string no_room();
    [[nodiscard]] std::uint64_t notes_late() const
    {
        return engine_.recorder().notes_late(output_latency_ ? output_latency_() : 0);
    }
    // Hears what armed MIDI Tracks take, recorded or not, and where their clips are.
    void add_hearer(const void* whose, std::function<void(const engine::RecordedEvent&)> hearer)
    {
        hearers_.emplace_back(whose, std::move(hearer));
    }
    void remove_hearer(const void* whose)
    {
        std::erase_if(hearers_, [whose](const auto& each) { return each.first == whose; });
    }
    // Says of a clip that the engine plays whether it is still to come into the Project. Until
    // it is there, what is told from then on waits.
    void set_clips_to_come(std::function<bool(engine::ClipId)> to_come)
    {
        to_come_ = std::move(to_come);
    }

    // ---- Voltages (REC-40 to REC-42) --------------------------------------------------
    // An output that is armed, and what it is recorded into. Of this session, as the arming of
    // tracks is, and not in the Project.
    struct Voltage {
        enum class As : std::uint8_t { lane, clip, audio };
        engine::ModulationSource output{};
        As as = As::lane;
        engine::ModulationDestination lane{}; // one that it moves
        engine::TrackId track{}; // whose clips it goes into, or an Audio Track for it as a sound
        std::string name{};      // for what is said of it
    };
    [[nodiscard]] std::vector<Voltage> armed_voltages() const;
    [[nodiscard]] const Voltage* armed_voltage(const engine::ModulationSource& output) const;
    // In place of what the output was armed for. Says why not.
    [[nodiscard]] std::string arm_voltage(Voltage voltage);
    void disarm_voltage(const engine::ModulationSource& output);

    [[nodiscard]] State state() const noexcept;
    // Switches it on, or off, which ends the recording. Under Lock it is not switched on.
    void toggle();

    // Whether the track's sound or notes are recorded now, and how many tracks' are.
    [[nodiscard]] bool records(engine::TrackId track) const;
    [[nodiscard]] std::size_t recorded_tracks() const;

    // What comes in on a MIDI Track that is armed or heard.
    struct NotesIn {
        double level = 0.0; // 0 to 1: how hard the last was pressed, while a key is held
        bool any = false;   // that came in during the last seconds
    };
    [[nodiscard]] NotesIn notes_in(engine::TrackId track) const;

    // What is recorded on a track, as it grows (UI-144), and until it is in the Project.
    struct Growing {
        engine::TrackId track{};
        engine::Tick from = 0;
        engine::Tick until = 0;
        engine::Tick before = 0; // so long before `from` the sound begins
        bool midi = false;
        bool adds = false; // to what there is, which stays (REC-25)
        std::vector<engine::MidiNote> notes{}; // from `from` on
        std::shared_ptr<const engine::SoundPeaks> sound{};
        std::optional<engine::AnchorMap> map{}; // from there on, into the frames of the sound
        std::vector<engine::Tick> gaps{};       // in the song
        // The lowest and highest sample in each of `columns` spans of `ticks`, from the place
        // `from_tick` of the song on.
        [[nodiscard]] std::vector<engine::Peak> peaks(double from_tick, double ticks,
                                                      std::size_t columns) const;
    };
    [[nodiscard]] std::vector<Growing> growing() const;

    // How long the disk has room for what the armed tracks take in (REC-31), once that is less
    // than an hour; and what is wrong with it, in words (REC-30).
    [[nodiscard]] std::optional<double> seconds_left() const noexcept { return seconds_left_; }
    [[nodiscard]] std::optional<std::string> disk_trouble() const;

    // Call regularly, often enough that the engine's queue does not fill up (REC-9).
    void poll();
    // Ends it at once and writes what there is, for when the Project is about to go. Waits for
    // what is on its way still, some seconds at most.
    void finish();

    // The Project with what is recorded up to now, for the recovery copy; none if there is
    // nothing.
    [[nodiscard]] std::optional<engine::Project> project_so_far() const;

    // Whether there is something of a recording that is not in the Project yet.
    [[nodiscard]] bool busy() const noexcept
    {
        return (recording_ && recording_->begun()) || !closing_.empty();
    }
    // How many have been written into the Project.
    [[nodiscard]] std::uint64_t written() const noexcept { return written_; }
    // How many frames of the sound that is furthest behind have yet to reach the disk.
    [[nodiscard]] std::uint64_t behind_disk() const noexcept;
    // The files of what is recorded, and of what was since forget_files(), with their places.
    [[nodiscard]] std::vector<engine::ListedRecording> files() const;
    void forget_files() { written_files_.clear(); }

    // What there is to say about the last recording once it has ended, and whether it has put
    // something on the Timeline. Once.
    struct Result {
        std::string message;
        bool written = false;
        bool by_itself = false; // it was not the user who ended it (REC-37)
    };
    [[nodiscard]] std::optional<Result> take_result();

private:
    // The sound of one track, while it is recorded and until it is in the Project.
    struct Heard;
    struct Take {
        std::shared_ptr<Heard> voltage{}; // that it is of, and not of what the track takes in
        engine::TrackId track{};
        std::uint32_t number = 0; // the engine's
        std::uint64_t late = 0;
        std::uint32_t sample_rate = 0;
        std::filesystem::path stored{}; // relative to the Project's folder
        std::shared_ptr<engine::SoundRecorder> recorder{}; // which writes what is left of it
        std::shared_ptr<engine::RecordedSound> sound{};
        std::shared_ptr<engine::SoundPeaks> peaks = std::make_shared<engine::SoundPeaks>();
        // What it takes in: with another input it is over (REC-36).
        std::vector<std::uint32_t> hardware{};
        std::uint32_t channels = 0;
        bool over = false;
        bool ended = false; // and all that the engine told of it has been taken
        std::future<std::shared_ptr<const engine::AudioData>> reading{};
        std::shared_ptr<const engine::AudioData> audio{};
    };
    // A recording that has ended, while the rest of its sounds comes in, is written and read.
    // An armed voltage, with what was told of it: also while what has ended is written.
    struct Heard {
        Voltage of;
        std::shared_ptr<engine::VoltageTape> tape{};
        std::vector<engine::TapedPoint> points{};
        bool over = false; // not armed any more: nothing else comes
        bool failed = false; // as a sound
    };
    struct Closing {
        engine::Recording recording;
        std::vector<Take> takes;
        engine::Tick until = 0;
        std::vector<std::shared_ptr<Heard>> voltages{};
        bool notes = false; // may still come in
        bool adds = false;  // them to the clips there are
        std::string why; // unless the user ended it
    };

    void drain();
    void drain_voltages();
    void follow_voltages();
    void stop(Heard& heard);
    // Puts those into the Project that are not sounds. Names what moved too fast for points.
    std::vector<std::string> write_voltages(engine::Project& project,
                                            const engine::Recording& recording,
                                            const std::vector<std::shared_ptr<Heard>>& voltages,
                                            engine::Tick until,
                                            engine::Recording::Written& written) const;
    [[nodiscard]] bool waits_for_clip(const engine::RecordedEvent& event) const;
    // Begins the sounds of the tracks that are armed, and ends those of the ones that are not
    // any more, or take something else in.
    void follow_armed();
    void begin_take(engine::TrackId track);
    void begin_take(const std::shared_ptr<Heard>& heard);
    [[nodiscard]] std::optional<NewSound> begin_file(engine::TrackId track, NewSound made);
    void drop_takes();
    // The files of sounds that began before what was to be recorded, which then was not.
    void remove_dropped();
    void change(const engine::RecordSettings& settings);
    void use(const engine::RecordSettings& settings) noexcept;
    void hear(const engine::RecordedEvent& event);
    // While notes are added and the loop range goes round, the engine plays them already.
    [[nodiscard]] bool adds_heard_notes() const;
    void add_notes(engine::Project& heard) const;
    void hear_added_notes();
    void take_peaks();
    void look_at_disk();
    // That of all armed tracks; none if they have no sound.
    [[nodiscard]] std::optional<double> room_for_armed() const;
    void close(std::string why);
    // Writes those into the Project whose sounds are there. If not `patient`, all, with what
    // the files have.
    void write_closed(bool patient);
    void write(Closing& closing);
    // The clips of what was recorded, for as far as the files go.
    void write_takes(engine::Project& project, const engine::Recording& recording,
                     const std::vector<Take>& takes, engine::Tick until,
                     engine::Recording::Written& written) const;
    // Adds the files of those to `files`.
    void list(const engine::Recording& recording, const std::vector<Take>& takes,
              engine::Tick until, std::vector<engine::ListedRecording>& files) const;
    [[nodiscard]] engine::DestinationSurroundings around() const
    {
        return around_ ? around_() : engine::DestinationSurroundings{};
    }

    ProjectEditor& editor_;
    engine::Engine& engine_;
    Surroundings around_;
    RoundTripSource round_trip_;
    OutputLatencySource output_latency_;
    // What armed MIDI Tracks took lately: a key may be held since before a recording.
    std::deque<engine::RecordedEvent> lately_;
    engine::StretchMode stretch_mode_ = engine::StretchMode::high_quality;
    // The recorder's too: the engine may keep that for longer than this is there.
    std::shared_ptr<engine::RecorderDisk> disk_ = std::make_shared<engine::FileSystemDisk>();
    std::shared_ptr<engine::SoundRecorder> recorder_;
    std::uint32_t recorder_rate_ = 0;
    std::optional<double> seconds_left_;
    std::chrono::steady_clock::time_point looked_at_disk_{};
    struct Keys {
        std::bitset<128> held{};
        double level = 0.0;
        std::chrono::steady_clock::time_point last{};
    };
    std::map<engine::TrackId, Keys> keys_; // of the MIDI Tracks
    std::optional<engine::Recording> recording_;
    std::size_t heard_keys_ = 0; // of its notes, how many the engine was told of
    std::vector<Take> takes_; // of that one
    std::vector<std::shared_ptr<Heard>> voltages_;
    std::vector<std::shared_ptr<engine::RecordedSound>> dropped_; // whose files are to go
    std::set<engine::TrackId> not_again_; // tracks whose sound has ended, until they are disarmed
    std::deque<Closing> closing_; // in the order they were recorded
    // It is switched off, and the engine is to say up to where it goes: the polls since then.
    std::optional<int> ending_;
    std::vector<engine::ListedRecording> written_files_;
    std::uint64_t written_ = 0;
    std::optional<Result> result_;
    std::vector<std::pair<const void*, std::function<void(const engine::RecordedEvent&)>>>
        hearers_;
    std::function<bool(engine::ClipId)> to_come_;
    std::deque<engine::RecordedEvent> held_; // from the first that waits for a clip on
    std::vector<std::weak_ptr<engine::RecordedSound>> begun_; // which have their files
};

} // namespace evenflow::app
