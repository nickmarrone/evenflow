// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A Hardware CV out in the patch (TOOL-34): a kind of module (modulator.hpp).

#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/settings.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace evenflow::engine {

// Sends what is patched to it out of the audio device, volt for volt, as far as the output goes
// (CV-4). It adds to what else goes there (CV-20). The Project names the output; what that is,
// is a setting of the computer (DeviceConnections::cv_outputs).
struct HardwareCvOut {
    static constexpr ModuleWords words{"hardware_cv_out", "Hardware CV Out", "CVO", 'O'};
    static constexpr double max_volts = 10.0;

    enum Setting : std::size_t { signal, count };

    double volts = 0.0; // and what is patched there on top
    std::string output{}; // empty while none is chosen; one that is missing sends nothing

    template <typename Self, typename Settings>
    static void describe(Self& tool, Settings& settings)
    {
        settings.number("volts", tool.volts, -max_volts, max_volts);
        settings.text("output", tool.output);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    // The voltage again, for the Scope and for what else is to have it.
    [[nodiscard]] std::size_t output_count() const noexcept { return 1; }
    [[nodiscard]] std::string output_name(std::size_t) const { return {}; }
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return false; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t) noexcept { return false; }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const HardwareCvOut&, const HardwareCvOut&) = default;
};
void check_settings(const HardwareCvOut& tool);

} // namespace evenflow::engine
