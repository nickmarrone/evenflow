// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/outboard.hpp>
#include <evenflow/engine/hardware_outputs.hpp>
#include <evenflow/engine/main_outputs.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace evenflow::app {

// The sample rates Evenflow supports, in Hz (IO-3).
inline constexpr std::array<std::uint32_t, 6> supported_sample_rates = {
    44100, 48000, 88200, 96000, 176400, 192000};
// The buffer sizes Evenflow accepts, in frames (IO-3): whatever the device
// offers within this range.
inline constexpr std::uint32_t min_buffer_frames = 16;
inline constexpr std::uint32_t max_buffer_frames = 4096;

[[nodiscard]] bool is_supported_sample_rate(double rate) noexcept;
[[nodiscard]] bool is_supported_buffer_size(std::uint32_t frames) noexcept;

// What a device offers, cut down to what Evenflow supports (IO-3), sorted
// ascending and without duplicates.
[[nodiscard]] std::vector<double> supported_rates_among(std::span<const double> offered);
[[nodiscard]] std::vector<std::uint32_t> supported_buffer_sizes_among(
    std::span<const std::uint32_t> offered);

// Two channels the user treats as one stereo channel (IO-4).
struct StereoPair {
    std::string name;
    std::size_t left = 0;
    std::size_t right = 1;

    friend bool operator==(const StereoPair&, const StereoPair&) = default;
};

// A channel the user marked as a CV output, with its span (CV-1, CV-2), or as a Hardware CV
// in, with what it passes too (CV-36, CV-38).
struct CvMark {
    std::size_t channel = 0;
    double span_volts = engine::default_cv_span_volts;
    engine::CvInputPasses passes = engine::CvInputPasses::steady_voltages;

    friend bool operator==(const CvMark&, const CvMark&) = default;
};

// The two-point calibration of one CV output of one device (CV-3), kept by the
// device's name and the output's name: it belongs to the computer and
// interface, so it is in the user's settings and never in a Project (PRJ-5).
struct CvCalibrationEntry {
    std::string device;
    std::string output;
    engine::CvCalibration calibration;
    bool is_input = false; // of a Hardware CV in, whose name `output` is then (CV-36)

    friend bool operator==(const CvCalibrationEntry&, const CvCalibrationEntry&) = default;
};

// A pitch table of one CV output of one device (TUN-10), kept likewise.
struct PitchTableEntry {
    std::string device;
    std::string output;
    engine::PitchTable table;

    friend bool operator==(const PitchTableEntry&, const PitchTableEntry&) = default;
};

// How much later a sound comes back than the device tells (LAT-6), as the user measured or
// typed it, for one device, sample rate and buffer size (LAT-7).
struct LatencyCorrection {
    static constexpr double max_ms = 100.0; // either way

    std::string device;
    double sample_rate = 0.0;
    std::uint32_t buffer_frames = 0;
    double ms = 0.0;

    friend bool operator==(const LatencyCorrection&, const LatencyCorrection&) = default;
};

// The named channels of one direction (inputs or outputs) and the stereo pairs
// the user made of them (IO-4). Names are what tracks choose from, so every
// name is non-empty and unique among the channels and pairs. A channel is in at
// most one pair.
//
// The mutators return false, changing nothing, when the request would break
// one of those rules.
class ChannelLayout {
public:
    ChannelLayout() = default;
    // `count` channels named "<prefix> 1", "<prefix> 2", ...
    ChannelLayout(std::string_view prefix, std::size_t count);
    // A layout as stored, not checked: see problem().
    ChannelLayout(std::vector<std::string> names, std::vector<StereoPair> pairs,
                  std::vector<CvMark> cv_marks = {})
        : names_(std::move(names)), pairs_(std::move(pairs)), cv_marks_(std::move(cv_marks))
    {
    }

    [[nodiscard]] std::size_t count() const noexcept { return names_.size(); }
    [[nodiscard]] const std::vector<std::string>& names() const noexcept { return names_; }
    [[nodiscard]] const std::vector<StereoPair>& pairs() const noexcept { return pairs_; }

