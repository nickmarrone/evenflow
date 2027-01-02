// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Records what the tracks do and what comes in (REC, TRK-37 to TRK-39), and remembers what comes
// in while nothing is recorded (REC-38). Engine::recorder() gives it.
//
// The audio thread says what happens, through a queue, in RecordedEvents; Recording
// (recording.hpp) makes clips of them on the UI thread. Sounds go into files and memories of
// their own, whose numbers those events carry.
//
// All that is public is the UI thread's.

#include <evenflow/engine/controller_curve.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/recording.hpp>
#include <evenflow/engine/slot_recording.hpp>
#include <evenflow/engine/sound_memory.hpp>
#include <evenflow/engine/sound_recorder.hpp>
#include <evenflow/engine/spsc_queue.hpp>
#include <evenflow/engine/tempo_map.hpp>
#include <evenflow/engine/voltage_tape.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

class Engine;
class RenderGraph;
class SoundTakes;
class TransportBlock;
struct HeldControl;
struct LiveMidiEvent;
struct LoopRange;
struct SoundTake;
struct TakenIn;

class Recorder {
public:
    ~Recorder();
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;
    Recorder(Recorder&&) = delete;
    Recorder& operator=(Recorder&&) = delete;

    // ---- Arming (TRK-37)
    // A state of the engine, not of the Project: it is not saved and no undo step
    // (TRK-38). Heard from the next block on.

    // Whether the track of the Project last handed over by update() can be armed: a MIDI
    // Track, or an Audio Track with an input that is there (TRK-32).
    [[nodiscard]] bool can_arm(TrackId track) const;
    // Arms the track, or disarms it, and leaves the others as they are. Throws
    // std::invalid_argument to arm one that cannot be.
    void arm(TrackId track, bool armed);
    void disarm_all();
    // A track stays armed while its hardware input is missing, though it cannot be recorded:
    // can_arm() is then false. One that goes, or has no input any more, is disarmed.
    [[nodiscard]] const std::vector<TrackId>& armed_tracks() const noexcept { return armed_; }
    [[nodiscard]] bool is_armed(TrackId track) const noexcept;

    // ---- Voltages (REC-40)
    // Has it told from now on what the output or the Destination does, until stop_voltage(). It
    // is armed by that, as a track is (REC-41).
    [[nodiscard]] std::shared_ptr<VoltageTape> tape_voltage(const TapedSignal& signal);
    void stop_voltage(const std::shared_ptr<VoltageTape>& tape);

    // ---- Recording onto the Timeline
    // Records what the tracks do in the Grid (REC-1), from now on or from when the transport
    // plays, until this is called with false or the transport stops; then the last of what
    // take_event() gives is that it ends. While it is on, the loop range does nothing
    // (REC-8).
    void set_on(bool on) noexcept;
    // Whether what is played on armed MIDI Tracks is added to their clips on the Timeline, which
    // then sound on while they are recorded (REC-25). Not before the next recording.
    void set_adds_notes(bool adds) noexcept { adds_notes_.store(adds, std::memory_order_relaxed); }
    // How many bars are counted in when the transport starts from standing while recording waits
    // and a track is armed (REC-19): 0 for none.
    void set_count_in(int bars) noexcept { count_in_.store(bars, std::memory_order_relaxed); }
    // Whether only what lies inside the loop range is recorded, whether that is on or not
    // (REC-21). Recording waits before it and after it, and goes on where the transport comes
    // back into it.
    void set_punches(bool on) noexcept { punches_.store(on, std::memory_order_relaxed); }

    struct State {
        bool on = false;  // it records, or waits for the transport
        bool now = false; // it records at this moment
        Tick until = 0;   // up to where it is recorded
        // It has ended by itself because take_event() did not keep up (REC-9): it is good up to
        // `until`. Until the next begins.
        bool overran = false;
        bool adds_notes = false;
        // Up to which frame of the device take_event() has all there is.
        std::uint64_t told_until = 0;
    };
    [[nodiscard]] State state() const noexcept;
    [[nodiscard]] std::optional<RecordedEvent> take_event() noexcept { return told_->try_pop(); }
    // Ends the recording if the audio device has gone (REC-33): no block does then. True if
    // it did. Call it regularly while it records.
    bool end_without_device() noexcept;

