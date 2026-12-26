// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/attenuverter.hpp>

#include "cv_channel_mix.hpp"
#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <stdexcept>

namespace evenflow::engine {
namespace {

using Channel = Attenuverter::Channel;

constexpr std::array<EffectSetting, Attenuverter::channel> mix_settings{{
    {.key = "offset",
     .name = "Offset",
     .min = -Attenuverter::max_volts,
     .max = Attenuverter::max_volts,
     .unit = "V",
     .decimals = 2},
}};
constexpr std::array<EffectSetting, Channel::count> channel_settings{{
    detail::volts_input("input", "Input", Attenuverter::max_volts),
    {.key = "level", .name = "Level", .initial = 1.0, .decimals = 2, .share = true},
    {.key = "turns_over", .name = "Turns Over", .type = EffectSetting::Type::flag},
}};
constexpr auto text = detail::numbered_text<Attenuverter::max_channels>(channel_settings);
constexpr auto no_turning =
    detail::joined(mix_settings, detail::numbered(channel_settings, text));
using Table = std::remove_const_t<decltype(no_turning)>;

// The table in which the levels of these channels, a bit each, go from -1. Each is made when it
// is first asked for, and stays.
const Table& table_for(std::size_t turning)
{
    static std::array<std::atomic<const Table*>, std::size_t{1} << Attenuverter::max_channels>
        tables{};
    std::atomic<const Table*>& place = tables[turning];
    if (const Table* const made = place.load(std::memory_order_acquire)) {
        return *made;
    }
    auto table = std::make_unique<Table>(no_turning);
    for (std::size_t n = 0; n < Attenuverter::max_channels; ++n) {
        if ((turning >> n & 1U) != 0) {
            (*table)[Attenuverter::channel + n * Channel::count + Channel::by].min = -1.0;
        }
    }
    const Table* before = nullptr;
    return place.compare_exchange_strong(before, table.get(), std::memory_order_acq_rel)
               ? *table.release()
               : *before;
}

class CvAttenuverter final : public detail::CvChannelMix {
public:
    explicit CvAttenuverter(const Attenuverter& attenuverter)
        : CvChannelMix(attenuverter, {.first = Attenuverter::channel,
                                      .each = Channel::count,
                                      .offset = Attenuverter::up})
    {}

private:
    [[nodiscard]] std::pair<double, double>
    gain(const CvStretch& stretch, std::size_t input) const noexcept EVENFLOW_REALTIME override
    {
        // CV can move the switch too, so the level goes by where that is now.
        const CvReading place = stretch.in(input + Channel::by);
        const bool turns = value(stretch, input + Channel::turns).first >= 0.5;
        return turns ? std::pair(2.0 * place.from - 1.0, 2.0 * place.to - 1.0)
                     : std::pair(place.from, place.to);
    }
};

} // namespace

void check_settings(const Attenuverter& attenuverter)
{
    detail::check_for_project(attenuverter);
    if (std::ranges::any_of(attenuverter.channels, [](const Channel& channel) {
            return !channel.turns_over && channel.level < 0.0;
        })) {
        throw std::invalid_argument(
            "Project: the level of a channel that does not turn over is from 0 to 1");
    }
}

void set_modulator_setting(Attenuverter& attenuverter, std::size_t setting, double value) noexcept
{
    detail::SettingAt at(setting, &value);
    Attenuverter::describe(attenuverter, at);
    for (Channel& channel : attenuverter.channels) {
        if (!channel.turns_over) {
            channel.level = std::max(channel.level, 0.0);
        }
    }
}

std::span<const EffectSetting> Attenuverter::settings() const noexcept
{
    std::size_t turning = 0;
    for (std::size_t n = 0; n < std::min(channels.size(), max_channels); ++n) {
        turning |= channels[n].turns_over ? std::size_t{1} << n : 0U;
    }
    return std::span<const EffectSetting>(table_for(turning))
        .first(channel + channels.size() * Channel::count);
}

std::string Attenuverter::output_name(std::size_t output) const
{
    return output == mix ? "Mix" : "Out " + std::to_string(output);
}

std::unique_ptr<CvModule> Attenuverter::module(const ModuleMaking& /*making*/) const
{
    return std::make_unique<CvAttenuverter>(*this);
}

} // namespace evenflow::engine
