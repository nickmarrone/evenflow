// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The sound of a Hardware Instrument (HWD-1): what comes in on its input, times its Gain.
// Its notes are sent by the chain (chain.hpp), and its latency is the way out and in again,
// which the render graph knows.

#include <evenflow/engine/built_in_effect.hpp>

#include "device_input.hpp"

#include <cstddef>
#include <optional>

namespace evenflow::engine {

class HardwareInstrument final : public BuiltInEffect {
public:
    explicit HardwareInstrument(double sample_rate);

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings settings, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override
    {
        return heard_.sounds(from_, true);
    }
    // Closes the input for a moment: the gear cannot be emptied (HWD-12).
    void reset() noexcept EVENFLOW_REALTIME override;
    void hear_hardware(const DeviceInputs& inputs,
                       const std::optional<InputChannels>& from) noexcept
        EVENFLOW_REALTIME override
    {
        inputs_ = inputs;
        from_ = from;
    }

private:
    std::size_t ramp_frames_;
    std::size_t close_frames_;
    std::size_t closed_ = 0; // for so many frames more
    DeviceInputs inputs_{};
    std::optional<InputChannels> from_;
    HeardInput heard_;
};

} // namespace evenflow::engine
