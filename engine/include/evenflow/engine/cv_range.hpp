// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstdint>

namespace evenflow::engine {

// The range of an output (TOOL-43), in volts.
struct CvRange {
    double low = -5.0;
    double high = 5.0;

    [[nodiscard]] constexpr bool unipolar() const noexcept { return low >= 0.0; }
    friend bool operator==(const CvRange&, const CvRange&) = default;
};
inline constexpr CvRange cv_unipolar{.low = 0.0, .high = 10.0};
inline constexpr CvRange cv_bipolar{.low = -5.0, .high = 5.0};

// What the user can choose for it (TOOL-43).
enum class OutputRange : std::uint8_t { usual, up_5, up_8, up_10, either_5, either_10 };
inline constexpr std::array<SettingWord<OutputRange>, 6> output_range_words{
    {{OutputRange::usual, "usual"},
     {OutputRange::up_5, "0_5"},
     {OutputRange::up_8, "0_8"},
     {OutputRange::up_10, "0_10"},
     {OutputRange::either_5, "-5_5"},
     {OutputRange::either_10, "-10_10"}}};

[[nodiscard]] constexpr CvRange range_for(OutputRange chosen, CvRange usual) noexcept
{
    switch (chosen) {
    case OutputRange::up_5: return {.low = 0.0, .high = 5.0};
    case OutputRange::up_8: return {.low = 0.0, .high = 8.0};
    case OutputRange::up_10: return cv_unipolar;
    case OutputRange::either_5: return cv_bipolar;
    case OutputRange::either_10: return {.low = -10.0, .high = 10.0};
    case OutputRange::usual: break;
    }
    return usual;
}

} // namespace evenflow::engine
