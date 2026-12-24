// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/project.hpp>

#include <cstddef>

namespace evenflow::engine {

// What a track that is played live waits for on its way to the speakers (LAT-8).
struct HeldBack {
    std::size_t frames = 0;
    TrackId by{}; // the Return that it sends to and that is late itself; none for Main's Devices
};

} // namespace evenflow::engine
