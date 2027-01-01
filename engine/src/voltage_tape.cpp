// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/voltage_tape.hpp>

namespace evenflow::engine {

void VoltageTape::push(const TapedPoint& point) noexcept EVENFLOW_REALTIME
{
    if (points_->try_push(point)) {
        sent_ = point;
    } else {
        lost_.store(true, std::memory_order_relaxed);
    }
}

void VoltageTape::add(const TapedPoint& point) noexcept EVENFLOW_REALTIME
{
    if (sent_ && point.value == sent_->value) {
        if (point.frame > sent_->frame) {
            waits_ = point;
        }
        return;
    }
    if (waits_) {
        push(*waits_);
        waits_.reset();
    }
    push(point);
}

} // namespace evenflow::engine
