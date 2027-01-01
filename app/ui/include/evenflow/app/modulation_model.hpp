// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/preset_use.hpp>
#include <evenflow/app/control_model.hpp>
#include <evenflow/app/control_modulation.hpp>
#include <evenflow/app/parameter_panel_model.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/track_choice.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/project.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// What the modulation area of the detail area shows and does (LFO-1, MOD-10,
// UI-5), without widgets: the Project's LFOs and the selected track's, the
// voices of its pitch and gate device, which are Sources too (CV-17), the
// mapping workflow, and the modulation panel, which lists the selected Source's
// Amounts.
//
// To map (MOD-10), the user picks a Source with start_mapping() and then clicks
// a parameter; the view of that parameter calls the click function for it
// (click_track_volume(), click_cv_level(), click_voice_pitch(), click_amount()
// and so on) while mapping() is true, instead of moving it. The click makes an
// Offset of ModulationAmount::default_strength, or of the greatest strength on a
// switch, which less would hardly move. It ends the workflow, whether or not it
// mapped. Until then the user may
// select other tracks, to get at their parameters (MOD-11). A parameter can also
// be touched in its plugin's own editor (PLG-21), before or after the Source is
// picked: the view then names it, for a click here.
//
// Every edit goes to the Project (an unsaved change, UI-20) and to the engine
// at once, and is a step of the undo history (PRJ-30); a slider's drag, passed
// with its Gesture, is one. Strength, range, curve and rate changes reach the engine at most
// every drag_interval, as each compiles the Project. Each edit returns an empty
// string, or a message for the user saying why it did nothing; none throws.
//
// UI thread only. The session and the engine it plays through must outlive it.
class ModulationModel {
public:
    // How far the CV output of that name reaches (ChainModel::cv_span_volts()).
    using CvSpanSource = std::function<double(const std::optional<std::string>&)>;

    // Without `cv_span`, every CV output has the default span.
    ModulationModel(ProjectSession& session, engine::Engine& engine, CvSpanSource cv_span = {});

    // What holds Modulators: a track, Main (engine::main_track), by identity,
    // or, without one, the Project itself; in the Project that was open when it
    // was made (MOD-17).
    struct Target {
        std::uint64_t project = 0;
        std::optional<engine::TrackId> track;
        // One of the track's Stacks (STK-30).
        std::optional<engine::DeviceId> stack{};
        [[nodiscard]] engine::ModulatorOwner owner() const
        {
            return stack ? engine::ModulatorOwner{*stack} : engine::ModulatorOwner{track};
        }
        friend bool operator==(const Target&, const Target&) noexcept = default;
    };

    // A CV module, of any kind.
    struct ModuleView {
        engine::ModulatorId id{};
        // Where it is.
        Target target;
        // Its own (MOD-17): "LFO 1", "Project LFO 1", ... unless renamed.
        std::string name;
        engine::Modulator modulator;
        // Its first output now, -1 to +1, after Level and Bias (UI-34); none until it
        // is heard.
        std::optional<double> output;
    };

    // One of its settings, by its place in engine::modulator_settings(), in its own units.
    struct SettingView {
        std::size_t index = 0;
        ChainModel::EffectSettingView shown{};
        // It does something as the module's others are: the rate of an LFO that goes by a note
        // value does not.
        bool in_use = true;
    };

    // What is chosen for a module and is no setting that CV can move, such as the track that a
    // follower listens to.
    struct Choice {
        std::string name;
        std::vector<std::string> choices{};
        std::size_t value = 0; // past the last one: none of them
        // Returns why it did nothing, or nothing.
        std::function<std::string(std::size_t)> choose{};
    };

    // Something that can start a Modulator (TOOL-47), by the name a list of them
    // gives it: "Notes", "Launches on Bass", "Transport", "LFO 1", "By hand".
    struct TriggerView {
        std::optional<engine::ModulationSource> trigger; // nothing: only a hand
        std::string name;
    };
    struct Triggers {
        std::vector<TriggerView> all;
        std::size_t now = 0; // the one that it has
    };

    // Something that can hold Modulators, for Move to (MOD-18).
    struct OwnerView {
        Target target;
        std::string name; // "Project", "Main", or the track's, with the Stack's after it
    };