    // What a track can choose: the unpaired channels' names and the pairs'
    // names, in channel order (a pair stands where its left channel is). A CV
    // output is not among them (CV-1).
    [[nodiscard]] std::vector<std::string> selectable_names() const;

    // Whether the channel is in a pair.
    [[nodiscard]] bool is_paired(std::size_t channel) const noexcept;

    // ---- CV outputs (CV-1, CV-2) -------------------------------------------

    // Marks the channel as a CV output whose full scale is `span_volts`, or
    // changes the span of one already marked. False, changing nothing, if
    // there is no such channel, it is in a pair, or the span is not a
    // positive, finite number of volts.
    bool mark_cv(std::size_t channel, double span_volts = engine::default_cv_span_volts);
    // Makes the channel an ordinary audio channel again.
    void clear_cv(std::size_t channel);
    [[nodiscard]] bool is_cv(std::size_t channel) const noexcept;
    [[nodiscard]] std::optional<double> cv_span(std::size_t channel) const noexcept;
    // What one that is marked passes, for an input (CV-38). Nothing for another.
    void set_cv_passes(std::size_t channel, engine::CvInputPasses passes);
    [[nodiscard]] engine::CvInputPasses cv_passes(std::size_t channel) const noexcept;
    // In channel order.
    [[nodiscard]] const std::vector<CvMark>& cv_marks() const noexcept { return cv_marks_; }
    // The marks by name, as the engine takes them (DeviceConnections::cv_outputs), or for the
    // inputs (DeviceConnections::hardware_inputs).
    [[nodiscard]] std::vector<engine::CvOutput> cv_outputs() const;
    [[nodiscard]] std::vector<engine::CvInput> cv_inputs() const;
    // The selectable names with their channels, as the engine takes the outputs
    // a track may go to (TRK-20, DeviceConnections::hardware_outputs), and the inputs it may take
    // (TRK-31, DeviceConnections::hardware_inputs).
    [[nodiscard]] std::vector<engine::HardwareOutput> hardware_channels() const;

    // Grows with default names ("<prefix> N", the first free), or shrinks,
    // dropping the pairs that used a removed channel.
    void set_count(std::size_t count, std::string_view prefix);

    // Names are trimmed of surrounding spaces.
    bool rename_channel(std::size_t channel, std::string_view name);
    bool rename_pair(std::size_t pair, std::string_view name);
    // Pairs two distinct, unpaired channels as `name`.
    bool make_pair(std::size_t left, std::size_t right, std::string_view name);
    // Dissolves the pair; its channels keep their own names.
    void remove_pair(std::size_t pair);

    // Why the layout breaks the rules, if it does (for loaded settings).
    [[nodiscard]] std::optional<std::string> problem() const;

    friend bool operator==(const ChannelLayout&, const ChannelLayout&) = default;

private:
    [[nodiscard]] bool name_is_free(std::string_view name, std::size_t except_channel,
                                    std::size_t except_pair) const;

    std::vector<std::string> names_;
    std::vector<StereoPair> pairs_;
    std::vector<CvMark> cv_marks_; // by channel
};

// What the user chose on the audio settings page, and what is kept in their
// settings file between runs: the device, its rate and buffer size, and the
// names and pairs of the input and output channels (IO-3, IO-4).
//
// Under JACK the server owns the rate and buffer size, so those two are used
// only by the ALSA fallback.
struct AudioSettings {
    // The device's name; empty for the system's default device.
    std::string device;
    double sample_rate = 48000.0;
    std::uint32_t buffer_frames = 256;
    ChannelLayout inputs{"In", 2};
    ChannelLayout outputs{"Out", 2};
    // The names of the MIDI output ports the device offers (TRK-12): a MIDI
    // Track's output names one of them, and the Project never holds the ports
    // themselves (PRJ-5). Under JACK each is a JACK MIDI port of that name, so
    // it shares the namespace of the audio channels' names. Without JACK there
    // are no MIDI ports yet, and notes are not sent.
    std::vector<std::string> midi_outputs{"MIDI Out"};
    // The names of its MIDI input ports, which a MIDI Track's input may name
    // (TRK-10). The same holds for them.
    std::vector<std::string> midi_inputs{"MIDI In"};

