// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What every Destination's value is, frame by frame, over the block being rendered.
//
// The render graph holds one of these, compiled with it: every Modulation Source, every
// parameter that is a Destination, and the Amounts that connect them. From these it makes one
// patch of CV modules (ADR 0024), which a CvGraph runs. The mixer, the CV outputs and the
// plugins only read the values, each in its own units (a gain, a voltage).
//
//  - A Source is a module, or one for each voice of its track (VOX-1); one that the graph
//    makes, such as a voice's gate (CV-17), is handed over block by block.
//  - What starts a Modulator is a gate that is patched to it (TOOL-47). The notes of a track,
//    its launches and the transport are such gates: press() and let_go() make the first two,
//    and the transport's starts and stops are known here.
//  - A Destination that anything moves is a CvControl. A Modulator's settings (MOD-19) and an
//    Offset's strength (MOD-7) are Destinations too, whose controls go on into the patch. One
//    that nothing moves is no module: it has exactly its Base Value, and costs nothing while
//    that stands still.
//  - Each Source reaches a Destination as late as the audio is there (MOD-14); the control is
//    not late. Where the audio of one Destination is needed at several latenesses, it has a
//    reading for each (add_reading()).
//  - A follower measures sound that is made in the block, so what it moves waits for that: the
//    graph says where each value is used and where each follower hears its sound (set_use(),
//    set_tap()), and calls reach() as it gets there. What would come too late goes by the
//    block before (FOL-8). Late sound makes late modulation only where it has to, and
//    lateness_of() says so (FOL-7).

#include <evenflow/engine/clip_curves.hpp>
#include <evenflow/engine/cv_control.hpp>
#include <evenflow/engine/cv_curves.hpp>
#include <evenflow/engine/cv_envelope.hpp>
#include <evenflow/engine/cv_follower.hpp>
#include <evenflow/engine/cv_given.hpp>
#include <evenflow/engine/cv_graph.hpp>
#include <evenflow/engine/cv_note_events.hpp>
#include <evenflow/engine/cv_notes_to_cv.hpp>
#include <evenflow/engine/cv_notes.hpp>
#include <evenflow/engine/cv_trigger.hpp>
#include <evenflow/engine/cv_voices.hpp>
#include <evenflow/engine/destination_block.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/modulation_time.hpp>
#include <evenflow/engine/modulator.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/note_voices.hpp>
#include <evenflow/engine/published.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/scope_feed.hpp>
#include <evenflow/engine/voltage_tape.hpp>

#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace evenflow::engine {

// Where in the block a Destination's value is first needed, or where a follower
// hears its sound: in a pass of a user, which the graph numbers from 1 and puts in
// stages (DestinationValues::schedule()). User 0 is the block's start.
struct DestinationUse {
    std::size_t user = 0;
    std::size_t pass = 0;
};

// What works out the output of Sources that needs the value of a Destination in the same
// block (DestinationValues::add_source()).
class SourceFeed {
public:
    virtual ~SourceFeed() = default;
    // Hands it over with set_output(). Called for each Source it has, in each run, once
    // the Destinations they need have their values.
    virtual void feed() noexcept EVENFLOW_REALTIME = 0;

protected:
    SourceFeed() = default;
    SourceFeed(const SourceFeed&) = default;
    SourceFeed& operator=(const SourceFeed&) = default;
};

class DestinationValues {
public:
    // Which Destination, and which Source, in the order they were added.
    using Index = std::size_t;
    using SourceIndex = std::size_t;

    // UI thread, when compiling; these allocate. The Sources and the
    // Destinations first, then all the Amounts at once: one is left out if either
    // end of it is not here. The Offsets' strengths join the Destinations, as a
    // Modulator's settings do when it is added.
    SourceIndex add_modulator(const Modulator& modulator);
    // A Source whose output set_output() hands over.
    SourceIndex add_source(const ModulationSource& source);
    [[nodiscard]] bool has(const ModulationSource& source) const noexcept;
    // Of one that it has.
    [[nodiscard]] SourceIndex source_of(const ModulationSource& source) const noexcept;
    // What a SourceFeed has to know: the values of Destinations, and notes (add_notes()).
    using NotesIndex = std::size_t;
    struct Needs {
        std::vector<Index> values{};
        std::vector<NotesIndex> notes{};

