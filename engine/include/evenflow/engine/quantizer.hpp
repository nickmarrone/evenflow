// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Quantizer (TOOL-12): a kind of module (modulator.hpp).

#include <evenflow/engine/module_kind.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace evenflow::engine {

// Puts out the step of its scale that is nearest to its input. With a gate patched in, it takes
// a new one only as that goes on. It takes notes as well as volts, and sends either (TOOL-48).
struct Quantizer {
    // U for tune
    static constexpr ModuleWords words{"quantizer", "Quantizer", "QNT", 'U'};
    static constexpr bool runs_per_voice = true;
    static constexpr bool takes_notes = true;
    static constexpr bool sends_notes = true;
    static constexpr double max_volts = 10.0;
    static constexpr std::size_t semitones = 12;
    static constexpr int min_steps = 2;
    static constexpr int max_steps = 64;

    enum Setting : std::size_t { signal, gates, from, equal, steps, notes,
                                 tuned = notes + semitones, count };
    enum Output : std::size_t { pitch, gate_out, outputs };

    double input = 0.0; // in volts, as is the gate
    double gate = 0.0;
    int root = 0; // in semitones above C, which is 0 V
    // Off: those of the 12 semitones that are chosen, from the root up. With none chosen it is
    // as if all were. On: so many equal steps to the octave.
    bool equal_steps = false;
    int steps_per_octave = 12;
    std::array<bool, semitones> chosen{true, true, true, true, true, true,
                                       true, true, true, true, true, true};
    // In place of all of these, the pitches that the Project's tuning gives the 128 notes
    // (SCL-8). Notes it sends are those notes, for they are tuned where they are played.
    bool by_tuning = false;

    template <typename Self, typename Settings>
    static void describe(Self& quantizer, Settings& settings)
    {
        constexpr std::array<std::string_view, semitones> keys{
            "note_1", "note_2", "note_3", "note_4",  "note_5",  "note_6",
            "note_7", "note_8", "note_9", "note_10", "note_11", "note_12"};
        settings.number("input", quantizer.input, -max_volts, max_volts);
        settings.number("gate", quantizer.gate, -max_volts, max_volts);
        settings.whole("root", quantizer.root, 0, static_cast<int>(semitones) - 1);
        settings.flag("equal_steps", quantizer.equal_steps, false);
        settings.whole("steps_per_octave", quantizer.steps_per_octave, min_steps, max_steps);
        for (std::size_t n = 0; n < semitones; ++n) {
            settings.flag(keys[n], quantizer.chosen[n], true);
        }
        settings.flag("by_tuning", quantizer.by_tuning, false);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return outputs; }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t output) noexcept
    {
        return output == gate_out;
    }
    [[nodiscard]] static constexpr bool is_gate(std::size_t output) noexcept
    {
        return output == gate_out;
    }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const Quantizer&, const Quantizer&) = default;
};
void check_settings(const Quantizer& quantizer);

} // namespace evenflow::engine
