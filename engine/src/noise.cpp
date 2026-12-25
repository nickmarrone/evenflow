// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/noise.hpp>

#include <evenflow/engine/lfo.hpp>

#include "setting_limits.hpp"
#include "tool_settings.hpp"

#include <array>

namespace evenflow::engine {
namespace {

constexpr std::array<CvRange, 1> ranges{cv_bipolar};

class CvNoise final : public CvModule {
public:
    explicit CvNoise(std::uint64_t seed) : seed_(seed) {}

    [[nodiscard]] CvPorts ports() const noexcept override
    {
        return {.outputs = ranges, .every_frame = true};
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        place_ = stretch.time().starts ? 0
                                       : place_ + static_cast<std::uint64_t>(stretch.elapsed());
        stretch.cut(1);
        stretch.out(0, cv_bipolar.high * random_value(seed_, place_));
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        place_ = static_cast<const CvNoise&>(previous).place_;
    }

private:
    std::uint64_t seed_;
    std::uint64_t place_ = 0; // in frames since the start
};

} // namespace

void check_settings(const Noise& noise)
{
    detail::check_for_project(noise);
}

std::unique_ptr<CvModule> Noise::module(std::uint64_t seed) const
{
    return std::make_unique<CvNoise>(detail::seed_for(seed, sequence));
}

} // namespace evenflow::engine