    // The pitch, gate or velocity of a voice (CV-17).
    struct VoiceView {
        engine::VoiceSource source;
        std::string name; // "Voice 1 pitch"
    };

    // What every note of the track has (VOX-2).
    struct NoteView {
        engine::NoteValueSource source;
        std::string name; // "Note velocity"
    };

    // A Macro of a Stack (MAC-1).
    struct MacroView {
        engine::MacroId id{};
        // Its own name, or that of the first Destination mapped to it (MAC-2), or else
        // "Macro 1" by its place. With its Stack's before it where several Stacks' are
        // listed.
        std::string name;
        // Its own name; empty if it goes by its mapping.
        std::string own_name;
        std::optional<engine::Colour> colour;
        // As its control shows it, in percent.
        double value = 0.0;
        double default_value = 0.0;
        // What moves it (MAC-4); its now is from 0 to 1.
        ControlModulation modulation = {};
    };

    // A row of the modulation panel (UI-5).
    struct AmountView {
        engine::AmountId id{};
        // Where it goes, such as "Bass: Volume".
        std::string destination;
        // -1 to +1, 0 being straight (MOD-4).
        double curve = 0.0;
        // Whether an Offset takes its Source as going one way (MOD-16); and
        // whether the Source does anyway, so that there is nothing to choose.
        bool unipolar = false;
        bool source_unipolar = false;
        engine::ModulationMode mode = engine::ModulationMode::offset;
        // What it moves is a pitch or a frequency, which it can move by 1 V/oct (TOOL-45).
        bool pitched = false;
        // An Offset's: -1 to +1 (MOD-2).
        double strength = 0.0;
        // What other mappings do to that (MOD-7, MOD-6).
        ControlModulation modulation = {};
        // A Range mapping's (MOD-3): where the Source's lowest and highest
        // output put the Destination, as values of their controls, which are the
        // Destination's own but for what they reset to.
        double minimum = 0.0;
        double maximum = 0.0;
        ControlSpec minimum_control{};
        ControlSpec maximum_control{};
        // How late it is, as the engine played it last, such as "10.0 ms late"
        // or "A block late"; empty when it is in time (FOL-7, FOL-8, UI-37).
        std::string lateness{};
        // For a Source with a value for each voice (VOX-5, UI-37): "Per voice" where the
        // Destination has one too, "Mono" where that has one for all notes. Empty for a
        // Source with one value.
        std::string voices{};
    };

    // The parameter the user last touched in a plugin's own editor (PLG-21).
    struct TouchedView {
        engine::PluginParameterDestination destination;
        std::string name; // "Bass: Gain (Amp)"
        // This can be modulated.
        bool mappable = false;
        // As mapped_voices().
        std::string voices;
    };

    struct View {
        // The Project, and the selected track if there is one.
        Target project;
        std::optional<Target> track;
        std::string track_name;
        // The Project's, then the track's and those of its Stacks; by kind, those without a view
        // of their own beside the strip last.
        std::vector<ModuleView> modules;
        [[nodiscard]] const ModuleView* module(engine::ModulatorId id) const;
        // The one selected; null if another Source is, or none.
        [[nodiscard]] const ModuleView* selected_module() const;
        // The Project, Main and every track, in that order.
        std::vector<OwnerView> owners;
        // The pitch, gate and velocity of each voice of the track's pitch and
        // gate device.
        std::vector<VoiceView> voices;
        // Of a MIDI Track.
        std::vector<NoteView> notes;
        // The Macros of the Stacks that lead to the chain shown, or else of those in the
        // track's own chain.
        std::vector<MacroView> macros;
        // The Source the panel is for, if one of these is selected.
        std::optional<engine::ModulationSource> selected;
        // Its name in these lists; empty without one.
        std::string selected_name;
        // For a Modulator: whether it can have a copy for each voice, and has (VOX-1).
        bool can_be_per_voice = false;
        bool per_voice = false;
        std::vector<AmountView> amounts;
        // The Source that is picked, which the next parameter clicked maps. It
        // may be on a track that is not the selected one.
        std::optional<engine::ModulationSource> mapping;
        // Its name, such as "Drums: LFO 1"; empty without one.
        std::string mapping_source;
        // It has a value for each voice, so that what is clicked says before it is mapped
        // whether it gets that or one for all notes (VOX-5).
        bool mapping_per_voice = false;
        // Click it with click_plugin_parameter().
        std::optional<TouchedView> touched;
    };

