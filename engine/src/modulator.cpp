// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/modulator.hpp>

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/destination_range.hpp>

#include "setting_limits.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace evenflow::engine {
namespace {

// In the order of ModulatorKind.
constexpr auto kind_words = []<std::size_t... n>(std::index_sequence<n...>) {
    return std::array{std::variant_alternative_t<n, ModulatorKind>::words...};
}(std::make_index_sequence<std::variant_size_v<ModulatorKind>>{});

const ModuleWords& words_of(const ModulatorKind& kind) noexcept
{
    return kind_words[kind.index()];
}

} // namespace

const char* modulator_kind_word(const ModulatorKind& kind) noexcept
{
    return words_of(kind).word;
}

std::optional<ModulatorKind> modulator_kind_for(std::string_view word)
{
    const auto found = std::ranges::find(kind_words, word, &ModuleWords::word);
    if (found == kind_words.end()) {
        return std::nullopt;
    }
    return [place = static_cast<std::size_t>(found - kind_words.begin())]<std::size_t... n>(
               std::index_sequence<n...>) {
        std::optional<ModulatorKind> kind;
        ((n == place ? static_cast<void>(kind.emplace(std::in_place_index<n>)) : void()), ...);
        return kind;
    }(std::make_index_sequence<kind_words.size()>{});
}

std::string modulator_kind_words()
{
    std::string all;
    for (std::size_t n = 0; n < kind_words.size(); ++n) {
        all += n == 0 ? "" : n + 1 == kind_words.size() ? " or " : ", ";
        all += "\"" + std::string(kind_words[n].word) + "\"";
    }
    return all;
}

char modulator_letter(const ModulatorKind& kind) noexcept
{
    return words_of(kind).letter;
}

const char* modulator_kind_name(const ModulatorKind& kind) noexcept
{
    return words_of(kind).name;
}

std::string modulator_stem(const ModulatorKind& kind, bool projects)
{
    return (projects ? "Project " : "") + std::string(words_of(kind).stem) + " ";
}

bool is_named_by_tag(const Modulator& modulator)
{
    const std::string number = std::to_string(modulator.tag);
    return modulator.name == modulator_stem(modulator.kind, false) + number
           || modulator.name == modulator_stem(modulator.kind, true) + number;
}

void check_settings(const Modulator& modulator)
{
    const auto limits = detail::project_limits();
    Modulator::describe(modulator, limits);
    if (modulator.name.empty()) {
        throw std::invalid_argument("Project: a Modulator has a name");
    }
    std::visit([](const auto& kind) { check_settings(kind); }, modulator.kind);
}

std::size_t output_count(const ModulatorKind& kind) noexcept
{
    return std::visit([](const auto& of) { return of.output_count(); }, kind);
}

std::optional<std::size_t> moved_setting(const ModulatorKind& from, const ModulatorKind& to,
                                         std::size_t setting)
{
    return std::visit(
        [&]<typename Kind>(const Kind& was) -> std::optional<std::size_t> {
            if constexpr (requires { was.moved_setting(was, setting); }) {
                if (const Kind* const now = std::get_if<Kind>(&to)) {
                    return was.moved_setting(*now, setting);
                }
            }
            return setting;
        },
        from);
}

std::optional<std::size_t> moved_output(const ModulatorKind& from, const ModulatorKind& to,
                                        std::size_t output)
{
    return std::visit(
        [&]<typename Kind>(const Kind& was) -> std::optional<std::size_t> {
            if constexpr (requires { was.moved_output(was, output); }) {
                if (const Kind* const now = std::get_if<Kind>(&to)) {
                    return was.moved_output(*now, output);
                }
            }
            return output;
        },
        from);
}

std::string module_output_name(const ModulatorKind& kind, std::size_t output)
{
    return std::visit([output](const auto& of) { return of.output_name(output); }, kind);
}

std::span<const EffectSetting> modulator_settings(const ModulatorKind& kind) noexcept
{
    return std::visit([](const auto& of) { return of.settings(); }, kind);
}

bool is_gate_output(const ModulatorKind& kind, std::size_t output) noexcept
{
    return std::visit([output](const auto& of) { return of.is_gate(output); }, kind);
}

std::optional<std::size_t> gate_setting(const ModulatorKind& kind) noexcept
{
    return std::visit(
        []<typename Kind>(const Kind&) -> std::optional<std::size_t> {
            if constexpr (StartedKind<Kind>) {
                return Kind::started_by();
            } else {
                return std::nullopt;
            }
        },
        kind);
}

std::optional<std::size_t> gate_velocity_setting(const ModulatorKind& kind) noexcept
{
    return std::visit(
        []<typename Kind>(const Kind&) -> std::optional<std::size_t> {
            if constexpr (StruckKind<Kind>) {
                return Kind::struck_by();
            } else {
                return std::nullopt;
            }
        },
        kind);
}

bool notes_start(const ModulatorKind& kind) noexcept
{
    return std::visit(
        []<typename Kind>(const Kind&) { return requires { requires Kind::notes_start_it; }; },
        kind);
}

double modulator_setting(const Modulator& modulator, std::size_t setting) noexcept
{
    return std::visit(
        [&]<typename Kind>(const Kind& kind) {
            if constexpr (shaped<Kind>) {
                if (setting == ModulatorSetting::level) {
                    return modulator.level;
                }
                if (setting == ModulatorSetting::bias) {
                    return modulator.bias;
                }
            }
            return setting_of(kind, setting);
        },
        modulator.kind);
}

double cv_input_of(const EffectSetting& setting, double value) noexcept
{
    return setting.volts ? value : setting.range().travel_of(value);
}

} // namespace evenflow::engine
