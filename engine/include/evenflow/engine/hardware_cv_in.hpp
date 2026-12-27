// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A Hardware CV in (CV-36 to CV-40): a kind of module (modulator.hpp).

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/settings.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace evenflow::engine {

// What arrives at an input of the audio device. The Project names that; what it is, is a setting
// of the computer (DeviceConnections::hardware_inputs).
struct HardwareCvIn {
    // J for its jack
    static constexpr ModuleWords words{"hardware_cv_in", "Hardware CV In", "CVI", 'J'};
    static constexpr double max_smooth = 1.0;

    enum Setting : std::size_t { smooths, count };
    enum Output : std::size_t { signal, gate, outputs };

    double smooth_s = 0.0;
    std::string input{}; // empty while none is chosen. One that is missing reads 0 V (CV-39)

    template <typename Self, typename Settings>
    static void describe(Self& tool, Settings& settings)
    {
        settings.number("smooth_s", tool.smooth_s, 0.0, max_smooth);
        settings.text("input", tool.input);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return outputs; }
    [[nodiscard]] std::string output_name(std::size_t output) const
    {
        return output == gate ? "Gate" : "";
    }
    [[nodiscard]] static constexpr bool one_way(std::size_t output) noexcept
    {
        return output == gate;
    }
    [[nodiscard]] static constexpr bool is_gate(std::size_t output) noexcept
    {
        return output == gate;
    }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const HardwareCvIn&, const HardwareCvIn&) = default;
};
void check_settings(const HardwareCvIn& tool);

// The part of its module that the sound comes to.
class CvFromDevice {
public:
    // UI thread: the channel of the device that it hears, if there is such an input.
    [[nodiscard]] virtual std::optional<std::uint32_t> channel() const noexcept
        EVENFLOW_REALTIME = 0;
    // Before each run of the graph: `frames` samples for the frames from `now` on, read during
    // the run. Null where the device has no such channel.
    virtual void give(const float* samples, std::size_t frames, std::int64_t now) noexcept
        EVENFLOW_REALTIME = 0;

protected:
    CvFromDevice() = default;
    CvFromDevice(const CvFromDevice&) = default;
    CvFromDevice& operator=(const CvFromDevice&) = default;
    ~CvFromDevice() = default;
};

// Whether a gate is on by what arrives (CV-38, CV-40), a sample at a time.
class HeardGate {
public:
    bool hear(double volts, CvInputPasses passes, double keeps) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool on() const noexcept EVENFLOW_REALTIME { return on_; }
    // The last argument of it, at that sample rate.
    [[nodiscard]] static double keeps(double sample_rate) noexcept EVENFLOW_REALTIME;

private:
    bool on_ = false;
    double beside_ = 0.0; // what a sudden change is one from
};

} // namespace evenflow::engine
