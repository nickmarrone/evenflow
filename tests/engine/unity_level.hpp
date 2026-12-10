// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// For tests about playback rather than mixing: a centred track is 3 dB down
// (MIX-2), so these tests raise each track's volume by the same 3 dB and see
// every clip at its own level.

#include <evenflow/engine/project.hpp>

#include <cmath>

namespace evenflow::test {

// The volume that cancels the centre's pan gain: 20 * log10(sqrt(2)) dB.
inline const double centre_compensation_db = 10.0 * std::log10(2.0);

// Adds an Audio Track whose output, at the centre, is its clips' own level.
inline engine::TrackId add_unity_track(engine::Project& project, const std::string& name)
{
    const engine::TrackId track = project.add_audio_track(name);
    project.set_track_volume(track, centre_compensation_db);
    return track;
}

} // namespace evenflow::test
