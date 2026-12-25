// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/cv_input_flows.hpp>

#include <cmath>

namespace evenflow::app {

bool CvInputCalibrationFlow::enter_voltage(double volts)
{
    if (!std::isfinite(volts) || step_ == Step::done) {
        return false;
    }
    const engine::CvCalibrationPoint here{.held_volts = volts, .read_volts = read_()};
    if (step_ == Step::first) {
        first_ = here;
        step_ = Step::second;
        return true;
    }
    result_ = engine::derive_cv_calibration(first_, here);
    if (result_) {
        step_ = Step::done;
    }
    return result_.has_value();
}

void CvPassesTest::hear(double volts, double now)
{
    if (left_) {
        return;
    }
    const double moved = volts - before_.value_or(volts);
    if (!before_) {
        before_ = volts;
    }
    if (!came_) {
        if (std::abs(moved) < least_volts) {
            return;
        }
        came_ = now;
    }
    if (now - *came_ <= settles_after && std::abs(moved) > std::abs(most_)) {
        most_ = moved;
    }
    if (now - *came_ >= seconds) {
        left_ = std::clamp(moved / most_, 0.0, 1.0);
    }
}

std::optional<engine::CvInputPasses> CvPassesTest::result() const noexcept
{
    if (!left_) {
        return std::nullopt;
    }
    return *left_ >= least_left ? engine::CvInputPasses::steady_voltages
                                : engine::CvInputPasses::changes_only;
}

} // namespace evenflow::app
