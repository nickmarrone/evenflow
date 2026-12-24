// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/oscillator_link.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::engine {

bool OscillatorLink::begin(std::vector<CvOutput> outputs, std::uint32_t input)
{
    if (state_.load(std::memory_order_acquire) != State::idle || outputs.size() > max_outputs) {
        return false;
    }
    outputs_ = std::move(outputs);
    for (std::size_t n = 0; n < outputs_.size(); ++n) {
        held_[n].channel = outputs_[n].channel;
        held_[n].sample.store(0.0f, std::memory_order_relaxed);
        (void)set(n, 0.0);
    }
    count_ = outputs_.size();
    input_ = input;
    if (!heard_) {
        heard_ = std::make_unique<Heard>();
    }
    while (heard_->try_pop()) {
    }
    lost_.store(false, std::memory_order_relaxed);
    state_.store(State::running, std::memory_order_release);
    return true;
}

bool OscillatorLink::set(std::size_t output, double volts) noexcept
{
    const CvOutput& to = outputs_[output];
    const double asked = (volts - to.calibration.offset_volts) / to.calibration.gain;
    if (!(std::abs(asked) <= to.span_volts)) {
        return false;
    }
    held_[output].sample.store(static_cast<float>(asked / to.span_volts),
                               std::memory_order_relaxed);
    return true;
}

void OscillatorLink::end() noexcept
{
    State running = State::running;
    state_.compare_exchange_strong(running, State::ending, std::memory_order_acq_rel);
}

bool OscillatorLink::take(std::vector<float>& heard)
{
    while (const auto sample = heard_->try_pop()) {
        heard.push_back(*sample);
    }
    return !lost_.exchange(false, std::memory_order_relaxed);
}

void OscillatorLink::reset() noexcept
{
    state_.store(State::idle, std::memory_order_release);
}

void OscillatorLink::process(const AudioBlock& block, bool stops) noexcept EVENFLOW_REALTIME
{
    const State state = state_.load(std::memory_order_acquire);
    if (state == State::idle) {
        return;
    }
    if (state == State::ending || stops) {
        state_.store(State::idle, std::memory_order_release);
        return;
    }
    for (std::size_t n = 0; n < count_; ++n) {
        const Held& held = held_[n];
        if (held.channel < block.outputs.size()) {
            std::fill_n(block.outputs[held.channel], block.frames,
                        held.sample.load(std::memory_order_relaxed));
        }
    }
    if (input_ < block.inputs.size() && block.inputs[input_] != nullptr) {
        const float* const input = block.inputs[input_];
        for (std::size_t n = 0; n < block.frames; ++n) {
            if (!heard_->try_push(input[n])) {
                lost_.store(true, std::memory_order_relaxed);
                break;
            }
        }
    }
}

} // namespace evenflow::engine
