// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What every Destination's value is, frame by frame, over the block being
// rendered (ADR 0010, MOD-1, MOD-2, MOD-13).
//
// The render graph holds one of these. It is compiled with the graph: every
// Modulation Source, every parameter that is a Destination, and the Amounts
// that connect them. Then, at the start of each block and before anything uses a
// value, run() runs the Sources and works out the values; the mixer, the CV
// outputs and the plugins only read them, each in its own units (a gain, a
// voltage). How modulation adds up, ramps, comes in, fades out and goes on
// across an edit is known here alone:
//
//  - A Source is a Modulator, which runs here, or a signal that something else in
//    the graph makes, such as a voice's gate (CV-17), handed over block by block.
//  - A Modulator that something starts (MOD-21) is pressed and let go on the frames
//    its trigger falls on (MOD-22), as the graph says (press(), let_go()); the
//    transport's starts and stops are known here. It is held while anything
//    holds it.
//  - A Modulator's settings are Destinations (MOD-19), worked out before it runs,
//    so that one Modulator moves another. Where Modulators move each other in a
//    loop, the one that closes it goes by where its setting was a block before; a
//    Destination worked out before its Source has run reads that Source's last
//    block. A modulated setting of the waveform takes effect every
//    `setting_frames` frames, Level and Bias at every frame.
//  - Switching a Modulator off fades out all its Amounts in the ramp: Offsets
//    add nothing, and a Range mapping leaves the control's value (MOD-17).
//  - The value is the Base Value plus the sum of the Offsets, added on the
//    Destination's travel and clamped to it. Without Amounts it is the Base
//    Value itself, exactly.
//  - A Range mapping sets the Base Value in place of the control: it moves along
//    the travel between the mapping's two ends as its Source does (MOD-3).
//  - On its way to either, a Source's output is made unipolar and bent, as the
//    Amount says (MOD-4, MOD-16).
//  - An Offset's strength is a Destination too (MOD-7), worked out before what it
//    moves. Amounts that modulate each other in a loop are worked out in turn all
//    the same: the one that closes the loop goes by where the strength it needs
//    was a block before (MOD-15).
//  - A Destination that moves in steps is always at one of them (MOD-8).
//  - A Base Value moves to a new one in a straight line over the ramp, or at
//    once where the Destination asks for that (DestinationRange::smoothed).
//  - An Amount's strength or ends, its curve and its unipolar switch ramp too. An Amount that an
//    edit adds comes in from nothing, and one that an edit takes away, whatever
//    became of its Source, fades out; also where one mode takes the other's place.
//  - A Source's output is read as late as the audio is at the Destination, so the
//    two line up whatever latency is compensated (MOD-14). The control is not
//    late. What moves an Amount's strength is as late as what that Amount moves.
//  - Where the audio of one Destination is needed at several latenesses, it has a
//    reading for each (add_reading()): a Destination of the same name with the same
//    control and the same Amounts, in its own time (LAT-4).
//  - A follower (FOL-1) measures sound that the graph makes in the block, so what it
//    moves waits for that: each Source and Destination has its point in the block,
//    the earliest at which all it needs is there, and is worked out when the graph
//    reaches it (reach()). The graph says where each Destination's value is used,
//    and where each follower hears its sound (set_use(), set_tap()). One whose value
//    is needed before the sound is there goes by the block before (FOL-8), as in a
//    loop. A follower's output is read as late as the audio at the Destination less
//    as late as its own sound, but never from the future: then it is late, and says
//    so (FOL-7, lateness_of()).