    // A Source as the left panel lists it (UI-90).
    struct SourceItem {
        engine::ModulationSource source;
        look::Source kind = look::Source::note;
        std::string tag;
        std::string name;
        bool on = true;
        std::optional<engine::Colour> colour; // its own
        std::size_t mappings = 0;
        std::optional<double> output; // a Modulator's now, -1 to +1
        std::optional<Target> target; // where a Modulator is
    };
    struct SourceGroup {
        enum class Kind : std::uint8_t { track, notes, project };
        Kind kind = Kind::project;
        std::string of;               // the track's name
        std::optional<Target> target; // what a Modulator added to it goes to
        std::vector<SourceItem> items;
    };
    // The Sources in sight: those of the selected track and its Stacks, those its notes and
    // voices are, if it has any, and the Project's.
    [[nodiscard]] std::vector<SourceGroup> source_groups(const View& view) const;
    // Whether its settings and mappings have a view beside the strip.
    [[nodiscard]] static bool has_own_view(const engine::ModulatorKind& kind) noexcept;
    [[nodiscard]] bool has_own_view(const engine::ModulationSource& source) const;

    // The CV modules of the Project and of the selected track (the clip's or Slot's
    // track too), and the selected Source's Amounts.
    [[nodiscard]] View view() const;

    // ---- CV modules ---------------------------------------------------------

    // What a Modulator added from now on starts with, if there is a default for its kind
    // (DEV-6).
    void set_default_presets(DefaultPreset presets) { default_preset_ = std::move(presets); }
    // Adds one with that, after its owner's others, as part of the edit of a caller. An LFO
    // goes by its cycle, and a curve of Segments from 0 to 10 V (TOOL-43).
    engine::ModulatorId put_module(engine::ModulatorKind kind, engine::ModulatorOwner owner);
    // The same as an edit of its own, and selects it.
    std::string add_module(const Target& target, const engine::ModulatorKind& kind);

    // Any setting of any module, by its place in engine::modulator_settings(). It is clamped
    // to what there is, and in its own units: a share from 0 to 1, a switch 0 or 1, the place
    // in a list. A rate, a cycle or a length makes it go by that. Taken over while a Range
    // mapping drives it (MOD-24).
    std::string set_setting(engine::ModulatorId module, std::size_t setting, double value,
                            Gesture gesture = {});
    [[nodiscard]] SettingView setting(const engine::Modulator& module, std::size_t setting) const;
    // Whether it does anything as the module's others are.
    [[nodiscard]] static bool in_use(const engine::Modulator& module, std::size_t setting);
    // Whether the Algorithm goes by it: Glide is Hold's, and Step Size Wander's.
    [[nodiscard]] static bool uses(engine::RandomAlgorithm algorithm,
                                   std::size_t setting) noexcept;
    // The click on it while mapping (MOD-19). Refused on the Source's own: it would follow
    // itself.
    std::string click_setting(engine::ModulatorId module, std::size_t setting)
    {
        return click(engine::ModulatorSettingDestination{module, setting});
    }
    [[nodiscard]] std::vector<Choice> choices(const engine::Modulator& module);

    // ---- What only one kind has ----------------------------------------------

    // Whether the rate's control covers the x10 range. The rate goes up or down
    // with it, ten times.
    std::string set_lfo_times_ten(const Target& target, engine::ModulatorId lfo, bool times_ten);
    // Starts its cycle again (LFO-8). Refused for a synced one. Not an edit.
    std::string retrigger_lfo(const Target& target, engine::ModulatorId lfo);
    // How many steps it plays, clamped to 1 to 64. Those a shorter list leaves out
    // are kept until the Project is closed, and come back with a longer one (SEQ-7).
    std::string set_step_count(const Target& target, engine::ModulatorId sequencer, int count);
    // One step's value, as step_control() shows it, clamped to that. The steps a
    // stroke of the mouse draws, passed with its Gesture, are one undo step (SEQ-7).
    std::string set_step(const Target& target, engine::ModulatorId sequencer, int step,
                         double value, Gesture gesture = {});
    // Moves every step `by` places later, those off the end coming round to the
    // start; a negative `by` moves them earlier.
    std::string shift_steps(const Target& target, engine::ModulatorId sequencer, int by);

