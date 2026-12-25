// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/look.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/modulator.hpp>
#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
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

    // Notes where both ends can, or what the user has switched it to (TOOL-50).
    enum class Carries : std::uint8_t { either, cv };

    using From = std::variant<engine::ModulationSource, engine::NotesSource>;
    using To = std::variant<engine::ModulationDestination, engine::NotesInput>;
    using CableId = std::variant<engine::AmountId, engine::NotesCableId>;

    // Some jacks are more than one thing (TOOL-48): the output of a Quantizer sends its notes or
    // its pitch, and that of a track its notes, or their gate, pitch or velocity. `also` has
    // the others. joined() says which of them a cable between two jacks takes.
    struct Input {
        To to{};
        std::string name;
        Signal signal = Signal::cv;
        std::vector<std::string> tags{}; // of what is patched to it, in the order of the cables
        // Of a setting that has a control of its own: its jack is beside that on an open strip.
        std::optional<std::size_t> setting{};
        std::vector<To> also{};
        std::string group{}; // of one outside the tab: what it belongs to, such as "Keys"
        bool rounds = false; // each pitch goes to the nearest semitone there (TOOL-53)
    };
    // One that shows now: one that does nothing as the others are, such as the rate of an LFO
    // that goes by a note value, shows only while something is patched to it.
    struct Setting {
        std::size_t index = 0; // in engine::modulator_settings()
        ChainModel::EffectSettingView shown{};
    };
    // What is chosen for a module and is no setting that CV can move.
    struct Choice {
        std::string name;
        std::vector<std::string> choices{};
        std::size_t value = 0; // past the last one: none of them
        // Returns why it did nothing, or nothing.
        std::function<std::string(std::size_t)> choose{};
    };
    // Of an Attenuverter, a VCA or Keyframes: the places in `inputs` and `outputs`, and which settings.
    struct Channel {
        std::size_t input = 0;
        std::size_t level = 0;
        std::size_t way = 0; // whether it turns over, or its response
        std::size_t output = 0;
        bool in_mix = true; // until its own output is patched
    };
    struct Output {
        From from{};
        std::string name; // empty where there is only one
        Signal signal = Signal::cv;
        std::string range{}; // "0–10 V"; none for notes
        std::optional<engine::OutputRange> chosen{}; // none where it cannot be chosen, as a pitch
        std::vector<From> also{};
        std::string group{}; // as that of an input
    };
    struct Card {
        engine::ModulatorId id{};
        std::string name;  // "NOI 1", unless renamed
        std::string title; // what it is, "Noise", unless renamed
        std::string tag;
        look::Source kind{};
        std::optional<engine::Colour> colour{};
        bool on = true;
        // Those that show on the card: the jacks that take volts, and of the other settings
        // the ones that something is patched to.
        std::vector<Input> inputs{};
        std::vector<Output> outputs{};
        std::vector<Setting> settings{};
        std::vector<Choice> choices{};
        std::vector<Channel> channels{};
        [[nodiscard]] const Setting* setting(std::size_t index) const noexcept;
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
    struct View {
        std::vector<Card> cards{};
        // The strips from the top and from the left (TOOL-68). No row is empty.
        std::vector<std::vector<engine::ModulatorId>> rows{};
        std::vector<Cable> cables{};
        // What stands beside the strips: what can come in to them from outside, and what they
        // drive there. First what is always there, such as the notes of the track, and then
        // what else has a cable.
        std::vector<Output> comes_in{};
        std::vector<Input> driven{};
        [[nodiscard]] const Card* card(engine::ModulatorId id) const noexcept;
    };
    // Empty where the target is gone.
    [[nodiscard]] View view(const ModulationModel::Target& target) const;

    // The segment whose settings the card shows (TOOL-27); no undo step.
    void pick(engine::ModulatorId module, std::size_t segment) { picked_[module] = segment; }
    [[nodiscard]] std::size_t picked(engine::ModulatorId module) const;

    // The volts at an output now, as "1.62 V"; "on" or nothing for a gate, and "" for notes.
    [[nodiscard]] std::string now(const Output& output) const;

    [[nodiscard]] Signal signal_of(const engine::ModulationSource& source) const;
    // Whether it is a pitch, one volt for each octave.
    [[nodiscard]] static bool is_pitch(const engine::ModulatorKind& kind, std::size_t output);
    // What the user can choose for an output (TOOL-43): "Usual", "0–5 V".
    [[nodiscard]] static std::vector<std::pair<engine::OutputRange, std::string>> ranges();
    // What a cable between these jacks joins: notes if both have them, and CV if not.
    [[nodiscard]] static std::pair<From, To> joined(const Output& output, const Input& input,
                                                                Carries carries = Carries::either);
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
    // One channel, or row of gates, more, and without the last one.
    [[nodiscard]] static bool can_add_part(const engine::ModulatorKind& kind);
    [[nodiscard]] static bool can_remove_part(const engine::ModulatorKind& kind);
    // "Channel" or "Row"; none where it has neither.
    [[nodiscard]] static const char* part_name(const engine::ModulatorKind& kind);
    std::string add_part(engine::ModulatorId module);
    std::string remove_part(engine::ModulatorId module);
    std::string patch(const From& from, const To& to);
    std::string unplug(const CableId& cable);
    // Puts the end of the cable into another input, with all it has. One between other kinds of
    // jack is made anew.
    std::string move(const CableId& cable, const Output& output, const Input& input);
    // Switches it between notes and CV (TOOL-50), where both ends can do both.
    [[nodiscard]] static bool can_switch(const Output& output, const Input& input);
    std::string switch_to(const CableId& cable, const Output& output, const Input& input,
                          Carries carries);
    std::string move_card(const ModulationModel::Target& target, engine::ModulatorId card,
                          const Place& place);

private:
    std::string replace(const std::string& name, const CableId& cable, const From& from,
                        const To& to);
    void add_what_is_always_there(View& view, const ModulationModel::Target& target) const;
    [[nodiscard]] std::vector<Choice> choices_of(const engine::Modulator& module) const;

    ProjectSession& session_;
    ModulationModel& modulation_;
    std::map<engine::ModulatorId, std::size_t> picked_;
};

} // namespace evenflow::app
