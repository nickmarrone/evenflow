// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Copy and Paste (PRJ-42): what was last copied, and where it goes.

#include <evenflow/app/copied_clips.hpp>

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/modulator.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/project.hpp>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <filesystem>
#include <functional>
#include <variant>
#include <vector>

namespace evenflow::engine {
class Engine;
}

namespace evenflow::app {

class ChainModel;
class ProjectSession;

// Tracks, clips, notes, neighbouring devices of a chain, a Layer or a Modulator, as they were when they
// were copied: what is pasted does not change with the original, nor go with it. Its ids
// are only good in the Project they are from, so it lives no longer than that is open.
//
// UI thread only.
class Clipboard {
public:
    Clipboard(ProjectSession& session, engine::Engine& engine, ChainModel& chain);

    // Each takes the place of what was there, and returns why it could not, or nothing.
    // Reading the plugins' states asks their Sandboxes.
    std::string copy_tracks();                      // those selected in the Grid
    std::string copy_devices();                     // those selected in the chain shown
    std::string copy_layer(engine::LayerId layer);
    std::string copy_modulator(engine::ModulatorId modulator);
    void copy_clips(CopiedClips clips); // from Slots or the Timeline
    // Those, if they were copied last, for the Timeline to paste; paste() puts them into Slots.
    [[nodiscard]] const CopiedClips* clips() const noexcept;
    void copy_notes(std::vector<engine::MidiNote> notes);
    // Those, if they were copied last, for the note editor to paste (NOTE-12): paste() cannot.
    [[nodiscard]] const std::vector<engine::MidiNote>* notes() const noexcept;

    // Calls `visit` with each audio file that Paste may need.
    void for_each_media_file(const std::function<void(const std::filesystem::path&)>& visit) const;

    // What Paste would paste, such as "Tracks" or "LFO"; empty if there is nothing.
    [[nodiscard]] std::string holds() const;

    // Pastes in one undo step, and selects what it pasted: tracks after those selected, or
    // else after the others; devices after those selected in the chain shown, or else at
    // its end; a Layer after the one shown; a Modulator to the Stack shown, or else to
    // the selected track or Main, or else to the Project. Returns why it could not, or
    // nothing.
    std::string paste();
    // The Modulator the last paste() made, if it made one, for the panel to select.
    [[nodiscard]] std::optional<engine::ModulatorId> pasted_modulator() const noexcept
    {
        return pasted_modulator_;
    }

private:
    using Tracks = std::vector<engine::TrackId>;
    using Devices = std::vector<engine::DeviceId>;
    using Notes = std::vector<engine::MidiNote>;
    using What =
        std::variant<Tracks, Devices, engine::LayerId, engine::ModulatorId, CopiedClips, Notes>;
    struct Held {
        // The whole Project as it was: its audio is shared.
        engine::Project from;
        What what;
        std::map<engine::DeviceId, engine::PluginStates> states{};
    };
    void hold(What what, const std::vector<const std::vector<engine::Device>*>& chains);
    std::string paste_modulator(engine::ModulatorId modulator);

    ProjectSession& session_;
    engine::Engine& engine_;
    ChainModel& chain_;
    std::unique_ptr<Held> held_;
    std::optional<engine::ModulatorId> pasted_modulator_;
};

} // namespace evenflow::app
