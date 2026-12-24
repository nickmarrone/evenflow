// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_given.hpp>

namespace evenflow::engine {

std::int64_t CvGiven::next_change(std::int64_t from) const noexcept EVENFLOW_REALTIME
{
    std::int64_t at = from + 1;
    while (begin_ + at < end_ && values_[at] == values_[from]) {
        ++at;
    }
    // Past the end nothing is known yet: the next give() says.
    return begin_ + at;
}

void CvGiven::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    const std::int64_t frame = stretch.frame();
    if (values_ == nullptr || frame >= end_ || frame < begin_) {
        change_ = never;
        stretch.out(0, volts_ * last_);
        return;
    }
    last_ = values_[frame - begin_];
    change_ = next_change(frame - begin_);
    stretch.cut(change_ - frame);
    stretch.out(0, volts_ * last_);
}

} // namespace evenflow::engine
