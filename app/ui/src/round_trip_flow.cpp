// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/round_trip_flow.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

RoundTripFlow::RoundTripFlow(engine::Engine& engine, Told told)
    : engine_(engine), told_(std::move(told))
{
}

RoundTripFlow::~RoundTripFlow()
{
    cancel();
}

void RoundTripFlow::begin(std::uint32_t output, std::uint32_t input)
{
    if (step_ == Step::listening) {
        return;
    }
    output_ = output;
    input_ = input;
    measured_.clear();
    const auto trip = told_(input);
    if (!trip) {
        step_ = Step::refused;
        return;
    }
    trip_ = *trip;
    trip_.correction.reset();
    send();
}

void RoundTripFlow::send()
{
    step_ = engine_.begin_round_trip_test(output_, input_) ? Step::listening
            : measured_.empty()                            ? Step::refused
                                                           : Step::stopped;
}

void RoundTripFlow::cancel()
{
    if (step_ == Step::listening) {
        engine_.round_trip_test().cancel();
    }
    step_ = Step::before;
    measured_.clear();
}

bool RoundTripFlow::poll()
{
    using State = engine::RoundTripTest::State;
    if (step_ != Step::listening) {
        return false;
    }
    const State state = engine_.round_trip_test().state();
    if (state == State::running) {
        return false;
    }
    if (state != State::done) {
        step_ = Step::stopped;
        return true;
    }
    const auto frames = engine_.round_trip_test().frames();
    if (!frames) {
        step_ = Step::nothing;
        return true;
    }
    measured_.push_back(*frames);
    if (measured_.size() < static_cast<std::size_t>(times)) {
        send();
        return true;
    }
    std::ranges::sort(measured_);
    step_ = measured_.back() - measured_.front() <= 1 ? Step::found : Step::differs;
    return true;
}

std::int64_t RoundTripFlow::measured_frames() const noexcept
{
    return measured_.empty() ? 0 : std::int64_t{measured_[measured_.size() / 2]};
}

std::int64_t RoundTripFlow::difference_frames() const noexcept
{
    return measured_frames() - trip_.device_frames();
}

double RoundTripFlow::correction_ms() const noexcept
{
    return trip_.sample_rate > 0.0
               ? 1000.0 * static_cast<double>(difference_frames()) / trip_.sample_rate
               : 0.0;
}

} // namespace evenflow::app