        [[nodiscard]] bool empty() const noexcept { return values.empty() && notes.empty(); }
        void add(const Needs& more)
        {
            values.insert(values.end(), more.values.begin(), more.values.end());
            notes.insert(notes.end(), more.notes.begin(), more.notes.end());
        }
    };
    // One that every note has a value of (VOX-2). It needs set_voices().
    // With a feed, the notes come only in the run, as with add_source() below.
    SourceIndex add_note_value(const NoteValueSource& source);
    SourceIndex add_note_value(const NoteValueSource& source, const Needs& needs,
                               SourceFeed& feed);
    // Makes the Source per voice (VOX-1): a copy for each of `voices`, which must outlive
    // this. What has one value for all notes hears the voice they follow (VOX-4). Before
    // reserve_block(); not for a follower.
    void set_voices(SourceIndex source, const NoteVoices& voices);
    // One whose output depends on `needs`, added before: `feed`, which must
    // outlive this, hands it over when they are known. In a loop it goes by where they were
    // in the block before.
    SourceIndex add_source(const ModulationSource& source, const Needs& needs,
                           SourceFeed& feed);
    // The same of one that it has, all its outputs: it is told of what `feed` knows.
    void set_feed(SourceIndex source, const Needs& needs, SourceFeed& feed);
    // Notes that the patch makes: those of the CV at the three jacks of `input` (TOOL-51), or
    // those that a module sends, for the cable `reader`, which tells it from its others. Before
    // connect(). A SourceFeed that needs them hears of them with take_notes(), and gives them to
    // what follows the track's notes with hear_voices(), press() and let_go().
    NotesIndex add_notes(const NotesInput& input);
    NotesIndex add_notes(ModulatorId module, std::uint64_t reader);
    // How many frames late they are taken, as with set_lateness().
    void set_notes_lateness(NotesIndex index, std::size_t frames);
    // In feed(): calls `visit(frame, event)` for each start and end before the frame `end`, in
    // order, that no call has had yet. Frames count from the start of the device block.
    template <typename Visit>
    void take_notes(NotesIndex index, std::uint32_t end, const Visit& visit) noexcept
        EVENFLOW_REALTIME
    {
        Made& made = made_[index];
        if (made.log == nullptr) {
            return;
        }
        const std::int64_t block =
            graph_->now() - static_cast<std::int64_t>(first_ + made.delay);
        for (const CvNoteEvent& event : made.log->after(made.had)) {
            if (event.frame - block >= static_cast<std::int64_t>(end)) {
                break;
            }
            visit(static_cast<std::uint32_t>(std::max<std::int64_t>(event.frame - block, 0)),
                  event);
            ++made.had;
        }
    }
    // In feed(): the events of these voices in the frames being run are known now. Of those
    // that no feed hands over they are as run() is called.
    void hear_voices(const NoteVoices& voices) noexcept EVENFLOW_REALTIME;
    // A Macro (MAC-1), set to `value`: a Source that puts out what its own Destination,
    // the one returned, is at.
    Index add_macro(MacroId macro, double value);
    Index add(const ModulationDestination& destination, const DestinationRange& range);
    // Another reading of a Destination added before, with a lateness of its own.
    // `reading`, which is not 0, tells it from the others of that Destination: across
    // an edit it goes on from the one with the same number or, if there was none, from
    // the Destination itself.
    Index add_reading(Index destination, std::uint64_t reading);
    // How many frames after its musical time the audio gets to the Destination; 0
    // until set. Before connect().
    void set_lateness(Index destination, std::size_t frames);
    void connect(const std::vector<ModulationAmount>& amounts);
    // After it: the Lane sets the Base Value of its Destination, where no Range mapping does
    // (AUT-7). Each of the places that it is at, for set_lane_counts(): the Destination's and
    // those of its further readings; none if it is not here.
    std::vector<Index> add_lane(const AutomationLane& lane);
    // The same for the Clip Automation that the clips of a Track have for the Destination,
    // which goes before the Lane.
    std::vector<Index> add_clip_automation(const ModulationDestination& destination,
                                           const std::vector<CurveOfClip>& clips);

    // After connect(): a hand may take it over though nothing drives it, as while a performance
    // is recorded (REC-4). What it goes back to is the control's own value.
    void set_by_hand(const ModulationDestination& destination);