    // Whether the target is an Audio or MIDI Track, which alone have Clip Modulation (CLM-1),
    // and whether that has room for one more.
    [[nodiscard]] bool takes_clip_modulation(const Target& target) const;
    [[nodiscard]] bool can_add_clip_modulation(const Target& target) const;

    // The track it listens to; none for its own, or for Main on the Project. Main
    // is engine::main_track.
    std::string set_follower_source(const Target& target, engine::ModulatorId follower,
                                    std::optional<engine::TrackId> source);
    std::string set_follower_tap(const Target& target, engine::ModulatorId follower,
                                 engine::TapPoint tap);
    // Gives it a new sequence, its settings as they were (RND-8).
    std::string reseed(const Target& target, engine::ModulatorId random);

    // ---- Modulators (MOD-17, MOD-18, TOOL-47) --------------------------------

    // Removes the Modulator and its Amounts, as one step.
    std::string remove_modulator(const Target& target, engine::ModulatorId modulator);
    // What can start it, by name, and what does (TOOL-47).
    [[nodiscard]] Triggers triggers(engine::ModulatorId module) const;
    // What is patched to its gate: one of triggers(). Refused for the notes of a
    // track that is not a MIDI Track, and for a track that is gone.
    std::string set_trigger(const Target& target, engine::ModulatorId modulator,
                            const std::optional<engine::ModulationSource>& trigger);
    // The Retrigger control pressed (held) or let go (MOD-21): it starts the
    // Modulator, an envelope until it is let go. Not an edit.
    std::string press(const Target& target, engine::ModulatorId modulator, bool held);

    // Refused if the name is empty.
    std::string rename_modulator(const Target& target, engine::ModulatorId modulator,
                                 const std::string& name);
    // None gives it its owner's.
    std::string set_modulator_colour(const Target& target, engine::ModulatorId modulator,
                                     std::optional<engine::Colour> colour);
    // A copy for each voice, or one for all notes (VOX-1). Refused where there are no notes.
    std::string set_per_voice(const Target& target, engine::ModulatorId modulator,
                              bool per_voice);
    // Off fades out all its mappings within a few milliseconds.
    std::string set_modulator_on(const Target& target, engine::ModulatorId modulator, bool on);
    // A copy after it, selected; with its mappings, or without.
    std::string duplicate_modulator(const Target& target, engine::ModulatorId modulator,
                                    bool with_amounts);
    // To the end of another owner's, with its mappings.
    std::string move_modulator(const Target& target, engine::ModulatorId modulator,
                               const Target& to);
    // The Modulator's output as the engine last played it, -1 to +1 (UI-34).
    [[nodiscard]] std::optional<double> modulator_output(engine::ModulatorId modulator) const
    {
        return engine_.modulator_output(modulator);
    }
    // The same for each voice in use, of one that is per voice (UI-34).
    [[nodiscard]] std::vector<double> voice_outputs(engine::ModulatorId modulator) const
    {
        return engine_.voice_outputs(modulator);
    }
    // The Source the panel lists the Amounts of.
    // How often a Source was selected, one selected already included, so that its tab
    // can show (UI-80).
    [[nodiscard]] std::uint64_t selections() const noexcept { return selections_; }
    void select(const engine::ModulationSource& source)
    {
        selected_ = Picked{session_.generation(), source};
        ++selections_;
    }

    // ---- Macros (MAC-1 to MAC-6) ----------------------------------------------

