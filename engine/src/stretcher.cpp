// SPDX-License-Identifier: AGPL-3.0-or-later

#include "spin_pause.hpp"
#include "stretch_engine.hpp"

#include <algorithm>

namespace evenflow::engine {

void Stretcher::leave_step(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    step_frames_ = frames;
    due_ = true;
    step_.store(Step::left, std::memory_order_release);
}

void Stretcher::do_step() noexcept EVENFLOW_REALTIME
{
    Step left = Step::left;
    if (step_.compare_exchange_strong(left, Step::begun, std::memory_order_acq_rel,
                                      std::memory_order_acquire)) {
        engine->push(in_left.data(), in_right.data(), step_frames_);
        step_.store(Step::none, std::memory_order_release);
    }
}

void Stretcher::finish_step() noexcept EVENFLOW_REALTIME
{
    if (!due_) {
        return;
    }
    do_step();
    while (step_.load(std::memory_order_acquire) != Step::none) {
        spin_pause();
    }
    due_ = false;
}

void Stretcher::drop_step() noexcept EVENFLOW_REALTIME
{
    Step left = Step::left;
    (void)step_.compare_exchange_strong(left, Step::none, std::memory_order_acq_rel,
                                        std::memory_order_acquire);
    while (step_.load(std::memory_order_acquire) != Step::none) {
        spin_pause();
    }
    due_ = false;
    aside_ = 0;
}

void Stretcher::put_output_aside() noexcept EVENFLOW_REALTIME
{
    aside_first_ = 0;
    aside_ = engine->pull(out_left.data(), out_right.data(),
                          std::min(engine->available(), StretchEngine::max_push));
}

std::size_t Stretcher::output_ready() noexcept EVENFLOW_REALTIME
{
    if (aside_ != 0) {
        return aside_;
    }
    finish_step();
    return engine->available();
}

Stretcher::Output Stretcher::take_output(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (aside_ != 0) {
        const Output output{.first = aside_first_, .frames = std::min(frames, aside_)};
        aside_first_ += output.frames;
        aside_ -= output.frames;
        return output;
    }
    finish_step();
    return {.first = 0,
            .frames = engine->pull(out_left.data(), out_right.data(),
                                   std::min(frames, StretchEngine::max_push))};
}

} // namespace evenflow::engine
