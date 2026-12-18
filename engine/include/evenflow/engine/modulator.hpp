// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What every Modulator has, whatever its kind (MOD-17, MOD-19, MOD-20): a name, a
// colour, an on/off switch, Level and Bias, and the settings that are its
// Destinations.

#include <evenflow/engine/colour.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>

namespace evenflow::engine {

// A Modulator's stable identity, unique across the Project like every other id,
// so a Source can name it wherever it lives: on a track, Main included, or on the
// Project. Moving it to another owner keeps it (MOD-18).
enum class ModulatorId : std::uint64_t {};

// What a Modulator is. The LFO is the only kind so far.
using ModulatorKind = std::variant<Lfo>;

struct Modulator {
    ModulatorId id{};
    // Never empty once it is in a Project, which names a new one "LFO 1", "LFO 2",
    // ... by the first number its owner has not given another.
    std::string name{};
    // Empty: its owner's colour, as a clip's is (AUD-45).
    std::optional<Colour> colour{};
    // Switched off, its Amounts fade away and add nothing (MOD-17). It goes on
    // running all the same, so that it comes back where it would have been.
    bool on = true;
    // MOD-20, LFO-6: what the output is multiplied by, from 0 to 1, and then
    // shifted by, from -1 to +1; it goes no further than its ends.
    double level = 1.0;
    double bias = 0.0;
    ModulatorKind kind{};

    // What the file holds of it besides its id, its kind and its colour.
    template <typename Self, typename Settings>
    static void describe(Self& modulator, Settings& settings)
    {
        settings.text("name", modulator.name);
        settings.flag("on", modulator.on, true);
        settings.number("level", modulator.level, 0.0, 1.0);
        settings.number("bias", modulator.bias, -1.0, 1.0);
    }

    [[nodiscard]] const Lfo* lfo() const noexcept { return std::get_if<Lfo>(&kind); }
    [[nodiscard]] Lfo* lfo() noexcept { return std::get_if<Lfo>(&kind); }

    // Whether its output is from 0 to 1 rather than from -1 to +1 (MOD-20). Every
    // kind so far is bipolar.
    [[nodiscard]] constexpr bool unipolar() const noexcept { return false; }

    friend bool operator==(const Modulator&, const Modulator&) = default;
};

// The word for its kind in the file, and the name a new one is given a number
// after: "lfo" and "LFO".
[[nodiscard]] const char* modulator_kind_word(const ModulatorKind& kind) noexcept;
[[nodiscard]] const char* modulator_kind_name(const ModulatorKind& kind) noexcept;
// What a new one's name starts with, before its number: "LFO ", or for the
// Project's own "Project LFO ".
[[nodiscard]] std::string modulator_stem(const ModulatorKind& kind, bool projects);

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const Modulator& modulator);

// The places of a Modulator's settings that are Destinations (MOD-19): Level and
// Bias, which every one has, and then its kind's. The LFO's x10 switch is not one:
// it is a range of the Rate control, not something the output does.
struct ModulatorSetting {
    static constexpr std::size_t level = 0;
    static constexpr std::size_t bias = 1;
};
struct LfoSetting {
    static constexpr std::size_t waveform = 2;
    static constexpr std::size_t rate = 3;
    static constexpr std::size_t synced = 4;
    static constexpr std::size_t cycle = 5;
    static constexpr std::size_t phase = 6;
    static constexpr std::size_t shape = 7;
    static constexpr std::size_t steps = 8; // its place in "Off", "2", ... "24"
    static constexpr std::size_t jitter = 9;
    static constexpr std::size_t smooth = 10;
    static constexpr std::size_t hold = 11;
    static constexpr std::size_t count = 12;
};

// Those of a Modulator of this kind, in their order; their values are numbers, as
// an effect's are (EffectSetting).
[[nodiscard]] std::span<const EffectSetting> modulator_settings(const ModulatorKind& kind) noexcept;
// The value of one, as modulation has it.
[[nodiscard]] double modulator_setting(const Modulator& modulator, std::size_t setting) noexcept;
// Sets one of an LFO's own settings from such a value: a list or a switch to its
// nearest step. Level and Bias are the Modulator's.
void set_lfo_setting(Lfo& lfo, std::size_t setting, double value) noexcept EVENFLOW_REALTIME;

} // namespace evenflow::engine