    // Those that a track's strip shows: of the first Stack in its chain, the ones that
    // move something.
    [[nodiscard]] std::vector<MacroView> strip_macros(engine::TrackId track) const;
    // All those of one Stack, in order (UI-84); none if the track has no such Stack.
    [[nodiscard]] std::vector<MacroView> macros_of(engine::TrackId track,
                                                   engine::DeviceId stack) const;
    // In percent, reset to `default_value`.
    [[nodiscard]] static ControlSpec macro_control(double default_value = 0.0);
    // Taken over while a Range mapping drives it (MOD-24).
    std::string set_macro_value(engine::MacroId macro, double value, Gesture gesture = {});
    // An empty name is that of its first mapping again.
    std::string rename_macro(engine::MacroId macro, const std::string& name);
    std::string set_macro_colour(engine::MacroId macro, std::optional<engine::Colour> colour);
    // Makes the value it has the one it is reset to.
    std::string set_macro_default(engine::MacroId macro);
    // Adds one after the Stack's others, and selects it.
    std::string add_macro(engine::DeviceId stack);
    // With its mappings.
    std::string remove_macro(engine::MacroId macro);
    // The click on it while mapping (MAC-4).
    std::string click_macro(engine::MacroId macro);

    // ---- Mapping (MOD-10) ---------------------------------------------------

