// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv.hpp>

#include <functional>
#include <optional>

namespace evenflow::app {

// The two-point calibration of one CV output (CV-3), as the user steps
// through it: the output is held at a low, then a high test level, and the
// user enters the voltage a meter reads at each. The output is held for as
// long as the flow lives and is not done.
class CvCalibrationFlow {
public:
    enum class Step { low, high, done };
    // Holds the output at a voltage, or with nothing ends the hold
    // (Engine::hold_cv_test_level()).
    using Hold = std::function<void(std::optional<double> volts)>;

    // Begins holding the low level of an output of the given span.
    CvCalibrationFlow(double span_volts, Hold hold);
    ~CvCalibrationFlow();

    CvCalibrationFlow(const CvCalibrationFlow&) = delete;
    CvCalibrationFlow& operator=(const CvCalibrationFlow&) = delete;
    CvCalibrationFlow(CvCalibrationFlow&&) = delete;
    CvCalibrationFlow& operator=(CvCalibrationFlow&&) = delete;

    [[nodiscard]] Step step() const noexcept { return step_; }
    // The test level of the current step, as asked of the output.
    [[nodiscard]] double held_volts() const noexcept;
    // Takes the meter's reading of the current level and goes on to the next
    // step. False, staying where it is, if no calibration can come of it: it
    // is not a finite number, or the high level reads no higher than the low.
    bool enter_reading(double volts);
    // The calibration, once done.
    [[nodiscard]] const std::optional<engine::CvCalibration>& result() const noexcept
    {
        return result_;
    }

private:
    engine::CvTestLevels levels_;
    Hold hold_;
    Step step_ = Step::low;
    double low_reading_ = 0.0;
    std::optional<engine::CvCalibration> result_;
};

} // namespace evenflow::app