    // After connect(), for Sources made from audio (FOL-7). Where the Destination's
    // value is first needed; until set, at the block's start.
    void set_use(Index destination, DestinationUse use);
    // The follower that the Source is, if it is one.
    [[nodiscard]] const Follower* follower(SourceIndex source) const noexcept;
    // The users of the Destinations that the Source moves, through its Amounts and
    // what those move in turn: once each, in no order.
    [[nodiscard]] std::vector<std::size_t> users_reached(SourceIndex source) const;
    // Where a follower hears its sound, and how many frames after its musical time
    // that sound is.
    // How late what a Source makes is by itself: one that goes by notes that have waited is as
    // late as those (LAT-8).
    void set_source_lateness(SourceIndex source, std::size_t frames)
    {
        for (std::size_t n = source; n < sources_.size(); ++n) {
            if (n == source || sources_[n].first == source) {
                sources_[n].tap_lateness = frames;
            }
        }
    }
    void set_tap(SourceIndex source, DestinationUse where, std::size_t lateness);
    // Given the stage of each user: a pass p of a user in stage s is at point 3s + p, and what
    // a follower hears in it is there from the point after. With no stages all are in the
    // first, and so it is until this is called.
    void schedule(std::span<const std::size_t> stages);
    // For a user of the graph's own (UI thread, after schedule()): the points.
    [[nodiscard]] static constexpr std::size_t point_of(std::size_t stage,
                                                        std::size_t pass) noexcept
    {
        return 3 * stage + pass;
    }
    // How late the Amount is (FOL-7, FOL-8), if it is here.
    [[nodiscard]] std::optional<ModulationLateness> lateness_of(AmountId amount) const noexcept;
    // Last of all: puts the patch together, for blocks of up to `frames` frames.
    void reserve_block(std::size_t frames, double sample_rate = 48000.0);
    // Where all CV stops (TOOL-42), in volts either way. Before reserve_block().
    void set_limit(double volts) noexcept { limit_ = volts; }
    // The Hardware CV ins there are, for the modules that name them (CV-36). Before
    // reserve_block() too.
    void set_cv_inputs(std::span<const CvInput> inputs)
    {
        cv_inputs_.assign(inputs.begin(), inputs.end());
    }
    // The Project's, for its modules (SCL-8), which it need not outlive.
    void set_tuning(const Tuning* tuning) noexcept { tuning_ = tuning; }

    // The outputs and cables that the Scope shows, each with its trace (TOOL-62). Before
    // reserve_block().
    void watch(std::span<const std::optional<ScopeSignal>> signals);

    // What is recorded (REC-40), each with its place. Before reserve_block().
    void tape(std::span<const TapedSignal> signals);

    // Audio thread.

