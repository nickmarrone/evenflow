// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Notes to CV (TOOL-54): a kind of module (modulator.hpp). Its setting, as the document holds
// it; it runs as a CvNotesToCv.

#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstdint>

namespace evenflow::engine {

// Which of the notes that are held it puts out.
enum class NoteChoice : std::uint8_t { recent, lowest, highest };

inline constexpr std::array<SettingWord<NoteChoice>, 3> note_choice_words{
    {{NoteChoice::recent, "recent"}, {NoteChoice::lowest, "lowest"},
     {NoteChoice::highest, "highest"}}};

struct NotesToCv {
    NoteChoice which = NoteChoice::recent;

    template <typename Self, typename Settings>
    static void describe(Self& notes, Settings& settings)
    {
        settings.word("which", notes.which, note_choice_words);
    }

    friend bool operator==(const NotesToCv&, const NotesToCv&) = default;
};

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const NotesToCv& notes);

} // namespace evenflow::engine
