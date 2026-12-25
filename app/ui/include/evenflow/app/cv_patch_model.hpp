// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/look.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/modulator.hpp>
#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace evenflow::app {

// The CV tab (TOOL-32, TOOL-33, TOOL-41) without its picture: the modules of a track, of a Stack
// or of the Project as cards, with their jacks and the cables between them, and what comes in
// from and goes out to the rest of the Project.
//
// UI thread only. The session and the model of modulation must outlive it.
class CvPatchModel {
public:
    CvPatchModel(ProjectSession& session, ModulationModel& modulation);

    // What a jack carries. A gate fits where CV does, and the other way round (TOOL-3).
    enum class Signal : std::uint8_t { cv, gate, notes };

    using From = std::variant<engine::ModulationSource, engine::NotesSource>;
    using To = std::variant<engine::ModulationDestination, engine::NotesInput>;
    using CableId = std::variant<engine::AmountId, engine::NotesCableId>;

    struct Input {
        To to{};
        std::string name;
        Signal signal = Signal::cv;
        std::vector<std::string> tags{}; // of what is patched to it, in the order of the cables
    };
    struct Output {
        From from{};
        std::string name; // empty where there is only one
        Signal signal = Signal::cv;
        std::string range{}; // "0–10 V"; none for notes
    };
    struct Card {
        engine::ModulatorId id{};
        std::string name;
        std::string tag;
        look::Source kind{};
        std::optional<engine::Colour> colour{};
        bool on = true;
        // Those that show on the card: the jacks that take volts, and of the other settings
        // the ones that something is patched to.
        std::vector<Input> inputs{};
        std::vector<Output> outputs{};
    };
    // Where a cable ends: at a jack of a card, or outside the tab.
    struct End {
        std::optional<engine::ModulatorId> card{};
        std::size_t jack = 0; // of that card, or in comes_in or driven
        friend bool operator==(const End&, const End&) = default;
    };
    struct Cable {
        CableId id{};
        End from{};
        End to{};
        Signal signal = Signal::cv;
    };
    struct Outside {
        std::string name; // "Notes", "Bass: Volume"
        std::variant<From, To> what{};
        Signal signal = Signal::cv;
    };
    struct View {
        std::vector<Card> cards{};
        // The strips from the top and from the left (TOOL-68). No row is empty.
        std::vector<std::vector<engine::ModulatorId>> rows{};
        std::vector<Cable> cables{};
        std::vector<Outside> comes_in{}; // to the cards
        std::vector<Outside> driven{};   // by them
        [[nodiscard]] const Card* card(engine::ModulatorId id) const noexcept;
    };
    // Empty where the target is gone.
    [[nodiscard]] View view(const ModulationModel::Target& target) const;

    // How a cable from there would end here: empty if it can, or why not.
    [[nodiscard]] std::string refusal(const From& from, const To& to) const;
    // These are one undo step each, and return why they did nothing, or nothing.
    //
    // Where a strip goes: into one of the rows of the view, or the one after the last, before
    // another strip there or at its end.
    struct Place {
        std::size_t row = 0;
        std::optional<engine::ModulatorId> before{};
    };
    // A new module of the kind that `kind` is, such as engine::Hold{}. Without a place it comes
    // last in the last row.
    std::string add(const ModulationModel::Target& target, const engine::ModulatorKind& kind,
                    const std::optional<Place>& place = {});
    std::string patch(const From& from, const To& to);
    std::string unplug(const CableId& cable);
    std::string move_card(const ModulationModel::Target& target, engine::ModulatorId card,
                          const Place& place);

private:
    ProjectSession& session_;
    ModulationModel& modulation_;
};

} // namespace evenflow::app