    // After reach_all(): the corners of what is recorded in that place, as CvGraph::corners() has
    // them, in volts or on the travel. None if it is not there, or is a Destination that nothing
    // moves.
    template <typename To>
    void taped(std::size_t place, To&& to) const noexcept EVENFLOW_REALTIME
    {
        if (const Taped& taped = taped_[place]; taped.node != none) {
            graph_->corners(taped.node, taped.output, frames_,
                            [&](std::size_t frame, double value) noexcept EVENFLOW_REALTIME {
                                to(frame, value * taped.scale);
                            });
        }
    }
    // How many frames that is behind the song.
    [[nodiscard]] std::size_t lateness_of_taped(std::size_t place) const noexcept
        EVENFLOW_REALTIME
    {
        return taped_[place].lateness;
    }
    // The same on each frame of the run.
    [[nodiscard]] bool read_taped(std::size_t place, std::span<double> values) const noexcept
        EVENFLOW_REALTIME;
    // After reach_all(): what is watched as that trace, in volts, on each frame of the run.
    // False if there is nothing of the kind.
    [[nodiscard]] bool read_watched(std::size_t trace, std::span<double> volts) const noexcept
        EVENFLOW_REALTIME;
    // The control's value, which is the Base Value without a Range mapping, from
    // the next run() on, in the Destination's units; also for its further readings.
    void set_base(Index destination, double value) noexcept EVENFLOW_REALTIME;
    // What the Source puts out in the frames of the next run(), one value each;
    // read by then. Without it, the Source stays where it last was.
    void set_output(SourceIndex source, const double* output) noexcept EVENFLOW_REALTIME;
    // For the next run() and from then on: whether the Lane there counts (AUT-9), or does so
    // from that frame of the run. It does until this says otherwise.
    void set_lane_counts(Index destination, bool counts,
                         std::optional<std::size_t> from = std::nullopt) noexcept
        EVENFLOW_REALTIME;
    // After add_modulator(): what the clips of its Track have for a Clip Modulation Source.
    void set_clip_curves(SourceIndex source, const std::vector<CurveOfClip>& clips);
    [[nodiscard]] bool of_clips(SourceIndex source) const noexcept
    {
        return sources_[source].modulator && sources_[source].modulator->of_clips();
    }
    // For the next run(), as for a Destination below. Without it, the Source stays where it is.
    void set_source_parts(SourceIndex source, std::span<const ClipPart> parts) noexcept
        EVENFLOW_REALTIME;
    // For the next run(): what the Track plays in it. Read by then. Without it, that stays where
    // it was.
    void set_clip_parts(Index destination, std::span<const ClipPart> parts) noexcept
        EVENFLOW_REALTIME;
    // For the next run(): what comes in at the channels of the audio device, null for one that is
    // not there. Read during the run, from frame `first` on.
    void hear_device(std::span<const float* const> channels, std::size_t first) noexcept
        EVENFLOW_REALTIME
    {
        device_channels_ = channels;
        device_first_ = first;
    }
    // Starts the next `frames` frames, and works out every value that is at point 0. A Base
    // Value that nothing else moves gets to where it is going in `ramp_frames` frames; what
    // moves in the patch, in 5 ms. The events of the voices count from `first` frames before
    // the first of them.
    void run(std::size_t frames, const ModulationTime& time, std::size_t ramp_frames,
             std::size_t first = 0) noexcept EVENFLOW_REALTIME;
    // Which of these voices an envelope of theirs still plays (VOX-7), after the run.
    [[nodiscard]] std::bitset<NoteVoices::count> sounding(const NoteVoices& voices) const noexcept
        EVENFLOW_REALTIME;
    // For the tests: what the Source puts out for a voice on a frame of the last run, from
    // -1 to +1 or from 0.
    [[nodiscard]] double voice_output(SourceIndex source, std::size_t voice,
                                      std::size_t frame) const noexcept EVENFLOW_REALTIME;
    // The sound a follower hears in the frames of the run, until it has measured it;
    // null for silence.
    void set_sound(SourceIndex source, const double* left, const double* right) noexcept
        EVENFLOW_REALTIME;
    // Works out the values up to the point; each once in a run.
    void reach(std::size_t point) noexcept EVENFLOW_REALTIME;
    void reach_all() noexcept EVENFLOW_REALTIME;
    // A note or a clip presses its gate, at `velocity` from 0 to 1, or lets it go, on a frame
    // of the next run(); the Retrigger control does so to a Modulator itself. An envelope
    // starts when pressed and is let go once nothing holds it; an LFO that runs freely starts
    // its cycle again (LFO-8).
    void press(SourceIndex source, std::size_t frame, double velocity = 1.0) noexcept
        EVENFLOW_REALTIME;
    void let_go(SourceIndex source, std::size_t frame) noexcept EVENFLOW_REALTIME;
    // At the first frame of the next run(), however many hold it.
    void let_go_all(SourceIndex source) noexcept EVENFLOW_REALTIME;
    // Notes for a Notes to CV module, on a frame of the next run(), and the end of all.
    void note_on(SourceIndex module, std::size_t frame, std::uint8_t pitch, std::uint8_t velocity,
                 double tune) noexcept EVENFLOW_REALTIME;
    void note_off(SourceIndex module, std::size_t frame, std::uint8_t pitch) noexcept
        EVENFLOW_REALTIME;
    void end_notes(SourceIndex module) noexcept EVENFLOW_REALTIME;
    // The same as press() and let_go() by hand, at the first frame of the next run(), if it is
    // here.
    void retrigger(ModulatorId modulator, bool held) noexcept EVENFLOW_REALTIME;
    // A hand takes the Destination over from what drives it, its Range mapping (MOD-24) or its
    // Lane (MOD-26), or moves it on: its Base Value goes to `setting`, in the Destination's own
    // units, from where it is, and they wait. Its further readings with it. Nothing if it is
    // not here, or has neither.
    // The same at a travel, so many frames into the next run (MAP-10).
    void take_over_at(Index destination, double travel, std::size_t after) noexcept
        EVENFLOW_REALTIME;
    // The travel of its Base Value now, where a hand is taking it included. None before the
    // first block, or if a hand cannot move it.
    [[nodiscard]] std::optional<double> stands_at(Index destination) const noexcept
        EVENFLOW_REALTIME;
    // Whether anything but a hand sets it now.
    [[nodiscard]] bool layered(Index destination) const noexcept EVENFLOW_REALTIME;
    // Where it is, for these three, which take what it gives; `none` if it is not here.
    [[nodiscard]] Index place_of(const ModulationDestination& destination) const noexcept
        EVENFLOW_REALTIME;
    // Its values; none if it is not here.
    [[nodiscard]] std::optional<DestinationRange>
    values_of(const ModulationDestination& destination) const noexcept;
    void take_over(const ModulationDestination& destination, double setting) noexcept
        EVENFLOW_REALTIME;
    // Gives it back: they have it again `glide_frames` frames later (MOD-25).
    void release(const ModulationDestination& destination, std::size_t glide_frames) noexcept
        EVENFLOW_REALTIME;
    // Whether the value will be the control's alone from the next run() on: no
    // Amount or Lane moves it, and none that an edit took away is still fading out. For
    // the block last run, see DestinationBlock::modulated.
    [[nodiscard]] bool unmodulated(Index destination) const noexcept EVENFLOW_REALTIME;
    // The value over the frames last run; good until the next run().
    [[nodiscard]] DestinationBlock at(Index destination) const noexcept EVENFLOW_REALTIME;
    // Whether only a hand moves it and none does, so that it costs next to nothing.
    [[nodiscard]] bool rests(Index destination) const noexcept EVENFLOW_REALTIME
    {
        return controls_[destination].rests;
    }
    // The value at the last frame run.
    [[nodiscard]] double last(Index destination) const noexcept EVENFLOW_REALTIME;
    // Whether voices can differ there: a per-voice Source moves it, or the strength of an
    // Amount that does (VOX-3).
    [[nodiscard]] bool hears_voices(Index destination) const noexcept EVENFLOW_REALTIME
    {
        return destinations_[destination].hears_voices;
    }
    // The value for a voice of a track (NoteVoices::track()) at a frame of the last run:
    // the Base Value, the ordinary Offsets and the voice's own (VOX-6). What is not of that
    // track counts as it does in the one value for all.
    [[nodiscard]] double voice_at(Index destination, std::uint64_t track, std::size_t voice,
                                  std::size_t frame) const noexcept EVENFLOW_REALTIME;
    // The same without what the track's voices have of their own.
    [[nodiscard]] double without_voices(Index destination, std::uint64_t track,
                                        std::size_t frame) const noexcept EVENFLOW_REALTIME
    {
        return voice_at(destination, track, NoteVoices::count, frame);
    }
    // For modulated(): the value that a voice has there, in place of the one for all.
    void show(Index destination, double value) noexcept EVENFLOW_REALTIME
    {
        destinations_[destination].shown.publish(value);
    }
    // Goes on from where `previous`, which an edit replaces, is: the Sources
    // from their place in their cycles, and each Destination that was there
    // from its value.
    void take_over_from(const DestinationValues& previous) noexcept EVENFLOW_REALTIME;