    // Picks the Source of the next mapping, and selects it.
    void start_mapping(const engine::ModulationSource& source);
    void cancel_mapping() noexcept { mapping_.reset(); }
    // The one picked, if it is still there.
    [[nodiscard]] std::optional<engine::ModulationSource> waiting() const
    {
        return source_waits() ? std::optional(mapping_->source) : std::nullopt;
    }
    // Its name with where it is, such as "Drums: LFO 1".
    [[nodiscard]] std::string tag_of(const engine::ModulationSource& source) const;
    [[nodiscard]] look::Source kind_of(const engine::ModulationSource& source) const;
    // The track it is on; none for the Project's.
    [[nodiscard]] std::optional<engine::TrackId>
    track_owning(const engine::ModulationSource& source) const;
    [[nodiscard]] std::string name_of(const engine::ModulationSource& source) const;
    // A click on a control maps it: a Source is picked and is still there, or controllers are
    // being mapped.
    [[nodiscard]] bool mapping() const { return source_waits() || picks_; }
    // While controllers are mapped (MAP-3), what a click on a control does in place of mapping
    // a Source: it returns why not, or nothing. An empty one ends that.
    void pick_with(std::function<std::string(const engine::ModulationDestination&)> picks)
    {
        cancel_mapping();
        picks_ = std::move(picks);
    }
    // How the Source picked would work there (VOX-5): "Per voice", "Mono", or empty if it has
    // one value for all notes.
    [[nodiscard]] std::string
    mapped_voices(const engine::ModulationDestination& destination) const;
    // Whether the cable carries the voice of the most recent note only, though what it comes from
    // has one for each (TOOL-74).
    [[nodiscard]] bool mono(const engine::ModulationSource& source,
                            const engine::ModulationDestination& destination) const;
    // The click on the control of any Destination while mapping, as those below. Ends the
    // workflow either way.
    std::string click(const engine::ModulationDestination& destination);
    // Maps `source` to it at once (UI-96), and leaves the selected Source selected.
    std::string map(const engine::ModulationSource& source,
                    const engine::ModulationDestination& destination);
    // Moves the mapping there, with its settings: a Range goes as far along the way of the
    // other control (UI-96). Refused as a new one there would be.
    std::string move_amount(engine::AmountId amount,
                            const engine::ModulationDestination& destination);
    // Why it cannot be moved there; empty if it can.
    [[nodiscard]] std::string move_refusal(engine::AmountId amount,
                                           const engine::ModulationDestination& destination) const;
    // The Source selected, if it is still there.
    [[nodiscard]] std::optional<engine::ModulationSource> selected() const;
    // What the panel calls a Destination.
    [[nodiscard]] std::string destination_name(
        const engine::ModulationDestination& destination) const;
    // The control of any Destination, wherever its own is in the window.
    struct ControlView {
        // Without its track, and without the Device of an effect's setting: "Feedback".
        std::string name;
        ControlSpec control;
        double value = 0.0; // as the control shows it
        // In the control's units.
        ControlModulation modulation = {};
        // What is known of it, for an effect's or a Modulator's setting: it may be a switch
        // or a list.
        const engine::EffectSetting* setting = nullptr;
        // Its values, and the one that it is set to itself, in its own units.
        engine::DestinationRange range{};
        double own = 0.0;
    };
    // None if it is not there, or its range is not known, as while its plugin is not loaded.
    [[nodiscard]] std::optional<ControlView>
    control(const engine::ModulationDestination& destination) const;
    // The value of the Destination, in its own units, where its control shows `value`.
    [[nodiscard]] double own_value(const engine::ModulationDestination& destination,
                                   double value) const;
    // And back.
    // What the range of a Destination can depend on.
    [[nodiscard]] engine::DestinationSurroundings surroundings() const
    {
        return {.plugins = &engine_.plugins(), .cv_span = cv_span_};
    }
    [[nodiscard]] double control_value(const engine::ModulationDestination& destination,
                                       double own) const;
    // What else there is to change in a CV module, such as the segments of its curve, as one
    // undo step for each gesture. `change` returns why it cannot, or nothing.
    std::string change_module(engine::ModulatorId module, const std::string& name,
                              const std::function<std::string(engine::ModulatorKind&)>& change,
                              Gesture gesture = {});
    // How strong a mapping to there is at first: volts go into a module as they are (TOOL-2).
    [[nodiscard]] double first_strength(const engine::ModulationDestination& destination) const;
    // The range of one of its outputs (TOOL-43).
    std::string set_output_range(engine::ModulatorId module, std::size_t output,
                                 engine::OutputRange range);
    // How long a note value is now, in seconds.
    [[nodiscard]] double seconds_of(const engine::LfoCycle& length) const;
    // The module as it is; null where it is gone.
    [[nodiscard]] const engine::Modulator* modulator(engine::ModulatorId id) const
    {
        return session_.project().find_modulator(id);
    }
    // What modulation does to it now, in its own units, and the volts at an output of a module.
    [[nodiscard]] ControlModulation
    modulation_of(const engine::ModulationDestination& destination) const;
    [[nodiscard]] std::optional<double> volts(const engine::ModuleOutput& output) const;
    // The step that a row of a Gate Sequencer is at, from 0. None while it does not run.
    [[nodiscard]] std::optional<std::size_t> gate_step(engine::ModulatorId module,
                                                       std::size_t row) const;
    // Why `source` cannot be mapped there; empty if it can.
    [[nodiscard]] std::string refusal(const engine::ModulationSource& source,
                                      const engine::ModulationDestination& destination) const;
    // Every mapping, for the cables of Patch view (UI-94).
    struct CableView {
        engine::AmountId amount;
        engine::ModulationSource source;
        engine::ModulationDestination destination;
        look::Source kind = look::Source::note;
        std::string tag;
        friend bool operator==(const CableView&, const CableView&) = default;
    };
    [[nodiscard]] std::vector<CableView> cables() const;
    // The click on a track's volume while mapping: an Offset from the Source
    // to it. Ends the workflow either way.
    std::string click_track_volume(engine::TrackId track);
    std::string click_main_volume(); // MIX-14
    std::string click_crossfader();  // XFD-1
    // A control that a hand has taken over from its Range mapping goes back to it (MOD-25),
    // or all of them do, if there are any.
    void release(const engine::ModulationDestination& destination);
    void release_all();
    [[nodiscard]] bool holds_any() const;
    // The same for its pan and its mute (MIX-6).
    std::string click_track_pan(engine::TrackId track);
    std::string click_track_mute(engine::TrackId track);
    // The same for the level of its Send to the Return `to` (SEND-3).
    std::string click_track_send(engine::TrackId track, engine::TrackId to);
    // The same for a Layer's volume, pan or mute (STK-10).
    std::string click_layer_setting(engine::LayerId layer, engine::LayerSetting setting);
    // The same for the Layer Selector of a Stack (STK-22).
    std::string click_layer_selector(engine::DeviceId stack);
    // The same for the level of a CV level device (MOD-13).
    std::string click_cv_level(engine::DeviceId device);
    // The same for the setting at this place of an effect that comes with
    // Evenflow (FX-2).
    std::string click_effect_setting(engine::DeviceId device, std::size_t setting);
    // The same for the pitch of a voice, counted from 0 (CV-17).
    std::string click_voice_pitch(engine::DeviceId device, std::size_t voice);
    // The same for a plugin's parameter, by the plugin's id for it. Refused on one
    // that cannot be modulated, and while the plugin is not loaded.
    std::string click_plugin_parameter(engine::DeviceId device, std::uint32_t parameter);
    // The same for the strength of another mapping, or of one of the Source's own
    // (MOD-7). Refused on a Range mapping, which has none.
    std::string click_amount(engine::AmountId amount);
    // Maps `source` to the strength of `amount` at once, and leaves the selected Source
    // selected.
    std::string map_strength(const engine::ModulationSource& source, engine::AmountId amount);