    // The calibrations of the CV outputs of every device the user calibrated
    // (CV-3), so choosing another device and back keeps them.
    std::vector<CvCalibrationEntry> cv_calibrations;
    // The pitch tables of theirs, likewise.
    std::vector<PitchTableEntry> pitch_tables;
    // The latency corrections of every device, rate and buffer size measured (LAT-7).
    std::vector<LatencyCorrection> latency_corrections;
    // How many threads render the tracks, the audio thread included (RT-3):
    // 0 for the engine's default, one per core less one; the user can lower
    // it. At most engine::WorkerPool::max_threads.
    std::size_t render_threads = 0;
    // The outputs the user chose for Main (TRK-13). It goes there while they
    // are one of main_output_choices(): see main_outputs().
    engine::MainOutputs main_output{};
    // The output channel the user gave the metronome (TR-7), or nothing for
    // Main. It goes there while that is an audio output: see
    // metronome_channel().
    std::optional<std::size_t> metronome_output;
    // Or the headphones (CUE-3), before that, while there is a cue output.
    bool metronome_to_cue = false;
    // The outputs the user chose for the headphones (CUE-1), if any. They are used while they
    // are among cue_output_choices(): see cue_outputs().
    std::optional<engine::MainOutputs> cue_output;
    // The clock of the modular that the transport follows (SYNC-17, SYNC-18), by input channels.
    // What is no Hardware CV in (any more) is as though it were not chosen.
    struct CvClock {
        std::size_t clock = 0;
        int pulses = 4;
        std::optional<std::size_t> reset;
        std::optional<std::size_t> run;
        bool starts = false;
        double offset_ms = 0.0;

        friend bool operator==(const CvClock&, const CvClock&) = default;
    };
    std::optional<CvClock> cv_clock;
    // The gear that is cabled to the device (LAT-9), by the numbers of channels.
    struct Outboard {
        static constexpr double min_own_ms = -20.0;
        static constexpr double max_own_ms = 100.0;

        std::string name;
        std::vector<std::size_t> outputs; // for sound or CV
        std::vector<std::string> midi_outputs;
        std::vector<std::size_t> inputs;
        bool in_time = true;
        double own_ms = 0.0; // what the gear takes beside the round trip

        friend bool operator==(const Outboard&, const Outboard&) = default;
    };
    std::vector<Outboard> outboards;

    AudioSettings();

    // Where Main can go (TRK-13): the first two outputs, unless one is CV, and
    // each other stereo pair, by name. The first two go by their own names
    // while they are not a pair.
    [[nodiscard]] std::vector<StereoPair> main_output_choices() const;
    // Where Main goes: the outputs chosen, or the first two once the chosen
    // pair is gone.
    [[nodiscard]] engine::MainOutputs main_outputs() const;
    // Where the headphones can be (CUE-1): what Main could go to, and does not.
    [[nodiscard]] std::vector<StereoPair> cue_output_choices() const;
    [[nodiscard]] std::optional<engine::MainOutputs> cue_outputs() const;
    // Where the metronome goes, as Metronome::set_output() takes it: the
    // output chosen, or Main once that is gone or CV.
    [[nodiscard]] std::int32_t metronome_channel() const;