    // Any thread: the value at the last frame run, for what shows it (MOD-6), or
    // nothing if no modulation moves it.
    [[nodiscard]] std::optional<double>
    modulated(const ModulationDestination& destination) const noexcept;
    // The same in the Destination's own units, as the document has them: a value
    // along a volume's curve in decibels rather than as a gain.
    [[nodiscard]] std::optional<double>
    modulated_setting(const ModulationDestination& destination) const noexcept;
    // Any thread: the Base Value there, before the Offsets, in the Destination's own units,
    // as its Range mapping, the hand that has taken it over or its Lane sets it; nothing
    // where its control does.
    [[nodiscard]] std::optional<double>
    base_setting(const ModulationDestination& destination) const noexcept;
    // Any thread: both of them, for each Destination there is.
    [[nodiscard]] std::vector<DestinationReading> readings() const;
    // Any thread: the Modulator's output at the last frame run, -1 to +1, for
    // what shows it (UI-34); nothing if it is not here or has not run.
    // Of one that is per voice, that of the voice heard in what has one value.
    [[nodiscard]] std::optional<double> output_of(ModulatorId modulator) const noexcept;
    // Any thread: the volts at any output of a module at the last frame run.
    [[nodiscard]] std::optional<double> volts_of(const ModuleOutput& output) const noexcept;
    // Any thread: the step that a row of a Gate Sequencer is at.
    [[nodiscard]] std::optional<std::size_t> step_of(ModulatorId module,
                                                     std::size_t row) const noexcept;
    // Any thread: the output for each voice in use, in the order of their places, put in
    // `outputs`; how many there are, 0 for one that is not per voice.
    std::size_t voice_outputs_of(ModulatorId modulator,
                                 std::span<double, NoteVoices::count> outputs) const noexcept;

private:
    static constexpr std::size_t none = std::numeric_limits<std::size_t>::max();

