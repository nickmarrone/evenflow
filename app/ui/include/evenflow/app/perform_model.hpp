// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/parameter_panel_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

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
    // Maps the picked Source to it (MOD-10).
    std::string map(const engine::ModulationDestination& destination);

    std::string set_device_on(engine::DeviceId device, bool on);
    std::string set_frozen(engine::DeviceId device, bool frozen);
    std::string clear_sound(engine::DeviceId device);
    // Of the whole track.
    std::string clear_sound();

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

    ProjectSession& session_;
    engine::Engine& engine_;
    MixerModel& mixer_;
    ChainModel& chain_;
    ModulationModel& modulation_;
    ParameterSource parameters_;
};

} // namespace evenflow::app
