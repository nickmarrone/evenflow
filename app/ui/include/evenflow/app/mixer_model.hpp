// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/control_model.hpp>
#include <evenflow/app/meter_model.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// What the mixer strips show and do (UI-1, MIX-1..4, MIX-7), without any
// widgets: a strip for each track, in the Grid's order, and one for Main.
// Every change goes to the Project and is handed to the engine at once with
// Engine::update_mixer(), which needs no new render graph, so a fader can be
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
        // As for the volume, below.
        bool modulated = false;
        bool driven = false;
        std::optional<double> modulated_level_db;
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
    };
    // What an Audio Track takes in (TRK-23), and the name of the track it is from:
    // empty if none.
    struct InputView {
        engine::AudioInput chosen;
        std::string from;
    };
    // A track that could be an input or output of another. One that would close a loop
    // is not to be offered: `loop` then says which, and is empty otherwise (TRK-27).
    struct TrackChoice {
        engine::TrackId id{};
        std::string name;
        std::string loop;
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
        // Offsets move the volume, or a Range mapping sets it in place of the
        // control, which then cannot be moved (MOD-5, MOD-6). With either,
        // modulated_volume_db is what it is now, as the engine last rendered
        // it (none until it has).
        bool modulated = false;
        bool driven = false;
        std::optional<double> modulated_volume_db;
        // The same for the pan and the mute (MIX-6).
        bool pan_modulated = false;
        bool pan_driven = false;
        std::optional<double> modulated_pan;
        bool mute_modulated = false;
        bool mute_driven = false;
        std::optional<bool> modulated_mute;
        // One to each Return, in their order (SEND-2).
        std::vector<SendView> sends;
        OutputView output;
        // Empty for a track that takes none.
        std::optional<InputView> input;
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
    [[nodiscard]] double main_volume_db() const noexcept { return project_.main_volume_db(); }

    // Volume in dB, clamped to at most +6 (MIX-1); -infinity is silence. Does
    // nothing while a Range mapping drives it (MOD-5).
    void set_volume_db(std::size_t track, double volume_db, Gesture gesture = {});
    // Pan from -1 to +1 (MIX-2). Like the mute, it stays while driven.
    void set_pan(std::size_t track, double pan, Gesture gesture = {});
    void set_mute(std::size_t track, bool mute);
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
    void set_input_monitor(std::size_t track, bool monitor);
    [[nodiscard]] std::vector<TrackChoice> input_tracks(std::size_t track) const;
    // The Send to the Return `to` (SEND-3, SEND-4): its level in dB, at most 0,
    // which stays while driven, and whether it takes the signal before the
    // fader. Throw std::out_of_range if there is no such Return.
    void set_send_level(std::size_t track, engine::TrackId to, double level_db,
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
    [[nodiscard]] engine::TrackId id(std::size_t track) const;
    // "A > B > A", for the tracks of a loop; empty if there are none.
    [[nodiscard]] std::string loop_text(const std::vector<engine::TrackId>& loop) const;
    [[nodiscard]] OutputView output_of(const engine::Track& track) const;

    ProjectEditor& editor_;
    engine::Project& project_;
    engine::Engine& engine_;
    // The meters of the tracks as of the last poll, with the track each is for.
    std::vector<engine::TrackId> metered_;
    std::vector<MeterModel> track_meters_;
    MeterModel main_meter_;
};

} // namespace evenflow::app
