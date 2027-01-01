// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Logic (TOOL-13, TOOL-14) and Compare (TOOL-15), of gates and of voltages:
// kinds of module (modulator.hpp).

#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace evenflow::engine {

enum class LogicOutput : std::uint8_t { gates, cv };
inline constexpr std::array<SettingWord<LogicOutput>, 2> logic_output_words{
    {{LogicOutput::gates, "gates"}, {LogicOutput::cv, "cv"}}};

struct Logic {
    static constexpr ModuleWords words{"logic", "Logic", "LOG", 'G'};
    static constexpr bool runs_per_voice = true;
    static constexpr double max_volts = 10.0;

    enum Setting : std::size_t { one, other, kind, count };
    // The second three are the opposites of the first. As CV: the lower, the higher, and how far
    // they are apart; and the same turned over.
    enum Output : std::size_t { both, either, only_one, not_both, neither, not_only_one, outputs };

    double a = 0.0; // of its own control, in volts: 10 V are a gate that is on
    double b = 0.0;
    LogicOutput puts_out = LogicOutput::gates;

    template <typename Self, typename Settings>
    static void describe(Self& logic, Settings& settings)
    {
        settings.number("a", logic.a, -max_volts, max_volts);
        settings.number("b", logic.b, -max_volts, max_volts);
        settings.word("puts_out", logic.puts_out, logic_output_words);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return outputs; }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] constexpr bool one_way(std::size_t) const noexcept
    {
        return puts_out == LogicOutput::gates;
    }
    [[nodiscard]] constexpr bool is_gate(std::size_t) const noexcept
    {
        return puts_out == LogicOutput::gates;
    }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const Logic&, const Logic&) = default;
};
void check_settings(const Logic& logic);

struct Compare {
    static constexpr ModuleWords words{"compare", "Compare", "CMP", 'P'};
    static constexpr bool runs_per_voice = true;
    static constexpr double max_volts = 10.0;
    static constexpr double max_margin = 5.0;

    enum Setting : std::size_t { one, other, gap, count };
    enum Output : std::size_t { above, opposite, outputs };

    double a = 0.0; // in volts
    double b = 0.0; // in volts
    // The gate goes on as A rises above B, and off once it is this far below.
    double margin = 0.0; // in volts

    template <typename Self, typename Settings>
    static void describe(Self& compare, Settings& settings)
    {
        settings.number("a", compare.a, -max_volts, max_volts);
        settings.number("b", compare.b, -max_volts, max_volts);
        settings.number("margin", compare.margin, 0.0, max_margin);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return outputs; }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return true; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t) noexcept { return true; }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const Compare&, const Compare&) = default;
};
void check_settings(const Compare& compare);

} // namespace evenflow::engine
