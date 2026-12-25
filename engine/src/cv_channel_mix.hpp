// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the Attenuverter and the VCA run as: channels that each let through a part of what goes
// into them, and Mix, the sum of those whose own output is not patched (TOOL-9). Internal.

#include "tool_settings.hpp"

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/cv_tool.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <optional>
#include <utility>

namespace evenflow::engine::detail {

class CvChannelMix : public CvToolModule {
public:
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME final
    {
        bool straight = true;
        for (std::size_t n = 0; n < channels_; ++n) {
            // Of two that move the product bends.
            straight = straight && stretch.stands(left_out(n));
            for (std::size_t setting = 1; straight && setting < layout_.each; ++setting) {
                straight = stretch.stands(input_of(n) + setting);
            }
        }
        if (straight) {
            stretch.lengthen();
        }
        const bool sums = straight && stretch.sums();
        std::pair<double, double> sum{0.0, 0.0};
        if (layout_.offset) {
            sum = value(stretch, *layout_.offset);
            if (sums) {
                sum_up(stretch, mix, *layout_.offset, 1.0);
            }
        }
        for (std::size_t n = 0; n < channels_; ++n) {
            const auto in = value(stretch, input_of(n));
            const auto by = gain(stretch, input_of(n));
            const CvReading out = stretch.in(left_out(n));
            const double from = in.first * by.first;
            const double to = in.second * by.second;
            stretch.out(output(n), from, to);
            sum.first += from * (1.0 - out.from);
            sum.second += to * (1.0 - out.to);
            if (sums) {
                sum_up(stretch, output(n), input_of(n), by.first);
                if (out.from < 1.0) {
                    sum_up(stretch, mix, input_of(n), by.first * (1.0 - out.from));
                }
            }
        }
        stretch.out(mix, sum.first, sum.second);
        stretch.rest();
    }

    // With a channel more or less, what comes after the channels moves.
    [[nodiscard]] std::optional<std::size_t>
    input_before(std::size_t input, const CvModule& previous) const noexcept
        EVENFLOW_REALTIME final
    {
        const auto& was = static_cast<const CvChannelMix&>(previous);
        if (input < left_out(0)) {
            return input < was.left_out(0) ? std::optional(input) : std::nullopt;
        }
        const std::size_t channel = input - left_out(0);
        return channel < was.channels_ ? std::optional(was.left_out(channel)) : std::nullopt;
    }

protected:
    // Where the settings of the first channel begin, the first of which is its input, and how
    // many each has; and the one that is added to Mix.
    struct Layout {
        std::size_t first = 0;
        std::size_t each = 1;
        std::optional<std::size_t> offset{};
    };

    template <MixingCvTool Kind>
    CvChannelMix(const Kind& tool, const Layout& layout)
        : CvToolModule(tool, {}, tool.channels.size()), layout_(layout),
          channels_(tool.channels.size())
    {
        static_assert(Kind::mix == mix && Kind::output(0) == output(0));
    }

    // How much a channel lets through where the stretch begins and where it ends. Its settings
    // begin at `input`.
    [[nodiscard]] virtual std::pair<double, double>
    gain(const CvStretch& stretch, std::size_t input) const noexcept EVENFLOW_REALTIME = 0;

private:
    // Mix comes first, so that each output keeps its place when channels are added.
    static constexpr std::size_t mix = 0;
    [[nodiscard]] static constexpr std::size_t output(std::size_t channel) noexcept
    {
        return channel + 1;
    }
    [[nodiscard]] std::size_t input_of(std::size_t channel) const noexcept EVENFLOW_REALTIME
    {
        return layout_.first + channel * layout_.each;
    }
    // After all settings, how far each channel is left out of Mix (MixingCvTool).
    [[nodiscard]] std::size_t left_out(std::size_t channel) const noexcept EVENFLOW_REALTIME
    {
        return input_of(channels_) + channel;
    }

    Layout layout_;
    std::size_t channels_;
};

} // namespace evenflow::engine::detail
