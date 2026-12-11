// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace evenflow::app {

// What the chain area of the detail area shows and does (UI-4, TRK-1, PLG-4):
// the selected track's Instrument, and the edits that put one on a MIDI Track,
// replace it and take it away. Without widgets.
//
// Every edit goes to the Project, which counts as an unsaved change (UI-20),
// and is handed to the engine at once, so the Instrument loads and plays from
// then on (PLG-13).
//
// A picker can stay open while the selection moves, tracks are deleted or
// another Project is opened. It keeps a Target, the track's id and the
// Project's generation, and the edit looks the track up by them when it is
// made, doing nothing, and saying why, if it is gone.
//
// An Instrument that is not installed stays in the Project and is shown as not
// found (PLG-50).
//
// UI thread only. The session, the engine and the catalog must outlive it.
class ChainModel {
public:
    ChainModel(ProjectSession& session, engine::Engine& engine, const PluginCatalog& catalog);

    // A track, by identity, in the Project that was open when it was made.
    struct Target {
        std::uint64_t project = 0;
        engine::TrackId track{};
        friend bool operator==(const Target&, const Target&) noexcept = default;
    };

    struct View {
        // False when no track is selected: there is no chain to show.
        bool shown = false;
        Target target;
        std::string track_name;
        // A MIDI Track has an Instrument position (TRK-1); an Audio Track does not.
        bool takes_instrument = false;
        // The Instrument on the track, if it has one, and its plugin id (the
        // picker ticks it).
        std::optional<InstrumentStatus> instrument;
        std::string instrument_id;
    };

    // The chain of the selected track: of the clip's or Slot's track too,
    // while there is no editor for the clip itself.
    [[nodiscard]] View view() const;

    // Puts the instrument on the track, replacing the one there. Returns an
    // empty string, or a message for the user saying why not.
    std::string choose_instrument(const Target& target, const InstrumentChoice& choice);
    // Takes the track's Instrument away. Returns an empty string, or a message.
    std::string remove_instrument(const Target& target);

private:
    // The track, or null if the Project is not the one the target is from or
    // the track is gone.
    [[nodiscard]] const engine::Track* find(const Target& target) const;

    ProjectSession& session_;
    engine::Engine& engine_;
    const PluginCatalog& catalog_;
};

} // namespace evenflow::app
