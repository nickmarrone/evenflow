// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <array>
#include <evenflow/engine/pitch_table.hpp>

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::engine {

// The voltage a CV output produces at digital full scale unless the user says
// otherwise (CV-2; proposed).
inline constexpr double default_cv_span_volts = 10.0;

// The two-point calibration of one CV output (CV-3): what it really produces
// is `offset_volts + gain * asked`, where `asked` is the voltage the engine
// commands as if the output were perfect. The default is an output that is
// already right. DeviceConnections::cv_outputs takes it; the render graph asks for
// `(requested - offset_volts) / gain` so that the requested voltage comes out.
struct CvCalibration {
    double offset_volts = 0.0;
    double gain = 1.0;

    friend bool operator==(const CvCalibration&, const CvCalibration&) = default;
};

// One calibration point: the voltage the output was held at, and the voltage
// the user's meter read.
struct CvCalibrationPoint {
    double held_volts = 0.0;
    double read_volts = 0.0;
};

// The low and high test levels for an output of the given span (CV-3): 0 V
// and the lesser of +5 V and 90 % of the span (proposed).
struct CvTestLevels {
    double low_volts = 0.0;
    double high_volts = 5.0;
};
[[nodiscard]] inline CvTestLevels default_cv_test_levels(double span_volts) noexcept
{
    return {0.0, std::fmin(5.0, 0.9 * span_volts)};
}

// True if the calibration can be applied: a finite offset and a positive,
// finite gain.
[[nodiscard]] inline bool is_valid(const CvCalibration& c) noexcept
{
    return std::isfinite(c.offset_volts) && std::isfinite(c.gain) && c.gain > 0.0;
}

// The offset and gain that two readings give: the line through (held, read).
// Nothing if the held levels are the same, a value is not a finite number, or
// the line does not rise (a zero or negative gain cannot be corrected for).
[[nodiscard]] inline std::optional<CvCalibration> derive_cv_calibration(
    CvCalibrationPoint low, CvCalibrationPoint high) noexcept
{
    if (low.held_volts == high.held_volts) {
        return std::nullopt;
    }
    const double gain = (high.read_volts - low.read_volts) / (high.held_volts - low.held_volts);
    const CvCalibration result{.offset_volts = low.read_volts - gain * low.held_volts,
                               .gain = gain};
    if (!is_valid(result)) {
        return std::nullopt;
    }
    return result;
}

// An output channel of the audio device that the user marked as a CV output
// (CV-1): its name, which Projects refer to it by (CV-3), the channel number
// counted from 0, and its span (CV-2). These are device settings: they belong
// to the user's settings, never to a Project (PRJ-5), and the app hands them
// to the engine with DeviceConnections::cv_outputs.
struct CvOutput {
    CvOutput() = default;
    CvOutput(std::string name_, std::uint32_t channel_,
             double span_volts_ = default_cv_span_volts, CvCalibration calibration_ = {},
             std::optional<double> test_volts_ = std::nullopt)
        : name(std::move(name_)),
          channel(channel_),
          span_volts(span_volts_),
          calibration(calibration_),
          test_volts(test_volts_)
    {
    }

    std::string name;
    std::uint32_t channel = 0;
    double span_volts = default_cv_span_volts;
    CvCalibration calibration;
    // While set, the output is held at this raw voltage (calibration not
    // applied) for the calibration flow, whatever the Project asks (CV-3). Not
    // a setting: Engine::hold_cv_test_level() sets it.
    std::optional<double> test_volts;
    // Those made for it, each with a name of its own (TUN-10).
    std::vector<PitchTable> pitch_tables;

    friend bool operator==(const CvOutput&, const CvOutput&) = default;
};

// What an input channel lets through (CV-38): one that is coupled for sound loses a steady
// voltage in a moment.
enum class CvInputPasses : std::uint8_t { steady_voltages, changes_only };

// An input channel that the user marked as a Hardware CV in (CV-36), likewise. Its calibration
// says what is read of a voltage: `offset_volts + gain * volts`, in volts of the span.
struct CvInput {
    std::string name;
    std::uint32_t channel = 0;
    double span_volts = default_cv_span_volts;
    CvCalibration calibration{};
    CvInputPasses passes = CvInputPasses::steady_voltages;

    // The voltage that a sample stands for.
    [[nodiscard]] double volts(double sample) const noexcept
    {
        return (sample * span_volts - calibration.offset_volts) / calibration.gain;
    }

    friend bool operator==(const CvInput&, const CvInput&) = default;
};

// The clock of a modular as what the transport follows (SYNC-17, SYNC-18), by the names of
// Hardware CV ins. A device setting too.
struct CvClockSource {
    static constexpr std::array<int, 7> pulse_choices{1, 2, 4, 8, 12, 24, 48};

    std::string clock;
    int pulses = 4;    // to the quarter note, one of those
    std::string reset{}; // empty for none, like the next
    std::string run{};
    // Without a `run`: whether the first pulse after a silence starts the transport.
    bool starts = false;
    // As much later than they come do its pulses count, or with a minus earlier (SYNC-3).
    double offset_ms = 0.0;

    friend bool operator==(const CvClockSource&, const CvClockSource&) = default;
};

} // namespace evenflow::engine