    struct Source {
        ModulationSource id{};
        // Its settings, if it is a Modulator, and where each is among the Destinations.
        std::optional<Modulator> modulator{};
        std::vector<Index> settings{};
        bool switched_on = true;
        const NoteVoices* notes = nullptr; // of one that is per voice
        std::vector<CurveOfClip> clips{};
        // A follower's: where it hears, and how late its sound is.
        std::optional<DestinationUse> tap{};
        std::size_t tap_lateness = 0;
        // What hands it over during the run, and what it needs for it.
        SourceFeed* feed = nullptr;
        Needs needs{};
        std::optional<Index> macro{}; // the Destination that it puts out

        [[nodiscard]] bool on() const noexcept { return switched_on; }

        // In the patch: its module, the first of its voices', and the one that puts out one
        // value for all; what its output counts from and to.
        std::size_t node = none;
        std::size_t heard = none;
        std::size_t output = 0;
        // The one of `heard`, which puts out only that where it is not its module itself.
        [[nodiscard]] std::size_t heard_output() const noexcept EVENFLOW_REALTIME
        {
            return heard == node ? output : 0;
        }
        // Of a module's further outputs: the Source that is its first, whose module it is.
        std::optional<SourceIndex> first{};
        std::vector<std::size_t> patched{}; // of a first: the outputs that go anywhere
        CvRange range{};
        // What presses it: a gate itself, or what stands before its module's gate.
        CvTrigger* starts = nullptr;
        std::size_t starts_node = none; // that of the module
        CvGiven* given = nullptr;
        CvFollowedVoice* followed = nullptr;
        CvLinks links{}; // of its module
        std::vector<const CvEnvelope*> envelopes{}; // of its voices
        // The stage from which a feed can hand it over.
        std::size_t stage = 0;
        const double* next_output = nullptr;
        const double* sound_left = nullptr;
        const double* sound_right = nullptr;
        // For output_of() and voice_outputs_of(): NaN until it has run, or while the voice is
        // not in use.
        Published<double> shown{std::numeric_limits<double>::quiet_NaN()};
        std::vector<Published<double>> voices_shown{};
    };

    // An Amount, for one reading of its Destination.
    // How volts get from a Source to a control: from an output, as they are or by a shape.
    struct Way {
        std::size_t node = none;
        std::size_t output = 0;
        double per_volt = 1.0;
        bool behind = false;
        std::size_t delay = 0;
        bool shaped = false;
    };
    struct Connection {
        ModulationAmount amount;
        SourceIndex source = 0;
        Index destination = 0;
        Index strength = none; // of an Offset
        ModulationLateness late{};
        bool behind = false;          // it goes by the block before
        bool strength_behind = false; // so does its strength
        Way way{};                    // for what has one value
    };

    // The controls of a Destination for the voices of a track: one for each, and one more
    // without what the voices have of their own.
    struct Voiced {
        const NoteVoices* notes = nullptr;
        std::size_t first = none;
        std::vector<CvControl*> controls{};
    };

    struct Destination {
        ModulationDestination id;
        DestinationRange range;
        std::uint64_t reading = 0; // which one of its control (add_reading()), or 0
        std::size_t lateness = 0;  // of the audio there, in frames
        DestinationUse use{};
        std::vector<std::size_t> connections{};
        bool mapped = false; // by a Range
        std::optional<AutomationLane> lane{};
        std::optional<std::vector<CurveOfClip>> clips{};
        bool by_hand = false; // set_by_hand()
        bool macro = false;
        bool hears_voices = false;
        // Heard after the note as well (VOX-6): each voice goes on with what is not its own.
        bool outlasts_notes = false;

        [[nodiscard]] bool driven() const noexcept EVENFLOW_REALTIME
        {
            return mapped || lane || clips || by_hand;
        }
        [[nodiscard]] bool active() const noexcept EVENFLOW_REALTIME
        {
            return driven() || macro || !connections.empty();
        }
        // Whether nothing but a hand ever moves it.
        [[nodiscard]] bool only_by_hand() const noexcept EVENFLOW_REALTIME
        {
            return by_hand && !mapped && !lane && !clips && !macro && connections.empty()
                   && voiced.empty();
        }

        // In the patch, if it is active.
        std::size_t node = none;
        CvControl* control = nullptr;
        std::size_t lane_node = none;
        std::size_t clips_node = none;
        CvLane* plays = nullptr;
        CvClipAutomation* plays_clips = nullptr;
        std::vector<Voiced> voiced{};
        bool was_driven = false; // in the block before
        bool held = false;       // by a hand, before it took over from another

        template <typename Visit>
        void each_control(const Visit& visit) const noexcept EVENFLOW_REALTIME
        {
            visit(*control);
            for (const Voiced& each : voiced) {
                for (CvControl* const own : each.controls) {
                    visit(*own);
                }
            }
        }

