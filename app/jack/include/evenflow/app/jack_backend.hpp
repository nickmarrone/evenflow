// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/audio_session.hpp>

#include <string>

namespace evenflow::app {

// The JACK client as a candidate for AudioSession (IO-1): its ports are named
// after the user's input and output channels (IO-4, IO-6). The server owns the
// sample rate and buffer size, so the settings' own are ignored. Opening fails
// with the JackError's message when no server is reachable.
[[nodiscard]] BackendCandidate jack_candidate(std::string client_name);

} // namespace evenflow::app
