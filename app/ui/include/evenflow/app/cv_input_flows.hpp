// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv.hpp>

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

namespace evenflow::app {

// The two-point calibration of a Hardware CV in (CV-36): the user plugs in two voltages one after
// the other and types what a meter reads of each.
class CvInputCalibrationFlow {
public:
    enum class Step { first, second, done };
    // What the input reads now, in volts of its span, not calibrated.
    using Read = std::function<double()>;

    explicit CvInputCalibrationFlow(Read read) : read_(std::move(read)) {}

    [[nodiscard]] Step step() const noexcept { return step_; }
    // Takes what is there now for that voltage, and goes on. False, staying where it is, if no
    // calibration can come of it: it is no number, or a higher voltage does not read higher.
    bool enter_voltage(double volts);
    [[nodiscard]] const std::optional<engine::CvCalibration>& result() const noexcept
    {
        return result_;
    }

private:
    Read read_;
    Step step_ = Step::first;
    engine::CvCalibrationPoint first_;
    std::optional<engine::CvCalibration> result_;
};

// Finds out whether an input holds a steady voltage (CV-38): the user plugs one in, and what is
// left of it is seen a while later.
class CvPassesTest {
public:
    static constexpr double seconds = 5.0;
    // A voltage has come once it has moved by this much, and has got to where it goes this much
    // later.
    static constexpr double least_volts = 0.5;
    static constexpr double settles_after = 0.1;
    // With less left than this part of it the input passes changes only.
    static constexpr double least_left = 0.9;

    // `volts` is what the input reads now, and `now` a clock in seconds.
    void hear(double volts, double now);

    [[nodiscard]] bool has_come() const noexcept { return came_.has_value(); }
    // How much time is left, once it has come.
    [[nodiscard]] double seconds_left(double now) const noexcept
    {
        return came_ ? std::max(0.0, *came_ + seconds - now) : seconds;
    }
    // From 0 to 1, once done.
    [[nodiscard]] std::optional<double> left() const noexcept { return left_; }
    [[nodiscard]] std::optional<engine::CvInputPasses> result() const noexcept;

private:
    std::optional<double> before_; // what it read with nothing plugged in
    std::optional<double> came_;   // when
    double most_ = 0.0;
    std::optional<double> left_;
};

} // namespace evenflow::app
