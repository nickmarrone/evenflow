// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/hardware_cv_in.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSetting, HardwareCvIn::count> input_settings{{
    detail::time_setting("smooth_s", "Smooth", HardwareCvIn::max_smooth),
}};

// What leaks away of a held voltage in this time is no change of it.
constexpr double sudden_seconds = 0.002;

class CvHardwareIn final : public detail::CvKindModule, public CvFromDevice {
public:
    CvHardwareIn(const HardwareCvIn& tool, const std::vector<CvInput>* device_inputs)
        : CvKindModule(tool)
    {
        if (device_inputs == nullptr) {
            return;
        }
        const auto input = std::ranges::find(*device_inputs, tool.input, &CvInput::name);
        if (input != device_inputs->end()) {
            input_ = *input;
        }
    }

    [[nodiscard]] std::optional<std::uint32_t> channel() const noexcept
        EVENFLOW_REALTIME override
    {
        return input_ ? std::optional(input_->channel) : std::nullopt;
    }
    void prepare(double sample_rate, std::size_t /*max_frames*/) override
    {
        sample_rate_ = sample_rate;
        keeps_ = HeardGate::keeps(sample_rate);
    }
    void give(const float* samples, std::size_t frames, std::int64_t now) noexcept
        EVENFLOW_REALTIME override
    {
        samples_ = input_ ? samples : nullptr;
        begin_ = now;
        end_ = now + static_cast<std::int64_t>(frames);
    }

    [[nodiscard]] CvLinks links() noexcept override { return {.from_device = this}; }
    [[nodiscard]] CvPorts ports() const noexcept override
    {
        CvPorts ports = CvKindModule::ports();
        ports.every_frame = true;
        return ports;
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        const std::int64_t frame = stretch.frame();
        const bool given = samples_ != nullptr && frame >= begin_ && frame < end_;
        const auto sample = given ? static_cast<double>(samples_[frame - begin_]) : 0.0;
        const double volts = given && std::isfinite(sample) ? input_->volts(sample) : 0.0;
        if (stretch.elapsed() > 0 || !heard_) {
            heard_ = true;
            const double seconds = value(stretch, HardwareCvIn::smooths).first;
            // As long as it takes to come within a hundredth.
            constexpr double hundredth = 4.605170185988091;
            const double way =
                seconds > 0.0 ? 1.0 - std::exp(-hundredth / (seconds * sample_rate_)) : 1.0;
            smooth_ += (volts - smooth_) * way;
            (void)gate_.hear(volts, input_ ? input_->passes : CvInputPasses::steady_voltages,
                             keeps_);
        }
        stretch.cut(1);
        stretch.out(HardwareCvIn::signal, smooth_);
        stretch.out(HardwareCvIn::gate, gate_.on() ? cv_gate_volts : 0.0);
        if (!input_ && smooth_ == 0.0 && !gate_.on()) {
            stretch.rest(); // nothing comes
        }
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        const auto& was = static_cast<const CvHardwareIn&>(previous);
        heard_ = was.heard_;
        smooth_ = was.smooth_;
        gate_ = was.gate_;
    }

private:
    std::optional<CvInput> input_;
    double sample_rate_ = 48000.0;
    double keeps_ = 0.99;
    const float* samples_ = nullptr;
    std::int64_t begin_ = 0;
    std::int64_t end_ = 0;
    bool heard_ = false;
    double smooth_ = 0.0;
    HeardGate gate_;
};

} // namespace

double HeardGate::keeps(double sample_rate) noexcept EVENFLOW_REALTIME
{
    return std::exp(-1.0 / (sudden_seconds * sample_rate));
}

bool HeardGate::hear(double volts, CvInputPasses passes, double keeps) noexcept EVENFLOW_REALTIME
{
    if (passes == CvInputPasses::steady_voltages) {
        on_ = on_ ? volts >= cv_gate_off_below : volts > cv_gate_on_above;
        beside_ = volts;
        return on_;
    }
    // Beside it goes what it was a moment ago: the highest of late while the gate is on, and the
    // lowest while it is off. So also a gate shorter than that is heard to end.
    const double follows = volts + (beside_ - volts) * keeps;
    beside_ = on_ ? std::max(volts, follows) : std::min(volts, follows);
    const double change = volts - beside_;
    if (on_ ? change < -cv_gate_on_above : change > cv_gate_on_above) {
        on_ = !on_;
        beside_ = volts;
    }
    return on_;
}

void check_settings(const HardwareCvIn& tool)
{
    detail::check_for_project(tool);
}

std::span<const EffectSetting> HardwareCvIn::settings() const noexcept
{
    return input_settings;
}

std::unique_ptr<CvModule> HardwareCvIn::module(const ModuleMaking& making) const
{
    return std::make_unique<CvHardwareIn>(*this, making.device_inputs);
}

} // namespace evenflow::engine
