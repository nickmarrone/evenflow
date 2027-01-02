// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/control_model.hpp>
#include <evenflow/app/control_modulation.hpp>
#include <evenflow/app/meter_model.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/track_choice.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// What the mixer strips show and do (UI-1, MIX-1..4, MIX-7), without any
// widgets: a strip for each track, in the Grid's order, and one for Main.
// Every change goes to the Project and is handed to the engine at once, which needs
// no new render graph for it (Engine::update_in_place()), so a fader can be
// dragged smoothly. The engine ramps the change, so it is heard within a few
// milliseconds without a click. Each change is a step of the undo history, if
// there is one (PRJ-30); the changes of one drag, passed with its Gesture, are
// one step.
//
// The strips' meters (MIX-5) are polled from the engine by poll_meters(),
// which the view calls at its own rate; each is a MeterModel with its own bar,
// peak marker and clip indicator, for each track and for Main.
//
// UI thread only. The Project and the engine must outlive the model.
class MixerModel {
public:
    // How a strip's Send to one Return looks (SEND-3, SEND-4).
    struct SendView {
        engine::TrackId to{};
        std::string name;      // the Return's
        double level_db = 0.0; // -infinity for none
        bool pre_fader = false;
        ControlModulation modulation = {}; // its now in dB

        friend bool operator==(const SendView&, const SendView&) = default;
    };
    // Where a strip's track sends its audio (TRK-20, TRK-22).
    struct OutputView {
        engine::AudioOutput chosen;
        // The name of the Group the track is in, which it goes to by default;
        // empty for Main.
        std::string group;
        // The device's outputs it can go to, by name.
        std::vector<std::string> hardware;
        // False while the chosen hardware output is not one of them: the track
        // is silent, and the choice is kept for when it is back.
        bool found = true;
        // The name of the Audio Track it goes to, if it is to one.
        std::string track;

        friend bool operator==(const OutputView&, const OutputView&) = default;
    };
    // What an Audio Track takes in (TRK-23, TRK-31), and the name of the track it is from,
    // with that of the output if it is a plugin's (PLG-60), or of the hardware input: empty
    // if none.
    struct InputView {
        engine::AudioInput chosen;
        std::string from;
        // The device's inputs it can take, by name.
        std::vector<std::string> hardware;
        // False while the chosen hardware input is not one of them (TRK-32).
        bool found = true;
        // What holds it back while it is played live (held_back_text()).
        std::string waits{};
        std::string waits_in_all{};
        // Whether its recordings lie where they were heard (REC-13).
        bool as_heard = false;

        friend bool operator==(const InputView&, const InputView&) = default;
    };
    // How one strip looks.
    struct StripView {
        std::string name;
        std::optional<engine::Colour> colour; // the track's, as in the Grid
        double volume_db = 0.0; // -infinity for silence
        double pan = 0.0;       // -1 (left) to +1 (right)
        bool mute = false;
        bool solo = false;
        std::optional<bool> solo_safe; // a Return's only (MIX-13)
        engine::CrossfadeSide side = engine::CrossfadeSide::none; // XFD-1
        bool cued = false;                                         // CUE-2
        bool only_voltages = false; // it has no sound to cue or fade
        // What modulation does to the volume, the pan and the mute (MOD-6, MIX-6).
        ControlModulation volume_modulation = {};
        ControlModulation pan_modulation = {};
        ControlModulation mute_modulation = {};
        // One to each Return, in their order (SEND-2).
        std::vector<SendView> sends;
        OutputView output;
        // Empty for a track that takes none.
        std::optional<InputView> input;
        engine::TrackDelay delay; // TRK-30

        friend bool operator==(const StripView&, const StripView&) = default;
    };

    // The volume control's lowest position is silence, this far below 0 dB;
    // its value there stands for -infinity (MIX-1).
    static constexpr double volume_floor_db = -80.0;

    MixerModel(ProjectEditor& editor, engine::Engine& engine);

