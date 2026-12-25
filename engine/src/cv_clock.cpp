// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/cv_clock.hpp>

#include <cmath>

namespace evenflow::engine {

void CvClockGates::prepare(double sample_rate) noexcept EVENFLOW_REALTIME
{
    *this = {};
    keeps_ = HeardGate::keeps(sample_rate);
}

void CvClockGates::hear(const CvClockInputs& inputs, std::span<const float* const> channels,
                        std::uint32_t frames, MidiBuffer& messages) noexcept EVENFLOW_REALTIME
{
    const auto channel = [channels](const CvInput* input) noexcept EVENFLOW_REALTIME {
        return input != nullptr && input->channel < channels.size() ? channels[input->channel]
                                                                    : nullptr;
    };
    const CvInput* const reset = inputs.reset ? &*inputs.reset : nullptr;
    const CvInput* const run = inputs.run ? &*inputs.run : nullptr;
    const float* const clocks = channel(&inputs.clock);
    const float* const resets = channel(reset);
    const float* const runs = channel(run);
    // 1 where the gate goes on, -1 where it goes off.
    const auto change = [this](HeardGate& gate, const CvInput& input,
                               float sample) noexcept EVENFLOW_REALTIME {
        const bool was = gate.on();
        const double volts = std::isfinite(sample) ? input.volts(static_cast<double>(sample)) : 0.0;
        return static_cast<int>(gate.hear(volts, input.passes, keeps_)) - static_cast<int>(was);
    };
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        if (runs != nullptr) {
            const int moves = change(run_, *run, runs[frame]);
            if (moves != 0) {
                messages.push(frame, moves > 0 ? MidiMessage::continue_playing()
                                               : MidiMessage::stop());
            }
        }
        if (resets != nullptr && change(reset_, *reset, resets[frame]) > 0) {
            messages.push(frame, MidiMessage::start());
        }
        if (clocks != nullptr && change(clock_, inputs.clock, clocks[frame]) > 0) {
            messages.push(frame, MidiMessage::clock());
        }
    }
}

} // namespace evenflow::engine
