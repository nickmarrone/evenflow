// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/attenuverter.hpp>

#include "setting_limits.hpp"
#include "tool_settings.hpp"

namespace evenflow::engine {
namespace {

enum Input : std::size_t { signal, level, offset, count }; // of each channel

constexpr std::array<EffectSetting, count> channel_settings{{
    detail::volts_input("input", "Input", Attenuverter::max_volts),
    {.key = "level", .name = "Level", .min = -1.0, .initial = 1.0, .decimals = 2},
    {.key = "offset",
     .name = "Offset",
     .min = -Attenuverter::max_volts,
     .max = Attenuverter::max_volts,
     .unit = "V",
     .decimals = 2},
}};
constexpr auto text = detail::numbered_text<Attenuverter::max_channels>(channel_settings);
constexpr auto all_settings = detail::numbered(channel_settings, text);

class CvAttenuverter final : public detail::CvToolModule {
public:
    explicit CvAttenuverter(const Attenuverter& attenuverter)
        : CvToolModule(attenuverter), channels_(attenuverter.channels.size())
    {}

    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        bool straight = true;
        for (std::size_t n = 0; n < channels_; ++n) {
            // Of two that move the product bends.
            straight = straight && stretch.stands(n * count + level);
        }
        if (straight) {
            stretch.lengthen();
        }
        CvReading sum;
        for (std::size_t n = 0; n < channels_; ++n) {
            const auto in = value(stretch, n * count + signal);
            const auto by = value(stretch, n * count + level);
            const auto up = value(stretch, n * count + offset);
            const double from = in.first * by.first + up.first;
            const double to = in.second * by.second + up.second;
            stretch.out(Attenuverter::output(n), from, to);
            sum.from += from;
            sum.to += to;
        }
        stretch.out(Attenuverter::mix, sum.from, sum.to);
        stretch.rest();
        if (straight && stretch.sums()) {
            for (std::size_t n = 0; n < channels_; ++n) {
                const double by = value(stretch, n * count + level).first;
                for (const std::size_t output :
                     {Attenuverter::output(n), std::size_t{Attenuverter::mix}}) {
                    sum_up(stretch, output, n * count + signal, by);
                    sum_up(stretch, output, n * count + offset, 1.0);
                }
            }
        }
    }

private:
    std::size_t channels_;
};

} // namespace

void check_settings(const Attenuverter& attenuverter)
{
    detail::check_for_project(attenuverter);
}

std::span<const EffectSetting> Attenuverter::settings() const noexcept
{
    return std::span<const EffectSetting>(all_settings).first(channels.size() * count);
}

std::string Attenuverter::output_name(std::size_t output) const
{
    return output == mix ? "Mix" : "Out " + std::to_string(output);
}

std::unique_ptr<CvModule> Attenuverter::module(std::uint64_t /*seed*/) const
{
    return std::make_unique<CvAttenuverter>(*this);
}

} // namespace evenflow::engine
