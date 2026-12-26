// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/module_kind.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <string>

namespace evenflow::engine {

// Clip Modulation (CLM-1): it puts out what the clip that its track plays has for it
// (ClipCurve), and 0 without one. Only among an Audio or MIDI Track's own Modulators. Level and
// Bias are all its settings.
struct ClipModulation {
    static constexpr ModuleWords words{"clip_modulation", "Clip Modulation",
                                      "Clip Modulation", 'C'};
    static constexpr bool has_level_and_bias = true;
    // How many a track may have.
    static constexpr std::size_t most = 8;

    template <typename Self, typename Settings>
    static void describe(Self&, Settings&)
    {
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] static constexpr std::size_t output_count() noexcept { return 1; }
    [[nodiscard]] std::string output_name(std::size_t) const { return {}; }
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return false; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t) noexcept { return false; }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const ClipModulation&, const ClipModulation&) = default;
};
inline void check_settings(const ClipModulation&) noexcept {}

} // namespace evenflow::engine
