// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/parameter_panel_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include <chrono>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// What the lower area shows of the selected track in Perform (UI-103, UI-104): the controls
// chosen for it, and its Devices. Its controls are the same as those elsewhere in the
// window, and are set through the same models.
//
// They all must outlive it.
class PerformModel {
public:
    PerformModel(ProjectSession& session, engine::Engine& engine, MixerModel& mixer,
                 ChainModel& chain, ModulationModel& modulation);

    // One control, as large as Perform makes it.
    struct Control {
        engine::ModulationDestination destination;
        std::string name;
        // What it is on, where that is not told by its name: its Device, for a tooltip.
        std::string full_name;
        ControlSpec control;
        double value = 0.0; // as the control shows it
        ControlModulation modulation = {}; // in the control's units
        // A switch, or a list with these to choose from: the value is the place in here.
        bool is_switch = false;
        std::vector<std::string> choices = {};
        bool macro = false; // of the first Stack: it is there without being chosen
        bool mappable = false; // to the Source that is picked
    };

    // One Device of the chain.
    struct DeviceTile {
        engine::DeviceId id{};
        std::string name;
        std::optional<bool> on;     // none: it has no switch
        std::optional<bool> frozen; // none: it has no Freeze
        bool holds_sound = false;   // which can be cleared
        friend bool operator==(const DeviceTile&, const DeviceTile&) = default;
    };

    struct TrackHead {
        engine::TrackId track{};
        std::string name;
        std::string kind;
        std::optional<engine::Colour> colour = std::nullopt;
    };

    // The selected track, or Main; none, if neither is.
    [[nodiscard]] std::optional<TrackHead> track() const;
    // The Macros of the first Stack of its chain, then the controls chosen. One whose plugin
    // is not loaded is left out until it is.
    [[nodiscard]] std::vector<Control> controls() const;
    [[nodiscard]] std::vector<DeviceTile> devices() const;

    // Sets a control, in the units it shows. Taken over while a Range mapping drives it, as
    // it is everywhere (MOD-24). Returns why not, or nothing.
    std::string set(const engine::ModulationDestination& destination, double value,
                    Gesture gesture = {});
    // Gives the parameters that controllers have moved their new Base Values (MAP-5). What is
    // turned without a pause is one undo step. Call it regularly, before ProjectEditor::poll().
    void follow_controllers(std::chrono::steady_clock::time_point now
                            = std::chrono::steady_clock::now());
    static constexpr std::chrono::milliseconds turn_pause{1000};
    // Maps the picked Source to it (MOD-10).
    std::string map(const engine::ModulationDestination& destination);

    std::string set_device_on(engine::DeviceId device, bool on);
    std::string set_frozen(engine::DeviceId device, bool frozen);
    std::string clear_sound(engine::DeviceId device);
    // Of the whole track.
    std::string clear_sound();

    // What sounds though no clip plays it (UI-105): a track, or a Device that is frozen or
    // has a feedback of 100 % or more, which is listed also while a clip plays.
    struct Still {
        engine::TrackId track{};
        engine::DeviceId device{}; // none: the track's sound as a whole
        std::string name;          // the track's
        std::string what;          // "Delay, 104% feedback", "Reverb, frozen", "rings out"
        bool grows = false;        // it does not end by itself, and gets no quieter
        friend bool operator==(const Still&, const Still&) = default;
    };
    // `seconds` since the last call, which comes after MixerModel::poll_meters() at a rate
    // like its own. A track is there once it has sounded for `rings_after`, so that the end
    // of a clip is not taken for one, and goes when it has been silent for `quiet_after`.
    // One whose Device is listed is not listed itself, nor one that only passes on what
    // comes from another track.
    static constexpr double rings_after = 0.3;
    static constexpr double quiet_after = 0.5;
    [[nodiscard]] std::vector<Still> still_sounding(double seconds);
    // Clears it. A frozen Device is let go too, as one undo step.
    std::string clear(const Still& still);

    // *Show in Perform* (PRJ-43), for the menu of a control anywhere.
    struct Choice {
        bool offered = false; // it can be shown there
        bool shown = false;
        std::string why_not = {}; // it cannot be put there now
    };
    [[nodiscard]] Choice choice(const engine::ModulationDestination& destination) const;
    // Puts it in *Controls* of its track, or takes it out. A setting of the Project's own
    // Modulators goes to the selected track.
    std::string show_in_perform(const engine::ModulationDestination& destination, bool show);

private:
    [[nodiscard]] const engine::Track* selected() const;
    // Where it would go; none if there is no such track.
    [[nodiscard]] std::optional<engine::TrackId>
    place_of(const engine::ModulationDestination& destination) const;
    [[nodiscard]] ChainModel::Target target_of(const engine::ModulationDestination& destination) const;
    [[nodiscard]] std::optional<Control>
    control_of(const engine::ModulationDestination& destination, bool mapping) const;

    // Its clip plays, or something that goes into it is fed or sounds.
    [[nodiscard]] bool is_fed(const engine::Track& track) const;
    void list_devices(const engine::Track& track, std::vector<Still>& into) const;

    // How long a track has sounded with nothing to feed it, and then been silent.
    struct Ringing {
        engine::TrackId track{};
        double sounded = 0.0;
        double silent = 0.0;
    };

    ProjectSession& session_;
    engine::Engine& engine_;
    MixerModel& mixer_;
    ChainModel& chain_;
    ModulationModel& modulation_;
    ParameterSource parameters_;
    std::vector<Ringing> ringing_;
    // The turn of a controller that goes on, and when it last moved something.
    Gesture turn_;
    std::chrono::steady_clock::time_point turned_{};
};

} // namespace evenflow::app
