// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Reverse (TED-10): an audio clip that plays backwards has all its positions in its audio the
// other way round, frame `n` being the `n`th from the end, so that every other edit is the same
// for it. The file, and AudioClip::audio, stay as they are.

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/project.hpp>

#include <optional>

namespace evenflow::engine {

// The clip, turned round so that it plays the same backwards in the same time; doing it again
// gives it as it was. `plays_for`: how many ticks it plays, for one with a loop on the
// Timeline. What it plays before its loop comes round, and not in the loop, is played only if it
// never comes round. Throws std::invalid_argument for a clip that is offline.
void reverse(AudioClip& clip, std::optional<Tick> plays_for = std::nullopt);
// An audio clip on the Timeline, with its fades.
void reverse(TimelineClip& clip);

// The same audio, backwards.
[[nodiscard]] AudioData reversed(const AudioData& audio);

} // namespace evenflow::engine