    // ---- What comes in
    // What the track takes in, as the graph compiled last has it. How many channels that
    // needs: 0 if it takes in nothing.
    [[nodiscard]] std::uint32_t taken_channels(TrackId track) const noexcept;
    // The channels of the hardware input it takes, if it takes one and the device has it.
    [[nodiscard]] std::vector<std::uint32_t> taken_hardware(TrackId track) const;

    struct BegunSound {
        std::uint32_t take = 0; // its number in what take_event() gives
        // How many frames after what it was played to is rendered a sound comes in.
        std::uint64_t late = 0;
    };
    // Has what the Audio Track takes in recorded into `sound` too (REC-10, TRK-39), a sound that
    // was just begun with `recorder`: from now on, or from when the recording begins, up to
    // stop_sound() or the recording's end, and for as long after that as what was played by
    // then is on its way in (REC-17). `round_trip` is how long, in frames, a sound takes from
    // the outputs to the track's hardware input (LAT-6). The engine ends the sound. Nothing if
    // the track takes nothing in, or too many are recorded: then the caller ends it.
    [[nodiscard]] std::optional<BegunSound> record_sound(TrackId track,
                                                         std::shared_ptr<SoundRecorder> recorder,
                                                         std::shared_ptr<RecordedSound> sound,
                                                         std::uint64_t round_trip);
    // As record_sound(), but takes what the tape is of, as a sound with one channel (REC-42):
    // CvLevelDevice::sound_volts at full scale.
    std::optional<BegunSound> record_voltage(TrackId track, const std::shared_ptr<VoltageTape>& tape,
                                             std::shared_ptr<SoundRecorder> recorder,
                                             std::shared_ptr<RecordedSound> sound);
    // Has it remembered from now on, whatever is recorded, until stop_sound() or the device
    // goes (REC-38). Nothing if the track takes nothing in, or too many are recorded.
    [[nodiscard]] std::optional<BegunSound> remember_sound(TrackId track,
                                                           std::shared_ptr<SoundMemory> memory,
                                                           std::uint64_t round_trip);
    void stop_sound(std::uint32_t take) noexcept;
    // Whether a track that takes Main is recorded, or about to be (TRK-33). Note previews and
    // what is listened to of a Device's sidechain rest meanwhile.
    [[nodiscard]] bool records_main() const noexcept;
    // Whether a sound is recorded, or about to be, on the track, or its notes are.
    [[nodiscard]] bool records_sound(TrackId track) const noexcept;
    // How many frames after what it was played to was rendered a note comes in from a MIDI
    // input, with a device whose outputs are so late: it comes one buffer after it arrived
    // (SYNC-6).
    [[nodiscard]] std::uint64_t notes_late(std::uint64_t output_latency) const noexcept;
    // The same for a track whose recordings are placed as heard (REC-13), and what is played on
    // it is: how many frames after what it was heard with was rendered it comes in, for sound
    // and for notes. Nothing for any other track.
    [[nodiscard]] std::optional<std::uint64_t> heard_late(TrackId track) const;

    // ---- Recording into empty Slots (GRID-72)
    struct IntoSlot {
        TrackId track{};
        ClipId clip{};   // Project::reserve_clip_id()
        Tick length = 0; // or 0, until end_slots()
        std::shared_ptr<SoundRecorder> recorder{}; // not of a MIDI Track
        std::shared_ptr<RecordedSound> sound{};
        std::uint64_t round_trip = 0;
    };
    // Records what armed tracks take in into empty Slots, all from the same boundary of the
    // global launch quantization on (GRID-75), and starts the transport if it stands.
    // The sounds are as record_sound() has them. The caller looks at what becomes of each.
    // Nothing, and nothing happens, if a track takes nothing in, too many are recorded, or the
    // transport cannot start.
    [[nodiscard]] std::vector<std::shared_ptr<SlotRecording>>
    record_into_slots(std::span<const IntoSlot> slots);
    // Those that began together end on their next boundary.
    bool end_slots(std::uint32_t group) noexcept;
    // It ends where it is, or does not begin.
    void stop_slot(SlotRecording& recording) noexcept;
    // What was played up to now, for one of notes.
    void set_slot_notes(SlotRecording& recording, std::vector<MidiNote> notes,
                        std::vector<ControllerCurve> controllers = {});
    // The clip has been in the Project for a while, or there will be none.
    void forget_slot(const std::shared_ptr<SlotRecording>& recording);