    // Where the parameter panel of a plugin gets its parameters, sends its values
    // and maps (PLG-20). The model must outlive it.
    [[nodiscard]] ParameterSource parameter_source();

    // ---- The panel (UI-5) ---------------------------------------------------

    // Makes the mapping an Offset or a Range mapping (MOD-10). One that becomes a
    // Range mapping covers what it covered as an Offset, around the control's
    // value; one that becomes an Offset moves the Destination as far as before.
    // Refused if the Destination has another Range mapping (MOD-5), or is the
    // parameter of a plugin that is not loaded: its range is not known.
    std::string set_mode(engine::AmountId amount, engine::ModulationMode mode);
    // An Offset's strength, clamped to -1 to +1. Taken over while a Range
    // mapping drives it (MOD-24).
    std::string set_strength(engine::AmountId amount, double strength, Gesture gesture = {});
    // A Range mapping's ends, as values of their controls, held to what those
    // reach. Refused, too, for a plugin that is not loaded.
    std::string set_minimum(engine::AmountId amount, double value, Gesture gesture = {});
    std::string set_maximum(engine::AmountId amount, double value, Gesture gesture = {});
    // How the mapping bends its Source's output, clamped to -1 to +1 (MOD-4).
    std::string set_curve(engine::AmountId amount, double curve, Gesture gesture = {});
    // Whether an Offset moves its Destination one way only (MOD-16). Refused where
    // it would do nothing: on a Range mapping, and of a Source that goes one way.
    std::string set_unipolar(engine::AmountId amount, bool unipolar);
    std::string remove_amount(engine::AmountId amount);
    // The mappings on a control, in their order (TOOL-34).
    struct Incoming {
        engine::AmountId id{};
        look::Source kind = look::Source::lfo;
        std::string tag;
        std::string name; // of where it comes from
        engine::ModulationMode mode = engine::ModulationMode::offset;
        double strength = 0.0; // an Offset's
        bool inverted = false;
        bool pitched = false; // what it moves is a pitch or a frequency, so 1 V/oct fits it
    };
    [[nodiscard]] std::vector<Incoming>
    mappings_to(const engine::ModulationDestination& destination) const;
    // Where the outputs of a module go: the names are those of the destinations, and the tags
    // those of the outputs.
    [[nodiscard]] std::vector<Incoming> mappings_from(engine::ModulatorId module) const;
    // Turns the voltage over: an Offset's strength, or the two ends of a Range.
    std::string invert(engine::AmountId amount);
    // Where all CV of the Project stops, in volts either way (TOOL-42), and what the window
    // offers for it.
    static constexpr std::array cv_limits{5.0, 10.0, 12.0, 15.0, 24.0, 50.0, 100.0};
    [[nodiscard]] double cv_limit() const;
    std::string set_cv_limit(double volts);
    static constexpr std::chrono::milliseconds drag_interval{50};

