// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/midi_note.hpp>

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::engine {

// A file of a scale or of a keyboard mapping breaks the format (SCL-2).
class TuningError : public std::runtime_error {
public:
    // `line` counts from 1.
    TuningError(std::size_t line, const std::string& what)
        : std::runtime_error("Line " + std::to_string(line) + ": " + what), line_(line)
    {
    }
    [[nodiscard]] std::size_t line() const noexcept { return line_; }

private:
    std::size_t line_;
};

// What a scale file (.scl) says: how far its degrees are above the first, which is at 0.
struct ScaleFile {
    std::string description;
    // In cents; the last is where the scale starts again, often the octave. Never empty.
    std::vector<double> cents;
    friend bool operator==(const ScaleFile&, const ScaleFile&) = default;
};
// Throws TuningError.
[[nodiscard]] ScaleFile read_scale_file(std::string_view text);

// What a keyboard mapping (.kbm) says: which key plays which degree.
struct KeyboardMapping {
    int first = 0; // the keys from here
    int last = 127; // to here are in the tuning
    int middle = 60; // the key that the first of `degrees` is for
    int reference_key = 69;
    double reference_hz = 440.0;
    int octave_degree = 0; // that the degrees start again at; 0: the scale's last
    // For as many keys, again and again; none for a key that is left out. Empty: each key
    // plays the next degree.
    std::vector<std::optional<int>> degrees{};
    friend bool operator==(const KeyboardMapping&, const KeyboardMapping&) = default;
};
[[nodiscard]] KeyboardMapping read_keyboard_mapping(std::string_view text);

// How far each of the 128 notes is from equal temperament with A at 440 Hz (SCL-1). Made off
// the audio thread, which only reads it.
class Tuning {
public:
    static constexpr double usual_reference = 440.0;
    static constexpr double least_reference = 400.0; // SCL-3
    static constexpr double most_reference = 480.0;
    static constexpr std::size_t keys = MidiNote::max_pitch + 1U;

    // Equal temperament: nothing is different.
    Tuning() = default;
    // The same with A at `reference_hz`.
    explicit Tuning(double reference_hz) noexcept;
    // With no mapping, note 60 is the first degree, at 261.626 Hz for A at 440 Hz. A mapping
    // has a reference of its own, and `reference_hz` does not count. Throws
    // std::invalid_argument for a mapping whose reference key plays no degree.
    Tuning(const ScaleFile& scale, const std::optional<KeyboardMapping>& mapping,
           double reference_hz = usual_reference);

    // Whether the key is in the tuning; others are silent (SCL-2).
    [[nodiscard]] bool plays(std::uint8_t key) const noexcept { return !silent_[key]; }
    // In semitones above the key's own pitch.
    [[nodiscard]] double offset(std::uint8_t key) const noexcept { return offsets_[key]; }
    [[nodiscard]] double frequency(std::uint8_t key) const noexcept;
    // Whether every note is as it would be without one, bit for bit.
    [[nodiscard]] bool changes_nothing() const noexcept;
    friend bool operator==(const Tuning&, const Tuning&) = default;

private:
    std::array<double, keys> offsets_{};
    std::bitset<keys> silent_;
};

// What a Project, or a MIDI Track with one of its own, is tuned by (SCL-3). The files are kept
// whole in the Project, so that it needs no other.
struct TuningSettings {
    struct File {
        std::string name; // without its ending
        std::string text;
        friend bool operator==(const File&, const File&) = default;
    };
    std::optional<File> scale{};   // none: equal temperament
    std::optional<File> mapping{}; // only with a scale
    double reference_hz = Tuning::usual_reference;

    friend bool operator==(const TuningSettings&, const TuningSettings&) = default;
};
// Null if nothing is different with it. Throws TuningError, and std::invalid_argument as
// Tuning's constructor does.
[[nodiscard]] std::shared_ptr<const Tuning> tuning_of(const TuningSettings& settings);

// Such settings with what they come to, for a Project: as cheap to copy as a pointer.
class ChosenTuning {
public:
    // Equal temperament with A at 440 Hz.
    ChosenTuning() : ChosenTuning(TuningSettings{}) {}
    // Throws what tuning_of() does, and std::invalid_argument for a reference out of its range
    // or a mapping without a scale.
    explicit ChosenTuning(TuningSettings settings);

    [[nodiscard]] const TuningSettings& settings() const noexcept { return *settings_; }
    // Null if nothing is different with it.
    [[nodiscard]] const std::shared_ptr<const Tuning>& tuning() const noexcept { return tuning_; }
    friend bool operator==(const ChosenTuning& a, const ChosenTuning& b) noexcept
    {
        return a.settings_ == b.settings_ || *a.settings_ == *b.settings_;
    }

private:
    std::shared_ptr<const TuningSettings> settings_;
    std::shared_ptr<const Tuning> tuning_;
};

} // namespace evenflow::engine