    [[nodiscard]] std::size_t track_count() const noexcept { return project_.tracks().size(); }
    // The tracks by identity, which a strip keeps through edits that move it,
    // and where each is now (empty once it is gone).
    [[nodiscard]] std::vector<engine::TrackId> track_ids() const;
    [[nodiscard]] std::optional<std::size_t> track_position(engine::TrackId track) const;
    // Those with a strip to show: the ones with a column in the Grid, which are
    // in no folded Group (GRP-5).
    [[nodiscard]] std::vector<engine::TrackId> shown_track_ids() const;
    // Throws std::out_of_range if there is no such track. Call it at the
    // view's refresh rate to see a modulated volume move.
    [[nodiscard]] StripView strip(std::size_t track) const;
    // All of them, for a view that shows many: much faster than one by one.
    [[nodiscard]] std::vector<StripView> strips() const;
    [[nodiscard]] double main_volume_db() const noexcept { return project_.main_volume_db(); }
    // What modulation does to it (MIX-14); as strip(), at the view's refresh rate.
    [[nodiscard]] ControlModulation main_volume_modulation() const;

    // Main's crossfader, from -1 at A to +1 at B (XFD-1), and its curve (XFD-2).
    [[nodiscard]] const engine::Crossfader& crossfader() const noexcept
    {
        return project_.crossfader();
    }
    [[nodiscard]] ControlModulation crossfader_modulation() const;
    void set_crossfader(double position, Gesture gesture = {});
    void set_crossfade_curve(engine::CrossfadeCurve curve);
    // The Project's amount of groove (GRV-4), 1 as they are.
    [[nodiscard]] static ControlSpec groove_amount_control();
    [[nodiscard]] ControlModulation groove_amount_modulation() const;
    void set_groove_amount(double amount, Gesture gesture = {});
    // Puts the track on a side of it, or off that if it is there already.
    void toggle_side(std::size_t track, engine::CrossfadeSide side);
    // As a pan's, in percent, with the sides' names.
    [[nodiscard]] static ControlSpec crossfader_control();

    // Whether there is a cue output (CUE-1), and what the headphones hear (CUE-2, CUE-3). None
    // of this is an edit of the Project.
    [[nodiscard]] bool can_cue() const;
    void toggle_cue(std::size_t track);
    [[nodiscard]] double cue_volume_db() const;
    void set_cue_volume_db(double volume_db);
    [[nodiscard]] double cue_mix() const; // from 0, what is cued, to 1, Main
    void set_cue_mix(double mix);

    // Volume in dB, clamped to at most +6 (MIX-1); -infinity is silence. Each of
    // these takes the control over while a Range mapping sets it (MOD-24), which is no
    // edit of the Project.
    std::string set_volume_db(std::size_t track, double volume_db, Gesture gesture = {});
    // Pan from -1 to +1 (MIX-2).
    std::string set_pan(std::size_t track, double pan, Gesture gesture = {});
    std::string set_mute(std::size_t track, bool mute);
    // Where the track's audio goes (TRK-20). It takes a new render graph. An output
    // that is not to be offered any more changes nothing, and the same goes for an input.
    void set_output(std::size_t track, engine::AudioOutput output);
    // The Audio Tracks it could go to, and the loop that Main, or the Group it is in,
    // would close.
    [[nodiscard]] std::vector<TrackChoice> output_tracks(std::size_t track) const;
    [[nodiscard]] std::string default_output_loop(std::size_t track) const;
    // What an Audio Track takes in, and where it taps that (TRK-23, TRK-24), whether
    // that is heard (TRK-25), and the tracks it could take.
    void set_input(std::size_t track, std::optional<engine::TrackId> from, engine::TapPoint tap);
    void set_hardware_input(std::size_t track, const std::string& name);
    void set_main_input(std::size_t track); // TRK-33
    void set_input_monitor(std::size_t track, engine::InputMonitor monitor);
    void set_placed_as_heard(std::size_t track, bool as_heard);
    // The track's delay (TRK-30), in the unit it has, within delay_limit(). Another
    // unit keeps the time, at the audio device's rate (48 kHz before there is one).
    void set_delay(std::size_t track, double amount);
    void set_delay_unit(std::size_t track, engine::TrackDelay::Unit unit);
    // How far a delay goes either way in a unit: 500 ms, or as many samples at the
    // device's rate *(proposed)*.
    [[nodiscard]] double delay_limit(engine::TrackDelay::Unit unit) const;
    // The control of a delay in a unit, `limit` either way.
    [[nodiscard]] static ControlSpec delay_control(engine::TrackDelay::Unit unit, double limit);
    // Each track is followed by the further outputs of its plugins (PLG-60), which are
    // taken with the second set_input(). Main's are not offered: they would close a loop.
    [[nodiscard]] std::vector<TrackChoice> input_tracks(std::size_t track) const;
    void set_input(std::size_t track, engine::TrackId from, engine::PluginOutput output);
    // The Send to the Return `to` (SEND-3, SEND-4): its level in dB, at most 0,
    // which stays while driven, and whether it takes the signal before the
    // fader. Throw std::out_of_range if there is no such Return.
    std::string set_send_level(std::size_t track, engine::TrackId to, double level_db,
                        Gesture gesture = {});
    void set_send_pre_fader(std::size_t track, engine::TrackId to, bool pre_fader);
    // What a Solo button does when pressed: soloes the track if it is not,
    // un-soloes it if it is (MIX-4). Soloing un-soloes the other tracks,
    // unless `add` is set (the modifier), when several tracks can be soloed.
    void toggle_solo(std::size_t track, bool add);
    // Makes a Return solo safe, or not any more (MIX-13). Throws
    // std::invalid_argument for a track that is not one.
    void toggle_solo_safe(std::size_t track);
    void set_main_volume_db(double volume_db, Gesture gesture = {});

