// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The sound of the Hardware Devices (HWD-1, HWD-4): what comes in on their input, and what an
// effect sends out. The notes of an Instrument are sent by the chain (chain.hpp), and their
// latency is the way out and in again, which the render graph knows.

#include <evenflow/engine/built_in_effect.hpp>

#include "device_input.hpp"

#include <cstddef>
#include <optional>

namespace evenflow::engine {

// What the gear sends back. It cannot be emptied, so clear() closes it for a moment (HWD-12).
class GearReturn {
public:
    explicit GearReturn(double sample_rate);

    void hear(const DeviceInputs& inputs, const std::optional<InputChannels>& from) noexcept
        EVENFLOW_REALTIME
    {
        inputs_ = inputs;
        from_ = from;
    }
    // Puts what came in over the next frames there, and tells how loud it was.
    double bring(double* left, double* right, std::size_t frames) noexcept EVENFLOW_REALTIME;
    void skip(std::size_t frames) noexcept EVENFLOW_REALTIME;
    void clear() noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool sounds() const noexcept EVENFLOW_REALTIME
    {
        return heard_.sounds(from_, true);
    }

private:
    std::size_t ramp_frames_;
    std::size_t close_frames_;
    std::size_t closed_ = 0; // for so many frames more
    DeviceInputs inputs_{};
    std::optional<InputChannels> from_;
    HeardInput heard_;
};

class HardwareInstrument final : public BuiltInEffect {
public:
    explicit HardwareInstrument(double sample_rate) : return_(sample_rate) {}

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings /*settings*/, const ModulationTime& /*time*/,
              std::size_t frames) noexcept EVENFLOW_REALTIME override
    {
        return_.skip(frames);
    }
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override
    {
        return return_.sounds();
    }
    void reset() noexcept EVENFLOW_REALTIME override { return_.clear(); }
    void hear_hardware(const HardwareSound& sound) noexcept EVENFLOW_REALTIME override
    {
        came_in_ = sound.came_in;
        return_.hear(*sound.inputs, *sound.from);
    }

private:
    GearReturn return_;
    double* came_in_ = nullptr;
};

class HardwareEffect final : public BuiltInEffect {
public:
    explicit HardwareEffect(double sample_rate) : return_(sample_rate) {}

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings /*settings*/, const ModulationTime& /*time*/,
              std::size_t frames) noexcept EVENFLOW_REALTIME override
    {
        return_.skip(frames);
    }
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override
    {
        return return_.sounds();
    }
    void reset() noexcept EVENFLOW_REALTIME override { return_.clear(); }
    void hear_hardware(const HardwareSound& sound) noexcept EVENFLOW_REALTIME override
    {
        sound_ = sound;
        return_.hear(*sound.inputs, *sound.from);
    }

private:
    GearReturn return_;
    HardwareSound sound_{};
};

} // namespace evenflow::engine
