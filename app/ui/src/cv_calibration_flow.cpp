// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/cv_calibration_flow.hpp>

#include <cmath>
#include <utility>

namespace evenflow::app {

CvCalibrationFlow::CvCalibrationFlow(double span_volts, Hold hold)
    : levels_(engine::default_cv_test_levels(span_volts)), hold_(std::move(hold))
{
    hold_(levels_.low_volts);
}

CvCalibrationFlow::~CvCalibrationFlow()
{
    if (step_ != Step::done) {
        hold_(std::nullopt);
    }
}

double CvCalibrationFlow::held_volts() const noexcept
{
    return step_ == Step::low ? levels_.low_volts : levels_.high_volts;
}

bool CvCalibrationFlow::enter_reading(double volts)
{
    if (!std::isfinite(volts) || step_ == Step::done) {
        return false;
    }
    if (step_ == Step::low) {
        low_reading_ = volts;
        step_ = Step::high;
        hold_(levels_.high_volts);
        return true;
    }
    const auto found = engine::derive_cv_calibration({levels_.low_volts, low_reading_},
                                                     {levels_.high_volts, volts});
    if (!found) {
        return false;
    }
    result_ = found;
    step_ = Step::done;
    hold_(std::nullopt);
    return true;
}

} // namespace evenflow::app