        // The Base Value as it is now, in the Destination's units, where nothing else counts.
        GainRamp base_ramp{};
        // What is left, on the travel, of all that an edit took away.
        GainRamp leaving{};
        double travel = 0.0; // at the last frame run
        double last = 0.0;   // the value there
        DestinationBlock block{};
        std::vector<double> values{};
        static constexpr std::size_t max_jumps = 8;
        std::array<std::size_t, max_jumps> jumps{};
        // For modulated() and base_setting(): NaN while nothing modulates or drives it.
        Published<double> shown{std::numeric_limits<double>::quiet_NaN()};
        Published<double> base_shown{std::numeric_limits<double>::quiet_NaN()};
    };

    // The control of each. A large Project has thousands that stand still in every block, so
    // what they need is kept together here, away from all else that a Destination has.
    struct Control {
        double base = 0.0; // where it stands
        // Where the control stood in the last run, if nothing else moves the value: until it is
        // turned there is nothing to do. Else NaN.
        double still_at = std::numeric_limits<double>::quiet_NaN();
        double sent = std::numeric_limits<double>::quiet_NaN(); // to the patch
        Index of = 0; // which has the control: itself, or the one it is a reading of
        // Only a hand moves it and none does, so its module sleeps until one does or the
        // control is turned.
        bool rests = false;
    };

    // The voices of a track that anything here hears, and their notes in the patch.
    struct Notes {
        const NoteVoices* voices = nullptr;
        std::size_t first = none;
        std::vector<CvVoiceNote*> notes{};
        // All modules there are for a voice.
        std::vector<std::vector<std::size_t>> nodes{};
        std::bitset<NoteVoices::count> awake{};
        bool fed = false; // their events come in the run (hear_voices())
    };

    // add_notes()
    struct Made {
        // Those of the CV at this input's jacks, or of the module for that cable.
        NotesInput input{};
        std::array<Index, CvNotes::inputs> jacks{};
        std::optional<ModulatorId> module{};
        std::uint64_t reader = 0;
        std::size_t lateness = 0;
        CvNoteLog* log = nullptr; // none while nothing is patched to the jacks
        std::size_t delay = 0;    // in frames, after they were made
        std::uint64_t had = 0;    // how many it has taken
    };

    struct Building; // the patch being put together

    [[nodiscard]] Index find_reading(const ModulationDestination& id,
                                     std::uint64_t reading) const noexcept;
    void connect_to(Index destination, const ModulationAmount& amount);
    // Makes each strength as late as what its Amount moves.
    void spread_lateness();
    // What a gate starts is as late as the gate.
    void spread_gate_lateness();
    // Whether it is the gate that starts a Modulator, or how hard.
    [[nodiscard]] bool is_gate(Index destination) const noexcept;
    void find_voices();
    // What each Source's feed needs: values, those at the jacks of the notes that CV makes among
    // them, and the modules that send it notes.
    struct FedBy {
        std::vector<Index> values{};
        std::vector<SourceIndex> modules{};
    };
    [[nodiscard]] std::vector<FedBy> all_fed_by() const;
    // Which Destinations need a Source whose output it makes itself, through whatever is in
    // between.
    [[nodiscard]] std::vector<bool> led_to_by(SourceIndex source) const;
    [[nodiscard]] bool inner(const Destination& destination) const noexcept;

    void build_source(Building& building, SourceIndex source);
    void build_modulator(Building& building, Source& source, std::size_t voice);
    void build_controls(Building& building, Index destination);
    // Patches what is mapped to an input in volts of the module at `node`, for a voice of
    // `of` or its one copy, into its input at `place` (TOOL-2).
    void patch_input(Building& building, const Destination& input, const Source& of,
                     std::size_t voice, std::size_t node, std::size_t place);
    // One of them. A `probe` other than 0 is a further cable that only the Scope hears.
    void patch_cable(Building& building, const Connection& connection, const Destination& input,
                     const Source& of, std::size_t voice, std::size_t node, std::size_t place,
                     std::uint64_t probe = 0);
    void build_watched(Building& building);
    void find_taped() noexcept;
    void show_only(CvPatch& patch) const;
    void patch_velocity(Building& building, const Source& of, std::size_t voice,
                        std::size_t node);
    [[nodiscard]] CvControl* build_control(Building& building, Index destination,
                                           const NoteVoices* notes, std::size_t voice);
    // The module that a strength or a setting comes from, for a voice.
    [[nodiscard]] double travel_of_base(Index destination) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::size_t control_node(const Destination& destination,
                                           const NoteVoices* notes, std::size_t voice) const;
    [[nodiscard]] Notes& notes_of(const NoteVoices* voices);