    // The calibration of the CV output `output` on this settings' device;
    // uncalibrated (offset 0, gain 1) if there is none.
    [[nodiscard]] engine::CvCalibration cv_calibration(std::string_view output) const;
    // Stores the calibration of `output` on this device, replacing an earlier
    // one. False, changing nothing, if it has no positive finite gain.
    bool set_cv_calibration(std::string_view output, const engine::CvCalibration& calibration);
    // The same for a Hardware CV in (CV-36).
    [[nodiscard]] engine::CvCalibration cv_input_calibration(std::string_view input) const;
    bool set_cv_input_calibration(std::string_view input,
                                  const engine::CvCalibration& calibration);
    // The pitch tables of `output` on this device (TUN-10), in the order they were made.
    [[nodiscard]] std::vector<engine::PitchTable> pitch_tables_of(std::string_view output) const;
    // Stores one, replacing the one of its name. False, changing nothing, if it cannot be used.
    bool set_pitch_table(std::string_view output, const engine::PitchTable& table);
    // Another name for one, and taking one away (DEV-10). Each returns why it did not work, or
    // nothing.
    std::string rename_pitch_table(std::string_view output, const std::string& from,
                                   const std::string& to);
    std::string remove_pitch_table(std::string_view output, const std::string& name);
    // The correction of this settings' device at that rate and buffer size, or the one that
    // comes nearest, whose own rate and size tell. Nothing for a device never measured.
    [[nodiscard]] std::optional<LatencyCorrection>
    latency_correction(double rate, std::uint32_t frames) const;
    // Stores one, replacing an earlier one. False, changing nothing, for one beyond
    // LatencyCorrection::max_ms, or not a number.
    bool set_latency_correction(double rate, std::uint32_t frames, double ms);
    // The CV outputs by name with their spans, this device's calibrations and pitch tables,
    // as the engine takes them (DeviceConnections::cv_outputs).
    [[nodiscard]] std::vector<engine::CvOutput> cv_outputs() const;
    // The Hardware CV ins, likewise (DeviceConnections::hardware_inputs), and the clock among them.
    [[nodiscard]] std::vector<engine::CvInput> cv_inputs() const;
    [[nodiscard]] std::optional<engine::CvClockSource> clock_source() const;
    // The Outboards with what they take at `sample_rate`. `round_trip` tells in frames how late
    // what comes in on a channel is after the outputs (LAT-6). A channel or port that the
    // settings do not have (any more) is left out.
    [[nodiscard]] std::vector<engine::Outboard>
    outboards_at(double sample_rate,
                 const std::function<std::int64_t(std::size_t input)>& round_trip) const;
    // The outputs a track may go to (TRK-20): see ChannelLayout::hardware_channels().
    [[nodiscard]] std::vector<engine::HardwareOutput> hardware_outputs() const;

    // The inputs an Audio Track may take (TRK-31), likewise.
    [[nodiscard]] std::vector<engine::HardwareInput> hardware_inputs() const;

    // Why the settings cannot be used, if they cannot.
    [[nodiscard]] std::optional<std::string> problem() const;

    friend bool operator==(const AudioSettings&, const AudioSettings&) = default;

private:
    [[nodiscard]] engine::CvCalibration calibration_of(std::string_view name, bool is_input) const;
    bool keep_calibration(std::string_view name, bool is_input,
                          const engine::CvCalibration& calibration);
};

// The settings file's text, and the settings it holds. Unknown lines are
// ignored, so a newer file still loads. Returns nullopt (and says why in
// *error, when given) if the text is not valid settings.
[[nodiscard]] std::string to_text(const AudioSettings& settings);
[[nodiscard]] std::optional<AudioSettings> audio_settings_from_text(std::string_view text,
                                                                    std::string* error = nullptr);

// Writes the file by writing a temporary file and renaming it, creating the
// directory if needed. Returns false (and says why in *error) on failure.
bool save_audio_settings(const std::filesystem::path& file, const AudioSettings& settings,
                         std::string* error = nullptr);
// Nullopt if the file is missing or invalid; *error says which, when given
// (empty for a missing file: that is not an error).
[[nodiscard]] std::optional<AudioSettings> load_audio_settings(const std::filesystem::path& file,
                                                               std::string* error = nullptr);

} // namespace evenflow::app
