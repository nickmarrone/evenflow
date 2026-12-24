// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <string>

namespace evenflow::app {

// What holds back a track that is played live, and by how much (LAT-8): "+20 ms by Reverb".
// Empty if nothing does, or if it is not played live.
[[nodiscard]] std::string held_back_text(const engine::Engine& engine,
                                         const engine::Project& project, engine::TrackId track);

// How much that is in all, where there is no room for more: "+20 ms".
[[nodiscard]] std::string held_back_in_all(const engine::Engine& engine, engine::TrackId track);

} // namespace evenflow::app
