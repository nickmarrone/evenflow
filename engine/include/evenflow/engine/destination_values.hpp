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

#include <evenflow/engine/devices.hpp>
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

// The values a Destination can have, and how its travel, from 0 to 1, runs
// through them.
struct DestinationRange {
    enum class Curve : std::uint8_t {
        linear,
        volume,      // a gain, along the fader's curve (MIX-8)
        logarithmic, // frequencies, times and Q, evenly in octaves
        cubic,       // times from 0: fine at the bottom, the travel cubed
    };

    double min = 0.0;
    double max = 1.0;
    Curve curve = Curve::linear;
    // Whether a new Base Value is reached over the ramp rather than at once.
    bool smoothed = true;
    // How many values there are, evenly apart from `min` to `max`, for a switch or
    // a list (MOD-8); 0 where every value between them is one.
    std::size_t steps = 0;

    // A volume, as a linear gain.
    [[nodiscard]] static constexpr DestinationRange volume() noexcept
    {
        return {.min = 0.0, .max = max_volume_gain, .curve = Curve::volume, .smoothed = true};
    }

    // A Send's level, as a linear gain (SEND-3).
    [[nodiscard]] static constexpr DestinationRange send_level() noexcept
    {
        return {.min = 0.0, .max = 1.0, .curve = Curve::volume, .smoothed = true};
    }

    // A pan, from -1 to +1.
    [[nodiscard]] static constexpr DestinationRange pan() noexcept
    {
        return {.min = MixerStrip::min_pan, .max = MixerStrip::max_pan};
    }

    // A mute: 0, or 1 while muted. What follows it fades, so it need not.
    [[nodiscard]] static constexpr DestinationRange mute() noexcept
    {
        return stepped(0.0, 1.0, 2);
    }

    // A CV level, in volts. CV is not smoothed (CV-5).
    [[nodiscard]] static constexpr DestinationRange cv_level(double span_volts) noexcept
    {
        return {.min = -span_volts, .max = span_volts, .smoothed = false};
    }

    // What is added to a voice's pitch, in semitones (CV-17). It is CV too.
    [[nodiscard]] static constexpr DestinationRange voice_pitch() noexcept
    {
        return {.min = -VoicePitchDestination::max_semitones,
                .max = VoicePitchDestination::max_semitones,
                .smoothed = false};
    }

    // A Stack's Layer Selector (STK-22): whole numbers.
    [[nodiscard]] static constexpr DestinationRange layer_selector() noexcept
    {
        return stepped(0.0, StackDevice::max_selector, StackDevice::max_selector + 1);
    }

    // A Macro's value (MAC-4), which moves without steps (MAC-5).
    [[nodiscard]] static constexpr DestinationRange macro() noexcept
    {
        return {.min = 0.0, .max = 1.0};
    }

    // An Amount's strength (MOD-7).
    [[nodiscard]] static constexpr DestinationRange strength() noexcept
    {
        return {.min = ModulationAmount::min_strength, .max = ModulationAmount::max_strength};
    }

    // A switch or a list of `count` values, 2 or more (MOD-8).
    [[nodiscard]] static constexpr DestinationRange stepped(double min, double max,
                                                            std::size_t count) noexcept
    {
        return {.min = min, .max = max, .smoothed = false, .steps = count};
    }

    // The same two for a value as the document has it, which for a volume is in
    // decibels rather than a gain. A linear value beyond the range has a travel
    // beyond [0, 1]. Not for the audio thread.
    [[nodiscard]] double travel_of_setting(double setting) const noexcept;
    [[nodiscard]] double setting_at(double travel) const noexcept;

    // The travel of a value, clamped to [0, 1], and the value at a travel in
    // [0, 1]: the nearest step, where there are steps.
    [[nodiscard]] double travel_of(double value) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double value_at(double travel) const noexcept EVENFLOW_REALTIME;
};

// Where in the block a Destination's value is first needed, or where a follower
// hears its sound: in a pass of a user, which the graph numbers from 1 and puts in
// stages (DestinationValues::schedule()). User 0 is the block's start.
struct DestinationUse {
    std::size_t user = 0;
    std::size_t pass = 0;
};

// A Destination's value over the block.
struct DestinationBlock {
    // One value for the whole block, `value`; or else one for each frame, `values`.
    bool steady = true;
    double value = 0.0;
    const double* values = nullptr;
    // The Amounts asked for more than the range holds, so it was clamped.
    bool clamped = false;
    // An Amount moved it in this block, or one that an edit took away was still
    // fading out; else the value is the control's alone.
    bool modulated = false;

    [[nodiscard]] double at(std::size_t frame) const noexcept EVENFLOW_REALTIME
    {
        return steady ? value : values[frame];
    }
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

    // After connect(), for Sources made from audio (FOL-7). Where the Destination's
    // value is first needed; until set, at the block's start.
    void set_use(Index destination, DestinationUse use);
    // The follower that the Source is, if it is one.
    [[nodiscard]] const Follower* follower(SourceIndex source) const noexcept;
    [[nodiscard]] std::size_t source_count() const noexcept { return sources_.size(); }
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
    // Starts the next `frames` frames, and works out every value that is at point 0.
    // What moves gets to where it is going in `ramp_frames` frames. The events of the
    // voices count from `first` frames before the first of them.
    void run(std::size_t frames, const ModulationTime& time, std::size_t ramp_frames,
             std::size_t first = 0) noexcept EVENFLOW_REALTIME;
    // Which of these voices an envelope of theirs still plays (VOX-7), after the run.
    [[nodiscard]] std::bitset<NoteVoices::count> sounding(const NoteVoices& voices) const noexcept
        EVENFLOW_REALTIME;
    // What the Source puts out for a voice over the frames last run, one value each; null
    // if it is not per voice, or that voice was not in use.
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
    // Whether the value will be the control's alone from the next run() on: no
    // Amount moves it, and none that an edit took away is still fading out. For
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
        std::optional<FollowerPlayer> follower{};
        // A Modulator's settings, as compiled, and its own Destinations: its Level,
        // its Bias, and its kind's settings.
        std::optional<Lfo> settings{};
        std::optional<Envelope> envelope_settings{};
        std::optional<StepSequencer> sequencer_settings{};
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

    struct Destination {
        ModulationDestination id;
        DestinationRange range;
        // Which Destination has its control: itself, or the one it is a reading of,
        // and which one of those (add_reading()).
        Index control = 0;
        std::uint64_t reading = 0;
        std::size_t lateness = 0; // of the audio there, in frames
        // Where its value is first needed. An Amount's strength and a Modulator's
        // setting are needed where what needs them is.
        DestinationUse use{};
        std::vector<Offset> offsets{};
        std::optional<RangeMapping> mapping{}; // at most one (MOD-5)
        double base = 0.0;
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
    void run(Destination& destination, std::size_t frames, std::size_t ramp_frames) noexcept
        EVENFLOW_REALTIME;
    void run(Source& source, std::size_t frames, const ModulationTime& time,
             std::size_t ramp_frames) noexcept EVENFLOW_REALTIME;
    // Runs the LFO's waveform, the envelope or the step sequencer over the block,
    // into `values`.
    void run_lfo(Source& source, double* values, std::size_t frames) noexcept EVENFLOW_REALTIME;
    void run_envelope(Source& source, double* values, std::size_t frames) noexcept
        EVENFLOW_REALTIME;
    void run_sequencer(Source& source, double* values, std::size_t frames) noexcept
        EVENFLOW_REALTIME;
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
