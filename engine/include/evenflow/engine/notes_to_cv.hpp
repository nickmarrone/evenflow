// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Notes to CV (TOOL-54): a kind of module (modulator.hpp). Its setting, as the document holds
// it; it runs as a CvNotesToCv.

#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace evenflow::engine {

// Which of the notes that are held it puts out.
enum class NoteChoice : std::uint8_t { recent, lowest, highest };

inline constexpr std::array<SettingWord<NoteChoice>, 3> note_choice_words{
    {{NoteChoice::recent, "recent"}, {NoteChoice::lowest, "lowest"},
     {NoteChoice::highest, "highest"}}};

struct NotesToCv {
    // K for keys
    static constexpr ModuleWords words{"notes_to_cv", "Notes to CV", "NCV", 'K'};
    static constexpr bool takes_notes = true;
    static constexpr bool has_notes_jacks = true;
    enum Output : std::size_t { pitch, gate, velocity, random, outputs };

    NoteChoice which = NoteChoice::recent;

    template <typename Self, typename Settings>
    static void describe(Self& notes, Settings& settings)
    {
        settings.word("which", notes.which, note_choice_words);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return outputs; }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t output) noexcept
    {
        return output == gate || output == velocity;
    }
    [[nodiscard]] static constexpr bool is_gate(std::size_t output) noexcept
    {
        return output == gate;
    }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const NotesToCv&, const NotesToCv&) = default;
};

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const NotesToCv& notes);

} // namespace evenflow::engine