#include <evenflow/engine/automation_player.hpp>
#include <evenflow/engine/destination_block.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/envelope_player.hpp>
#include <evenflow/engine/follower_player.hpp>
#include <evenflow/engine/step_sequencer_player.hpp>
#include <evenflow/engine/lfo_player.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/note_voices.hpp>
#include <evenflow/engine/modulator.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/published.hpp>
#include <evenflow/engine/random_player.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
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

    // How often a modulated setting of a Modulator's waveform takes effect.
    static constexpr std::size_t setting_frames = 16;

    // UI thread, when compiling; these allocate. The Sources and the
    // Destinations first, then all the Amounts at once: one is left out if either
    // end of it is not here. The Offsets' strengths join the Destinations, as a
    // Modulator's settings do when it is added.
    // `owner` is the track it is on, if it is not the Project's own: the track
    // of its trigger unless the trigger names another.
    SourceIndex add_modulator(const Modulator& modulator,
                              Tick ticks_per_bar = TimeSignature{}.ticks_per_bar(),
                              std::optional<TrackId> owner = std::nullopt,
                              double sample_rate = 48000.0);
    // Its trigger, with the track it takes its notes or launches from, if any.
    [[nodiscard]] const ModulatorTrigger& trigger(SourceIndex source) const noexcept
    {
        return sources_[source].trigger;
    }
    // A Source whose output set_output() hands over.
    SourceIndex add_source(const ModulationSource& source);
    [[nodiscard]] bool has(const ModulationSource& source) const noexcept;
    // Of one that it has.
    [[nodiscard]] SourceIndex source_of(const ModulationSource& source) const noexcept;
    // One that every note has a value of (VOX-2). It needs set_voices().
    SourceIndex add_note_value(const NoteValueSource& source);
    // Makes the Source per voice (VOX-1): a copy for each of `voices`, which must outlive
    // this. What has one value for all notes hears the voice they follow (VOX-4). Before
    // reserve_block(); not for a follower.
    void set_voices(SourceIndex source, const NoteVoices& voices);
    // One whose output depends on `needs`, Destinations added before: `feed`, which must
    // outlive this, hands it over when they are known. In a loop it goes by where they were
    // in the block before.
    SourceIndex add_source(const ModulationSource& source, std::span<const Index> needs,
                           SourceFeed& feed);
    // A Macro (MAC-1), set to `value`: a Source that puts out what its own Destination,
    // the one returned, is at. In a loop it goes, in a straight line over the block, to
    // where that was in the block before.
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
                                           const std::vector<AutomationPlayer::OfClip>& clips);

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
    void set_tap(SourceIndex source, DestinationUse where, std::size_t lateness);
    // Puts every Source and Destination at its point, given the stage of each user:
    // a pass p of a user in stage s is at point 3s + p, and what a follower hears in it
    // is there from the point after. connect() calls it with no stages.
    void schedule(std::span<const std::size_t> stages);
    // For a user of the graph's own (UI thread, after schedule()): the points.
    [[nodiscard]] static constexpr std::size_t point_of(std::size_t stage,
                                                        std::size_t pass) noexcept
    {
        return 3 * stage + pass;
    }
    // How late the Amount is (FOL-7, FOL-8), if it is here.
    [[nodiscard]] std::optional<ModulationLateness> lateness_of(AmountId amount) const noexcept;
    // Makes room for blocks of up to `frames` frames. After connect().
    void reserve_block(std::size_t frames);

    // Audio thread.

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
    void set_clip_curves(SourceIndex source, const std::vector<AutomationPlayer::OfClip>& clips);
    [[nodiscard]] bool of_clips(SourceIndex source) const noexcept
    {
        return sources_[source].clips.has_value();
    }
    // For the next run(), as for a Destination below. Without it, the Source stays where it is.
    void set_source_parts(SourceIndex source, std::span<const ClipPart> parts) noexcept
        EVENFLOW_REALTIME;
    // For the next run(): what the Track plays in it. Read by then. Without it, that stays where
    // it was.
    void set_clip_parts(Index destination, std::span<const ClipPart> parts) noexcept
        EVENFLOW_REALTIME;
    // Starts the next `frames` frames, and works out every value that is at point 0.
    // What moves gets to where it is going in `ramp_frames` frames. The events of the
    // voices count from `first` frames before the first of them.
    void run(std::size_t frames, const ModulationTime& time, std::size_t ramp_frames,
             std::size_t first = 0) noexcept EVENFLOW_REALTIME;
    // Which of these voices an envelope of theirs still plays (VOX-7), after the run.
    [[nodiscard]] std::bitset<NoteVoices::count> sounding(const NoteVoices& voices) const noexcept
        EVENFLOW_REALTIME;
    // For the tests: what the Source puts out for a voice over the frames last run, one value
    // each; null if it is not per voice, or that voice was not in use.
    [[nodiscard]] const double* voice_output(SourceIndex source, std::size_t voice) const noexcept
        EVENFLOW_REALTIME;
    // The sound a follower hears in the frames of the run, until it has measured it;
    // null for silence.
    void set_sound(SourceIndex source, const double* left, const double* right) noexcept
        EVENFLOW_REALTIME;
    // Works out the values up to the point; each once in a run.
    void reach(std::size_t point) noexcept EVENFLOW_REALTIME;
    void reach_all() noexcept EVENFLOW_REALTIME;
    // What triggers a Modulator presses it, at `velocity` from 0 to 1, or lets it
    // go, on a frame of the next run(): a note, a clip, the Retrigger control
    // (MOD-21). For each Source, in the order of their frames. An envelope starts
    // when pressed and is let go once nothing holds it; an LFO that runs freely
    // starts its cycle again (LFO-8). At most `max_presses` in a run.
    static constexpr std::size_t max_presses = 32;
    void press(SourceIndex source, std::size_t frame, double velocity = 1.0) noexcept
        EVENFLOW_REALTIME;
    void let_go(SourceIndex source, std::size_t frame) noexcept EVENFLOW_REALTIME;
    // The same by hand, at the first frame of the next run(), if it is here.
    void retrigger(ModulatorId modulator, bool held) noexcept EVENFLOW_REALTIME;
    // A hand takes the Destination over from what drives it, its Range mapping (MOD-24) or its
    // Lane (MOD-26), or moves it on: its Base Value goes to `setting`, in the Destination's own
    // units, from where it is, and they wait. Its further readings with it. Nothing if it is
    // not here, or has neither.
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
    // Any thread: the Modulator's output at the last frame run, -1 to +1, for
    // what shows it (UI-34); nothing if it is not here or has not run.
    // Of one that is per voice, that of the voice heard in what has one value.
    [[nodiscard]] std::optional<double> output_of(ModulatorId modulator) const noexcept;
    // Any thread: the output for each voice in use, in the order of their places, put in
    // `outputs`; how many there are, 0 for one that is not per voice.
    std::size_t voice_outputs_of(ModulatorId modulator,
                                 std::span<double, NoteVoices::count> outputs) const noexcept;

