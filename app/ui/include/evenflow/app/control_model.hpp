// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace evenflow::app {

// What a continuous control controls: its range, default and unit.
struct ControlSpec {
    enum class Curve : std::uint8_t {
        linear,
        logarithmic, // min > 0, even in ratio
        cubic,       // min + (max - min) * travel^3
        centred_cubic, // the same both ways from the middle
    };

    double min = 0.0;
    double max = 1.0;
    double default_value = 0.0;
    // Shown after the value, such as "Hz", "dB" or "%". Empty for none.
    std::string unit;
    // Digits after the decimal point when shown.
    int decimals = 2;
    // What the lowest value is called, such as "-inf" for a fader whose bottom
    // is silence; empty for the number. It is shown in place of the number
    // (with the unit) and accepted when typed.
    std::string min_text{};
    // The value is a MIDI note, shown by its name ("C4") and typed as that or
    // as its number.
    bool notes = false;
    // How the length of the slider maps to its value, matching the setting's
    // modulation travel.
    Curve curve = Curve::linear;
    // How much one sample is, of a time that may be typed as so many too, such as "96 samples";
    // 0 for none.
    double per_sample = 0.0;
    // A share: 1 is shown, and typed, as 100 %.
    bool share = false;
};

// The behaviour every continuous control shares (UI-21): a value within a
// range, a typed value (with the unit and an SI prefix optional), reset to the
// default, and a text showing the value and unit. It has no GUI, so the
// conventions are tested without a window; the widgets only present it.
class ControlModel {
public:
    // The default is clamped into the range.
    explicit ControlModel(ControlSpec spec);

    [[nodiscard]] const ControlSpec& spec() const noexcept { return spec_; }
    [[nodiscard]] double value() const noexcept { return value_; }
    [[nodiscard]] bool is_default() const noexcept { return value_ == spec_.default_value; }

    // Clamps into the range. NaN is ignored.
    void set_value(double value) noexcept;

    // Sets the value from what the user typed, such as "440", "1.5k", "2 kHz"
    // or "-6 dB". A prefix (k, M, m, u) scales the number; the unit, if typed,
    // must be the control's own (any case). Out of range values are clamped.
    // Returns false and changes nothing if the text is not a value.
    bool set_text(std::string_view text);

    void reset() noexcept { value_ = spec_.default_value; }

    // The value as shown while the control moves: "1000.0 Hz", "50%".
    [[nodiscard]] std::string display() const { return display(value_); }
    [[nodiscard]] std::string display(double value) const;

private:
    ControlSpec spec_;
    double value_;
};

} // namespace evenflow::app