    // What came in for so long before the range is recorded too, and lies before the clip.
    static constexpr int seconds_ahead = 10;

private:
    friend class Controllers;
    friend class Engine;
    explicit Recorder(Engine& engine);

    // ---- What the engine calls, on the UI thread
    void prepare(std::size_t block_frames);
    // The Project has another graph: tracks that cannot be armed any more are not.
    void follow_project(const Project& project, RenderGraph& graph);
    [[nodiscard]] std::span<const std::shared_ptr<SlotRecording>> slots() const noexcept
    {
        return slots_;
    }
    [[nodiscard]] SoundTakes& sounds() const noexcept EVENFLOW_REALTIME { return *sounds_; }
    // Before the first block after a release().
    void reopen() noexcept { closed_.store(false, std::memory_order_release); }

    // ---- And on the audio thread
    // What of a block it needs, that the engine knows. Frames are the device's since the engine
    // was made; a part is what of a block is rendered at one tempo.
    struct Now {
        std::uint64_t block_frame = 0;
        std::uint32_t part = 0; // where in the block it begins
        bool lost_some = false; // before this block (REC-32)
        std::uint32_t lost = 0; // about how many frames
        [[nodiscard]] std::uint64_t frame() const noexcept { return block_frame + part; }
    };
    [[nodiscard]] bool is_on() const noexcept EVENFLOW_REALTIME
    {
        return requested_.load(std::memory_order_acquire) != 0;
    }
    // Whether the loop range counts, now that a block begins: not while it records, unless a
    // track was armed when that began (REC-22).
    [[nodiscard]] bool goes_round(bool any_armed) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] int count_in(bool any_armed, bool slot_waits) const noexcept EVENFLOW_REALTIME;
    // The range that alone is recorded, or null.
    [[nodiscard]] const LoopRange* punch_range(const RenderGraph* graph) const noexcept
        EVENFLOW_REALTIME;
    void went_round(Tick from) noexcept EVENFLOW_REALTIME { went_round_ = from; }
    // What the tracks do in the part begun, and where the song is.
    void follow(RenderGraph& graph, const TransportBlock& block, const Now& now) noexcept
        EVENFLOW_REALTIME;
    // Whether what is on the Timeline makes room for what is recorded there (REC-15).
    [[nodiscard]] bool replaces() const noexcept EVENFLOW_REALTIME
    {
        return records_from_.has_value() && !outside_
               && !adds_notes_.load(std::memory_order_relaxed);
    }
    void tell_hand(const HeldControl& control, bool holds, const TransportBlock& block) noexcept
        EVENFLOW_REALTIME;
    // What the MIDI Tracks take that are armed or heard, once their notes are played.
    void tell_places(RenderGraph& graph, const TransportBlock& block, const Now& now) noexcept
        EVENFLOW_REALTIME;
    // The notes that came in, among them those that CV makes; `played` are those of the ports.
    void tell_notes(RenderGraph& graph, std::span<const LiveMidiEvent> played,
                    const Now& now) noexcept EVENFLOW_REALTIME;
    // Ends the recording and every sound, for want of a device.
    void end_all() noexcept EVENFLOW_REALTIME;
    // The same, but once after a release(): false if that was done.
    bool close() noexcept EVENFLOW_REALTIME;

    // ---- Its own, on the audio thread
    // The last speed, as ticks a frame, and whether it was the same in the part before.
    struct ToldSpeed {
        double speed = 0.0;
        bool steady = false;
    };
    // Tells the recording, if there is one; without room it ends.
    void tell(const RecordedEvent& event) noexcept EVENFLOW_REALTIME
    {
        told_all_ = told_all_ && told_->try_push(event);
    }
    // Where the song is, while a track is armed (RecordedEvent::kept).
    void tell_song(RenderGraph& graph, const TransportBlock& block, const Now& now) noexcept
        EVENFLOW_REALTIME;
    void record(RenderGraph& graph, const TransportBlock& block, const Now& now) noexcept
        EVENFLOW_REALTIME;
    void record_sounds(RenderGraph& graph, const TransportBlock& block, const Now& now,
                       bool anew) noexcept EVENFLOW_REALTIME;
    // Before it is recorded: whether what comes in goes into the files already.
    void come_nearer(RenderGraph& graph, const Now& now, bool nears) noexcept EVENFLOW_REALTIME;
    // Whether the song goes on at another speed from here on, as far as that is to be told.
    [[nodiscard]] static bool goes_otherwise(ToldSpeed& told, const TransportBlock& block,
                                             bool anew) noexcept EVENFLOW_REALTIME;
    // On which frames it is on its beats, and `here`.
    void tell_beats(const TransportBlock& block, const Now& now, bool here) noexcept
        EVENFLOW_REALTIME;
    // They take in what was played up to that frame, and are over.
    void leave_sounds(std::uint64_t frame) noexcept EVENFLOW_REALTIME;

    // None if the track takes nothing in. UI thread.
    [[nodiscard]] std::unique_ptr<SoundTake> make_take(TrackId track,
                                                       std::shared_ptr<SoundRecorder> recorder,
                                                       std::shared_ptr<RecordedSound> sound,
                                                       std::uint64_t round_trip);
    [[nodiscard]] TakenIn taken_in(TrackId track) const noexcept;

    Engine& engine_; // for the Project, the graphs and how late things are
    std::vector<TrackId> armed_;
    std::vector<std::shared_ptr<VoltageTape>> tapes_;
    static constexpr std::size_t told_capacity = 4096;
    using Told = SpscQueue<RecordedEvent, told_capacity>;
    // Apart, since an Engine with it inside is too large for the stack on Windows.
    std::unique_ptr<Told> told_ = std::make_unique<Told>();
    std::unique_ptr<SoundTakes> sounds_; // that are recorded
    std::uint32_t sounds_begun_ = 0;     // UI thread
    // UI thread: into Slots, until they are forgotten.
    std::vector<std::shared_ptr<SlotRecording>> slots_;
    std::uint32_t slot_groups_ = 0;

    std::atomic<int> count_in_{0};
    std::atomic<bool> punches_{false};
    std::atomic<bool> adds_notes_{false};
    // Which recording is wanted, or 0 for none.
    std::atomic<std::uint32_t> requested_{0};
    std::uint32_t recordings_ = 0; // UI thread: how many there were
    std::atomic<bool> overran_{false};
    std::atomic<Tick> until_{0};
    std::atomic<bool> now_{false};
    std::atomic<bool> closed_{false}; // since the last release()

    // Audio thread only: the tick after the last one recorded, while it records.
    std::optional<Tick> records_from_{};
    std::uint32_t records_for_ = 0; // which recording that is
    bool told_all_ = true;          // the queue had room so far
    bool outside_ = false;          // the range, after it was recorded there
    bool rounds_ = false;           // the loop range counts for this recording (REC-22)
    std::optional<Tick> went_round_; // from there, just before this part of the block
    // The tick after the last one played on the way to the range, and from which frame on what
    // comes in counts already, also in a count-in.
    std::optional<Tick> nears_from_{};
    std::optional<std::uint64_t> ahead_from_{};
    std::uint64_t records_from_frame_ = 0; // on which that tick is
    // What the places of the song lie by (RecordedEvent::Kind::passes), of what is recorded and
    // of the song that is told while a track is armed: up to where that was, and on which frame.
    ToldSpeed recorded_speed_{};
    ToldSpeed song_speed_{};
    std::optional<Tick> song_from_{};
    std::uint64_t song_from_frame_ = 0;
    // What it was last told.
    std::optional<Tempo> recorded_tempo_{};
    std::optional<TimeSignature> recorded_signature_{};
};

} // namespace evenflow::engine