    // The controls (UI-21). A strength control's value is in percent, -100 to
    // +100, and so is a curve control's; a rate control's is in Hz.
    [[nodiscard]] static ControlSpec strength_control();
    [[nodiscard]] static double strength_from_control(double value) noexcept
    {
        return value / 100.0;
    }
    [[nodiscard]] static double control_from_strength(double strength) noexcept
    {
        return strength * 100.0;
    }
    // What a mapping adds to a voice's pitch, in semitones (CV-17).
    [[nodiscard]] static ControlSpec added_pitch_control();
    [[nodiscard]] static ControlSpec curve_control();
    [[nodiscard]] static double curve_from_control(double value) noexcept { return value / 100.0; }
    [[nodiscard]] static double control_from_curve(double curve) noexcept { return curve * 100.0; }
    // For the x10 range, or the one without.
    [[nodiscard]] static ControlSpec rate_control(bool times_ten = false);
    // "Ramp up".
    [[nodiscard]] static std::string waveform_name(engine::LfoWaveform waveform);
    // A step's value, in percent from -100 to +100.
    [[nodiscard]] static ControlSpec step_control();
    // "Forward", "Backward", "There and back", "Random".
    [[nodiscard]] static std::string direction_name(engine::StepDirection direction);
private:
    [[nodiscard]] Incoming shown(const engine::ModulationAmount& amount, std::string name) const;
    DefaultPreset default_preset_;
    [[nodiscard]] MacroView macro_view(const engine::Track& track,
                                       const engine::StackDevice& stack, std::size_t place) const;
    template <class Change>
    std::string change_macro(engine::MacroId macro, EditName name, Gesture gesture,
                             Delivery delivery, Change&& change);

    struct Picked {
        std::uint64_t project = 0;
        engine::ModulationSource source;
    };

    // Makes `name` of what `change` does to the Modulator, if it does anything.
    template <class Change>
    std::string change_modulator(const Target& target, engine::ModulatorId modulator,
                                 EditName name, Gesture gesture, Change&& change,
                                 std::optional<std::size_t> setting = std::nullopt);
    // The same for what it does to a Modulator of one kind.
    template <class Kind, class Change>
    std::string change_kind(const Target& target, engine::ModulatorId modulator, EditName name,
                            Gesture gesture, Change&& change);
    // "LFO", "Envelope" or "Sequencer", as its undo steps and messages name it.
    [[nodiscard]] std::string kind_name(engine::ModulatorId modulator) const;
    // Where it is now; the Project where it is gone.
    [[nodiscard]] Target target_of(engine::ModulatorId modulator) const;
    // What can start a Modulator of the target, by name.
    [[nodiscard]] std::vector<TriggerView> triggers_of(const Target& target,
                                                       engine::ModulatorId modulator) const;
    // The target's Modulators; null if it is gone.
    [[nodiscard]] const std::vector<engine::Modulator>* find(const Target& target) const;
    // Why the LFO cannot be edited there; empty if it can.
    [[nodiscard]] std::string missing(const Target& target, engine::ModulatorId lfo) const;
    // The Amount; null if it is gone.
    [[nodiscard]] const engine::ModulationAmount* find(engine::AmountId amount) const;
    // Changes one end of a Range mapping.
    std::string set_end(engine::AmountId amount, double engine::ModulationAmount::*end,
                        double value, Gesture gesture);
    // How far a Destination goes, its control, and where that is now. One that
    // is in the Project; nullopt for the parameter of a plugin that is not loaded,
    // which alone knows.
    struct Reach {
        engine::DestinationRange range;
        ControlSpec control;
        double setting = 0.0; // in the units of the document
    };
    [[nodiscard]] std::optional<Reach> reach_of(
        const engine::ModulationDestination& destination) const;
    // The Source is in the open Project.
    [[nodiscard]] bool has(const Picked& picked) const;
    // What every click does: ends the workflow, and adds an Offset from the
    // Source to `destination`, or says `gone` if that is not in the Project.
    [[nodiscard]] bool source_waits() const;
    std::function<std::string(const engine::ModulationDestination&)> picks_;
    std::string map_to(const engine::ModulationDestination& destination, const char* gone);
    // ProjectEditor::edit(), but what throws becomes a message.
    template <class Make>
    std::string edit(EditName name, Make&& make, Gesture gesture = {}, Delivery delivery = {});

    ProjectSession& session_;
    engine::Engine& engine_;
    CvSpanSource cv_span_;
    std::optional<Picked> selected_;
    std::uint64_t selections_ = 0;
    std::optional<Picked> mapping_;
};

} // namespace evenflow::app