private:
    // A setting of a Modulator that is a Destination.
    struct SettingLink {
        std::size_t setting = 0;
        Index destination = 0;
        // It is worked out after the Modulator, in a loop: so it goes by where it
        // was at the end of the block before.
        bool closes_loop = false;
        // The same where it is ready later in the block than the Modulator runs.
        bool cut = false;

        [[nodiscard]] bool late() const noexcept { return closes_loop || cut; }
    };

    // A Source: a Modulator, running freely from phase 0, or one whose output is
    // handed over.
    // A press, or a let-go, of a Modulator's trigger.
    struct Press {
        std::size_t frame = 0;
        double velocity = 1.0;
        bool down = true;
    };

    // A Source's copy for one voice (VOX-1): a Modulator's player, or a note's value.
    struct VoiceCopy {
        std::optional<LfoPlayer> lfo{};
        std::optional<EnvelopePlayer> envelope{};
        std::optional<StepSequencerPlayer> sequencer{};
        std::optional<RandomPlayer> random{};
        double value = 0.0;
        // Its output at the last frame it ran.
        double last = 0.0;
        // Its voice is in use, or was in a frame of the block last run.
        bool running = false;
        bool ran = false;
        // For voice_outputs_of(): NaN while its voice is not in use.
        Published<double> shown{std::numeric_limits<double>::quiet_NaN()};
    };

    struct Source {
        ModulationSource id{};
        // One that is per voice: the voices, a copy for each, and what each put out over
        // the block, one after the other, `voice_room` frames each.
        const NoteVoices* notes = nullptr;
        std::vector<VoiceCopy> copies{};
        std::vector<double> voiced{};
        std::size_t voice_room = 0;
        // The voice heard in what has one value for all notes (VOX-4), and whether it has
        // been heard for a frame yet.
        std::optional<std::size_t> followed{};
        bool heard = false;
        // Another output takes over from the one it was at, which fades out.
        double left_at = 0.0;
        GainRamp leaving{};
        std::optional<LfoPlayer> lfo{};
        std::optional<EnvelopePlayer> envelope{};
        std::optional<StepSequencerPlayer> sequencer{};
        std::optional<RandomPlayer> random{};
        std::optional<FollowerPlayer> follower{};
        std::optional<AutomationPlayer> clips{};
        std::span<const ClipPart> parts{}; // for the next run
        // What it was at last by the clips, and what is left of that when another takes over.
        ClipId by_clip{};
        double by_clips = 0.0;
        bool had_curve = false;
        double clips_left = 0.0;
        GainRamp clips_leaving{};
        // A Modulator's settings, as compiled, and its own Destinations: its Level,
        // its Bias, and its kind's settings.
        std::optional<Lfo> settings{};
        std::optional<Envelope> envelope_settings{};
        std::optional<StepSequencer> sequencer_settings{};
        std::optional<RandomModulator> random_settings{};
        std::optional<Follower> follower_settings{};
        // A follower's: where it hears, from which point, and how late its sound is;
        // the sound of the run, and its delay line with where the next value goes.
        std::optional<DestinationUse> tap{};
        std::size_t tap_point = 0;
        std::size_t tap_lateness = 0;
        const double* sound_left = nullptr;
        const double* sound_right = nullptr;
        std::vector<float> delayed{};
        std::size_t delayed_at = 0;
        std::size_t last_delay = 0;
        double sample_rate = 48000.0;
        Tick ticks_per_bar = 0;
        ModulatorTrigger trigger{};
        // The presses of the next run(), in order, and how many presses hold it.
        std::array<Press, max_presses> presses{};
        std::size_t press_count = 0;
        std::size_t held = 0;
        std::optional<SettingLink> level{};
        std::optional<SettingLink> bias{};
        std::vector<SettingLink> links{};
        // Its output is from 0 to 1, rather than from -1 to +1.
        bool unipolar = false;
        // Whether it is switched on, and how much of its Amounts there is for it:
        // for each frame of the block last run, and all of it if `steady`.
        bool on = true;
        GainRamp presence{};
        std::vector<double> present{};
        bool steady = true;
        // For output_of(): NaN until it has run.
        Published<double> shown{std::numeric_limits<double>::quiet_NaN()};
        // What was handed over for the next run(), if anything.
        const double* given = nullptr;
        // A Macro's: the Destination it puts out is the only one of `links`.
        bool macro = false;
        GainRamp follow{};
        // What hands it over during the run, if it needs `links` for it.
        SourceFeed* feed = nullptr;
        // How late the latest of the Destinations it moves is, in frames.
        std::size_t lateness = 0;
        // The last of its output, in a ring: the block's, and what came
        // before it for as long as a Destination is late.
        std::vector<double> output{};
        std::size_t position = 0; // where the next frame goes
        std::size_t known = 0;    // how many went in, at most all of them

        // Its output goes over from where it was to what comes next, in the ramp.
        void leave() noexcept EVENFLOW_REALTIME;
        [[nodiscard]] double last_put() const noexcept EVENFLOW_REALTIME
        {
            return output[position == 0 ? output.size() - 1 : position - 1];
        }

        void reserve_block(std::size_t frames);
        // The follower's delay line, as long as its longest delay.
        void reserve_delay(bool synced_may_be, Tick ticks_per_bar);
        // Puts a value in the ring.
        void put(double value) noexcept EVENFLOW_REALTIME
        {
            output[position] = value;
            position = position + 1 == output.size() ? 0 : position + 1;
        }
        [[nodiscard]] double presence_at(std::size_t frame) const noexcept EVENFLOW_REALTIME
        {
            return steady ? presence.value() : present[frame];
        }
        // The output `frames` frames before the next one to go in. Before the first
        // known, it is at that one: it rests there until its time comes.
        [[nodiscard]] double ago(std::size_t frames) const noexcept EVENFLOW_REALTIME;
        // From ago(frames) on, as much as lies in one piece: at least one value.
        [[nodiscard]] std::span<const double> since(std::size_t frames) const noexcept
            EVENFLOW_REALTIME;
        void take_over_from(const Source& previous) noexcept EVENFLOW_REALTIME;
    };

    // What an Amount makes of its Source's output before it is scaled.
    struct Shape {
        double curve = 0.0;
        // From 0 to 1 (MOD-16), as a Range mapping always takes it.
        bool unipolar = false;
        // The Source's output is from 0 to 1 as it is.
        bool source_unipolar = false;
        // The curve and the switch as they are now.
        GainRamp curve_ramp{};
        GainRamp unipolar_ramp{};

        void set_targets(std::size_t ramp_frames) noexcept EVENFLOW_REALTIME;
        // For the next frame, in which the Source is at `output`.
        [[nodiscard]] double next(double output) noexcept EVENFLOW_REALTIME;
        // The same as it is now, moving nothing on.
        [[nodiscard]] double now(double output) const noexcept EVENFLOW_REALTIME;
        // Neither changes: next() makes the same of the same output, every time.
        [[nodiscard]] bool settled() const noexcept EVENFLOW_REALTIME
        {
            return curve_ramp.settled() && unipolar_ramp.settled();
        }
        void take_over_from(const Shape& previous) noexcept EVENFLOW_REALTIME;
    };

    // An Offset Amount (MOD-2): the Source's output times the strength, added on
    // the travel.
    struct Offset {
        AmountId id{};
        std::size_t source = 0;
        Shape shape{};
        // The Destination that its strength is.
        Index strength = 0;
        // It closes a loop (MOD-15): its strength is worked out after it, so it
        // goes by where that was at the end of the block before, and `follow`
        // moves there in a straight line over this one. Likewise where the strength
        // is ready only later in the block (`strength_cut`).
        bool closes_loop = false;
        bool strength_cut = false;
        // How much earlier its Source's output is read than the Destination's
        // lateness says, as the Source is late itself; and how late it gets there.
        std::size_t shift = 0;
        ModulationLateness late{};
        GainRamp follow{};
        // How much of it there is: 1 once it has come in.
        GainRamp share{};
        // What it added at the last frame run.
        double added = 0.0;
    };

    // The hand that takes a Destination over from what drives it (MOD-24, MOD-26).
    struct Hand {
        bool holds = false;
        double at = 0.0; // where it puts the Base Value, on the travel
        std::size_t glide_frames = 0; // for giving it back
        // Where it is on its way there, and how much of the Base Value it sets: 1 while
        // it holds, and on its way to 0 once it has let go.
        GainRamp ramp{};
        GainRamp share{};
        // Both before the block last run, for what a voice has within it.
        double ramp_before = 0.0;
        double share_before = 0.0;
        // The Base Value at the last frame run, which the hand starts from; NaN before one.
        double last = std::numeric_limits<double>::quiet_NaN();
        // How far from what the others make of it it put the Base Value there.
        double added = 0.0;

        void take(double travel) noexcept EVENFLOW_REALTIME;
        void take_over_from(const Hand& previous) noexcept EVENFLOW_REALTIME;
        // How much of the Base Value it set at the last frame run.
        [[nodiscard]] double share_now() const noexcept EVENFLOW_REALTIME
        {
            return share.value();
        }
        [[nodiscard]] bool idle() const noexcept EVENFLOW_REALTIME
        {
            return !holds && share.settled() && share.value() == 0.0;
        }
        // What it makes of the Base Value in the frame of a block that has been run.
        [[nodiscard]] double of(double travel, std::size_t frame, std::size_t frames) const
            noexcept EVENFLOW_REALTIME;
    };

    // A Range mapping (MOD-3): from `low` to `high` on the travel as the Source's
    // output goes from its lowest to its highest. An end may be beyond the range:
    // the value is clamped, as an Offset's is.
    struct RangeMapping {
        AmountId id{};
        std::size_t source = 0;
        Shape shape{};
        double low = 0.0;
        double high = 0.0;
        std::size_t shift = 0;
        ModulationLateness late{};
        // The ends as they are now.
        GainRamp low_ramp{};
        GainRamp high_ramp{};
        // How much of the Base Value it sets, the rest being the control's: 1 once
        // it has come in.
        GainRamp share{};
        // How far from the control's value it put the Base Value at the last
        // frame run.
        double added = 0.0;
    };

    // A Lane that sets the Base Value (AUT-5), or Clip Automation (CLA-1).
    struct LanePlace {
        static constexpr std::size_t max_jumps = 8;

        AutomationPlayer player;
        std::span<const ClipPart> parts{}; // for the next run
        // How much of the Base Value it sets, the rest being the control's: 1 while it counts.
        GainRamp share{};
        // How far from the value before it, the control's or the Lane's, it put the value at the
        // last frame run.
        double added = 0.0;
        // Where the value jumps in the block, of a Destination that is not smoothed.
        std::array<std::size_t, max_jumps> jumps{};
        std::size_t jump_count = 0;
    };

    struct Destination {
        ModulationDestination id;
        DestinationRange range;
        std::uint64_t reading = 0; // which one of its control (add_reading()), or 0
        std::size_t lateness = 0; // of the audio there, in frames
        // Where its value is first needed. An Amount's strength and a Modulator's
        // setting are needed where what needs them is.
        DestinationUse use{};
        std::vector<Offset> offsets{};
        std::optional<RangeMapping> mapping{}; // at most one (MOD-5)
        std::optional<LanePlace> lane{};
        std::optional<LanePlace> clips{};
        bool by_hand = false; // set_by_hand()
        Hand hand{};
        // For base_setting(): NaN while the control sets the Base Value.
        Published<double> base_shown{std::numeric_limits<double>::quiet_NaN()};
        [[nodiscard]] bool driven() const noexcept EVENFLOW_REALTIME
        {
            return mapping.has_value() || lane.has_value() || clips.has_value() || by_hand;
        }
        // The Base Value as it is now, in the Destination's units.
        GainRamp base_ramp{};
        // What is left of Amounts that an edit took away, on the travel, on its
        // way to 0.
        GainRamp leaving{};
        DestinationBlock block{};
        std::vector<double> values{};
        // hears_voices(): and then the control's value on the travel, for each frame.
        bool hears_voices = false;
        std::vector<double> travels{};
        // The value at the last frame run.
        double last = 0.0;
        // For modulated(): NaN while nothing modulates it.
        Published<double> shown{std::numeric_limits<double>::quiet_NaN()};

        void take_over_from(const Destination& previous) noexcept EVENFLOW_REALTIME;
    };

    // That reading of the Destination with this id, or destinations_.size().
    [[nodiscard]] Index find_reading(const ModulationDestination& id,
                                     std::uint64_t reading) const noexcept;
    // Has the Amount move a Destination, or a reading of one.
    void connect_to(Index destination, const ModulationAmount& amount);
    // Puts each Destination after the strengths and the Modulators that it needs,
    // and each Modulator after its settings, but where a loop closes.
    void put_in_order();
    // Makes each strength as late as what its Amount moves, and has the Sources
    // remember enough.
    void spread_lateness();
    // With its control there. Whether that is all there is, and it stands still.
    bool run(Destination& destination, double control, std::size_t frames,
             std::size_t ramp_frames) noexcept EVENFLOW_REALTIME;
    // Puts what the Lane, or the clips, make of the value before it, on the travel, in its
    // place. How much of that is left of it at the last frame.
    static double run_lane(Destination& destination, LanePlace& lane, std::size_t frames,
                           std::size_t change_frames) noexcept EVENFLOW_REALTIME;
    // Of a Lane or clips whose player has run for the block.
    enum class Part : std::uint8_t {
        none,  // the value before it is not changed
        some,
        whole, // and stands still: it sets that value alone
    };
    static Part part_of(LanePlace& lane, std::size_t first, std::size_t change_frames) noexcept
        EVENFLOW_REALTIME;
    // Where the value jumps in the block, by the Lane and by the clips.
    static std::span<const std::size_t> jumps_of(Destination& destination) noexcept
        EVENFLOW_REALTIME;
    void run(Source& source, std::size_t frames, const ModulationTime& time,
             std::size_t ramp_frames) noexcept EVENFLOW_REALTIME;
    // Runs the Source's LFO, envelope, step sequencer or random Modulator over the block, into
    // `values`, with its settings as compiled where nothing moves them.
    template <typename Player, typename Settings>
    void run_player(Source& source, Player& player, const Settings& compiled, double* values,
                    std::size_t frames) noexcept EVENFLOW_REALTIME;
    // What the clips have for it, into `values`; it leaves for each part that starts anew.
    void run_clips(Source& source, double* values, std::size_t frames,
                   std::size_t ramp_frames) noexcept EVENFLOW_REALTIME;
    // One that is per voice: its copies, then what is heard of them (VOX-4).
    void run_voices(Source& source, std::size_t frames, const ModulationTime& time,
                    std::size_t ramp_frames) noexcept EVENFLOW_REALTIME;
    void run_copy(Source& source, std::size_t voice, std::size_t frames,
                  const ModulationTime& time, std::size_t ramp_frames, bool moves) noexcept
        EVENFLOW_REALTIME;
    void set_copy(const Source& source, std::size_t voice, VoiceCopy& copy, std::size_t frame,
                  bool moves) const noexcept EVENFLOW_REALTIME;
    // A Modulator's setting for the copy of a voice.
    [[nodiscard]] double setting_for(const Source& source, std::size_t voice,
                                     const SettingLink& link, std::size_t frame) const noexcept
        EVENFLOW_REALTIME;
    static void follow(Source& source, std::optional<std::size_t> voice,
                       std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    void run_follower(Source& source, double* values, std::size_t frames) noexcept
        EVENFLOW_REALTIME;
    // The follower's delay in frames, at most what its line holds.
    [[nodiscard]] std::size_t delay_frames(const Source& source, const Follower& settings) const
        noexcept EVENFLOW_REALTIME;
    void run_step(std::size_t step) noexcept EVENFLOW_REALTIME;
    // Whether only what is worked out here needs the Destination's value.
    [[nodiscard]] bool inner(const Destination& destination) const noexcept;
    // Has `run(from, to)` run each stretch of the block between the Source's
    // presses, none longer than `most`, and carries out each press before the
    // stretch it starts.
    template <typename Run>
    void run_between_presses(Source& source, std::size_t frames, std::size_t most,
                             const Run& run) noexcept EVENFLOW_REALTIME;
    static void add_press(Source& source, const Press& press) noexcept EVENFLOW_REALTIME;
    static void carry_out(Source& source, const Press& press) noexcept EVENFLOW_REALTIME;
    // Where the setting is at the frame, or the whole block if it does not change.
    [[nodiscard]] double setting_at(const SettingLink& link, std::size_t frame) const noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] bool setting_moves(const SettingLink& link) const noexcept EVENFLOW_REALTIME;
    // Adds the Offset to each of `values`, when it is all there and nothing about
    // it ramps: only its Source moves it, and its strength if that is modulated.
    // The Source was `first` frames before its next one at the first of them.
    void add_settled(Offset& offset, double* values, std::size_t frames,
                     std::size_t first) const noexcept EVENFLOW_REALTIME;

    // What to work out: a Destination, or a Source.
    struct Step {
        bool source = false;
        std::size_t index = 0;
        std::size_t point = 0;
    };

    std::vector<Source> sources_;
    std::vector<Destination> destinations_;
    // The control of each. A large Project has thousands that stand still in every block, so
    // what they need is kept together here, away from all else that a Destination has.
    struct Control {
        double base = 0.0; // where it stands
        // Where the control stood in the last run, if nothing else moves the value: until it is
        // turned there is nothing to do. Else NaN.
        double still_at = std::numeric_limits<double>::quiet_NaN();
        Index of = 0; // which has the control: itself, or the one it is a reading of
    };
    std::vector<Control> controls_; // as many as destinations_
    // The order of what each needs, and the order to work them out in: by point,
    // and in the first order within one.
    std::vector<Step> needs_order_;
    std::vector<Step> order_;
    // The run: the next step, and what it is for.
    std::size_t next_step_ = 0;
    std::size_t frames_ = 0;
    ModulationTime time_{};
    std::size_t ramp_frames_ = 0;
    std::size_t first_ = 0; // of the frames of the run, in the block of the voices
    // The Modulators' output, before Level and Bias, for the block.
    std::vector<double> raw_{};
    // Whether the transport played in the last run, for its stops.
    bool was_playing_ = false;
};

} // namespace evenflow::engine
