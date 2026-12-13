// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_session.hpp>
#include <evenflow/app/status_model.hpp>
#include <evenflow/engine/engine.hpp>

#include <cstdint>

namespace evenflow::app {

// The work the app does regularly on the UI thread, whatever is on screen:
//
// - frees what the audio thread has finished with, and puts plugins that have
//   loaded in the background in play (PLG-13);
// - takes what plugins did to their own parameters, such as when the user moves a
//   control in a plugin's editor, so that the app has their values (PLG-22), and
//   tells the session which parameter that control is for (PLG-21);
// - keeps the status up to date (UI-22): the problems the engine posts, and
//   the ones that hold in the open Project (missing media and plugins,
//   refused plugin state, a failing autosave). When another Project is
//   opened, the problems of the one before leave the status; the app's own,
//   such as an audio device that does not work, stay.
//
// UI thread only. The engine, the session and the status must outlive it.
class Upkeep {
public:
    Upkeep(engine::Engine& engine, ProjectSession& session, StatusModel& status);

    // Call it about ten times a second.
    void tick() noexcept;

private:
    void follow_status();

    engine::Engine& engine_;
    ProjectSession& session_;
    StatusModel& status_;
    // The Project the status is about (ProjectSession::generation()).
    std::uint64_t generation_;
};

} // namespace evenflow::app