    // Audio thread. What was left of the run before is done first.
    void settle() noexcept EVENFLOW_REALTIME
    {
        if (running_ && !feeding_) {
            reach_all();
        }
    }
    void send_bases() noexcept EVENFLOW_REALTIME;
    void start_voices(Notes& notes) noexcept EVENFLOW_REALTIME;
    void reach_stage(std::size_t stage) noexcept EVENFLOW_REALTIME;
    // What all have taken makes room for more.
    void drop_taken_notes() noexcept EVENFLOW_REALTIME;
    void read(Destination& destination, double base) noexcept EVENFLOW_REALTIME;
    // With only its Base Value, and what still fades out.
    void read_own(Destination& destination, double base) noexcept EVENFLOW_REALTIME;
    void publish_sources() noexcept EVENFLOW_REALTIME;
    // `same`: it was there before, and is not another reading of it.
    void take_over(Destination& destination, double base, const Destination& old,
                   bool same) noexcept EVENFLOW_REALTIME;
    // How long what an edit lets go of takes, as other changes in the patch do.
    [[nodiscard]] double ramp_of_edit() const noexcept EVENFLOW_REALTIME
    {
        return 0.005 * sample_rate_;
    }
    [[nodiscard]] static double part_of(const Source& source, double volts) noexcept
        EVENFLOW_REALTIME;

    std::vector<Source> sources_;
    // Calls function(Destination&) for the one at `first` and its further readings.
    template <typename Function>
    void for_each_reading(Index first, Function function) noexcept EVENFLOW_REALTIME
    {
        for (Index n = first; n != none; n = next_reading_[n]) {
            function(destinations_[n]);
        }
    }
    void wake(Index first) noexcept EVENFLOW_REALTIME; // it and its further readings
    [[nodiscard]] bool may_rest(const Destination& destination) const noexcept EVENFLOW_REALTIME;

    // `value` in its own units.
    [[nodiscard]] static std::optional<double> setting(const Destination& destination,
                                                       double value) noexcept;

    std::vector<Destination> destinations_;
    // The first with each id, by a hash of that, and from each to the next with the same.
    std::unordered_map<std::uint64_t, Index> places_;
    std::vector<Index> next_reading_;
    std::vector<Control> controls_; // as many as destinations_
    std::vector<Connection> connections_;
    std::vector<std::size_t> stages_; // of the users
    std::vector<Notes> notes_;
    std::vector<Made> made_;
    double sample_rate_ = 48000.0;
    double limit_ = cv_default_limit;

    std::unique_ptr<CvGraph> graph_;
    struct Watched {
        std::optional<ScopeSignal> signal{};
        std::size_t node = none; // in the patch
        std::size_t output = 0;
        double scale = 1.0; // to volts
    };
    std::array<Watched, scope_traces> watched_{};
    struct Taped {
        TapedSignal signal{};
        std::size_t node = none;
        std::size_t output = 0;
        double scale = 1.0;
        std::size_t lateness = 0;
    };
    std::vector<Taped> taped_;
    std::size_t room_ = 0;            // the longest block it takes
    std::size_t stages_in_point_ = 1; // one more than there are feeds in a row at most
    // The active Destinations, and the feeds, by the stage they are there from.
    std::vector<std::pair<std::size_t, Index>> reads_;
    std::vector<std::pair<std::size_t, SourceIndex>> feeds_;
    std::vector<SourceIndex> from_outside_; // those given something at the start of a block
    std::vector<Index> idle_; // the Destinations that are not active
    std::vector<std::size_t> stops_; // the stages at which there is anything to do

    bool running_ = false;
    std::vector<CvInput> cv_inputs_;
    const Tuning* tuning_ = nullptr; // only while it is built
    std::span<const float* const> device_channels_;
    std::size_t device_first_ = 0;
    bool feeding_ = false; // in a SourceFeed's feed()
    std::size_t next_read_ = 0;
    std::size_t next_feed_ = 0;
    std::size_t next_stop_ = 0;
    std::size_t frames_ = 0;
    std::size_t ramp_frames_ = 0;
    std::size_t first_ = 0; // of the frames of the run, in the block of the voices
    bool was_playing_ = false;
    // In the song, at the first frame of the next run: the points of the patch go by it.
    std::int64_t song_frame_ = 0;
};

} // namespace evenflow::engine
