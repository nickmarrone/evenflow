// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/vca.hpp>

#include "setting_limits.hpp"
#include "tool_settings.hpp"

#include <algorithm>
#include <cmath>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSettingChoice, vca_response_words.size()> response_choices{{
    {.word = "linear", .name = "Linear"},
    {.word = "exponential", .name = "Exponential"},
    {.word = "logarithmic", .name = "Logarithmic"},
}};

constexpr std::array<EffectSetting, Mixer::Channel::count> channel_settings{{
    detail::volts_input("input", "Input", Vca::max_volts),
    {.key = "open", .name = "Level", .initial = 1.0, .decimals = 2},
    detail::volts_input("level_cv", "Level CV", Vca::max_volts),
    {.key = "amount", .name = "Amount", .min = -1.0, .initial = 1.0, .decimals = 2},
    {.key = "response",
     .name = "Response",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(response_choices.size() - 1),
     .choices = response_choices},
    {.key = "add_to_next",
     .name = "Add to Next",
     .type = EffectSetting::Type::flag,
     .initial = 1.0},
}};
// That of the VCA alone starts closed.
constexpr auto vca_settings = [] {
    std::array<EffectSetting, Vca::count> all{};
    std::ranges::copy_n(channel_settings.begin(), Vca::count, all.begin());
    all[Vca::opened].initial = 0.0;
    return all;
}();
constexpr auto mixer_text = detail::numbered_text<Mixer::max_channels>(channel_settings);
constexpr auto mixer_settings = detail::numbered(channel_settings, mixer_text);

double evenly_in_decibels(double level) noexcept EVENFLOW_REALTIME
{
    return level > 0.0 ? std::pow(10.0, Vca::range_db / 20.0 * (level - 1.0)) : 0.0;
}

double let_through(double level, double response) noexcept EVENFLOW_REALTIME
{
    if (level <= 0.0 || level >= 1.0) {
        return level <= 0.0 ? 0.0 : 1.0;
    }
    switch (static_cast<VcaResponse>(response)) {
    case VcaResponse::exponential: return evenly_in_decibels(level);
    case VcaResponse::logarithmic: return 1.0 - evenly_in_decibels(1.0 - level);
    case VcaResponse::linear: break;
    }
    return level;
}

// One VCA, or those of a Mixer.
class CvVcas final : public detail::CvToolModule {
public:
    explicit CvVcas(const Vca& vca) : CvToolModule(vca), channels_(1), each_(Vca::count) {}
    explicit CvVcas(const Mixer& mixer)
        : CvToolModule(mixer), channels_(mixer.channels.size()), each_(Mixer::Channel::count)
    {}

    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        bool straight = true;
        for (std::size_t n = 0; n < channels_; ++n) {
            // Of two that move the product bends.
            for (std::size_t setting = Vca::opened; setting < Vca::count; ++setting) {
                straight = straight && stretch.stands(n * each_ + setting);
            }
        }
        if (straight) {
            stretch.lengthen();
        }
        if (straight && stretch.sums()) {
            tell_sums(stretch);
        }
        CvReading sum;
        for (std::size_t n = 0; n < channels_; ++n) {
            const auto of = [&](std::size_t setting) noexcept EVENFLOW_REALTIME {
                return value(stretch, n * each_ + setting);
            };
            const auto in = of(Vca::signal);
            const auto level = of(Vca::opened);
            const auto cv = of(Vca::cv);
            const auto amount = of(Vca::by);
            const double response = of(Vca::curve).first;
            const auto put = [&](double volts, double at, double by, double much)
                                 noexcept EVENFLOW_REALTIME {
                return volts * let_through(at + much * by / Vca::max_volts, response);
            };
            sum.from += put(in.first, level.first, cv.first, amount.first);
            sum.to += put(in.second, level.second, cv.second, amount.second);
            stretch.out(n, sum.from, sum.to);
            if (each_ == Vca::count || of(Mixer::Channel::add).first < 0.5) {
                sum = {};
            }
        }
        stretch.rest();
    }

private:
    // While no level moves, each output adds up the inputs before it, back to the last output
    // that was not to go on into the next.
    void tell_sums(CvStretch& stretch) const noexcept EVENFLOW_REALTIME
    {
        std::size_t first = 0;
        for (std::size_t n = 0; n < channels_; ++n) {
            for (std::size_t channel = first; channel <= n; ++channel) {
                const auto of = [&](std::size_t setting) noexcept EVENFLOW_REALTIME {
                    return value(stretch, channel * each_ + setting).first;
                };
                sum_up(stretch, n, channel * each_ + Vca::signal,
                       let_through(of(Vca::opened) + of(Vca::by) * of(Vca::cv) / Vca::max_volts,
                                   of(Vca::curve)));
            }
            if (each_ == Vca::count
                || value(stretch, n * each_ + Mixer::Channel::add).first < 0.5) {
                first = n + 1;
            }
        }
    }

    std::size_t channels_;
    std::size_t each_; // how many settings a channel has
};

} // namespace

void check_settings(const Vca& vca)
{
    detail::check_for_project(vca);
}

void check_settings(const Mixer& mixer)
{
    detail::check_for_project(mixer);
}

std::span<const EffectSetting> Vca::settings() const noexcept
{
    return vca_settings;
}

std::unique_ptr<CvModule> Vca::module(std::uint64_t /*seed*/) const
{
    return std::make_unique<CvVcas>(*this);
}

std::span<const EffectSetting> Mixer::settings() const noexcept
{
    return std::span<const EffectSetting>(mixer_settings).first(channels.size() * Channel::count);
}

std::string Mixer::output_name(std::size_t output) const
{
    return "Out " + std::to_string(output + 1);
}

std::unique_ptr<CvModule> Mixer::module(std::uint64_t /*seed*/) const
{
    return std::make_unique<CvVcas>(*this);
}

} // namespace evenflow::engine