    // Reads every meter from the engine and moves its display on by `seconds`
    // since the previous call (MIX-5). Call it at the view's refresh rate.
    void poll_meters(double seconds);
    // A track's meter as of the last poll; silent before the first. Throws
    // std::out_of_range if there is no such track.
    [[nodiscard]] MeterModel::View track_meter(std::size_t track) const;
    [[nodiscard]] MeterModel::View main_meter() const noexcept { return main_meter_.view(); }
    // Whether a track, or Main, was louder than -60 dBFS at the last poll: what the meter is
    // still falling from does not count (UI-105).
    [[nodiscard]] bool sounds(engine::TrackId track) const;
    // Clears a clip indicator (SIG-2).
    void reset_clip(std::size_t track);
    void reset_main_clip() noexcept { main_meter_.reset_clip(); }

    // The controls (UI-21). A volume control's value is in dB from
    // volume_floor_db, where it reads "-inf dB", to +6 dB; a pan control's is
    // in percent, -100 (left) to +100 (right). A mute is 0, or 1 while muted,
    // where a mapping's ends are set. A Send's is a volume's that ends at 0 dB
    // and starts at "-inf dB" (SEND-3). The functions convert between a
    // control's value and the mixer's; those of the volume are a Send's too.
    [[nodiscard]] static ControlSpec volume_control();
    [[nodiscard]] static ControlSpec pan_control();
    [[nodiscard]] static ControlSpec mute_control();
    [[nodiscard]] static ControlSpec send_control();
    [[nodiscard]] static double volume_from_control(double value) noexcept;
    [[nodiscard]] static double control_from_volume(double volume_db) noexcept;
    [[nodiscard]] static double pan_from_control(double value) noexcept { return value / 100.0; }
    [[nodiscard]] static double control_from_pan(double pan) noexcept { return pan * 100.0; }

private:
    using ModulationOf = std::function<ControlModulation(const engine::ModulationDestination&)>;
    using NameOf = std::function<const std::string&(engine::TrackId)>;
    [[nodiscard]] StripView strip(std::size_t track, const ModulationOf& modulation,
                                  const NameOf& name) const;
    [[nodiscard]] engine::TrackId id(std::size_t track) const;
    [[nodiscard]] OutputView output_of(const engine::Track& track) const;

    ProjectEditor& editor_;
    engine::Project& project_;
    engine::Engine& engine_;
    // The meters of the tracks as of the last poll, with the track each is for.
    std::vector<engine::TrackId> metered_;
    std::vector<MeterModel> track_meters_;
    MeterModel main_meter_;
    std::vector<engine::TrackId> sounding_;
};

} // namespace evenflow::app
