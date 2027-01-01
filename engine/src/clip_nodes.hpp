// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the clips of a track are to the render graph: which part of which sound plays, how it is
// stretched, sliced and faded, and which notes. It needs the track, and nothing of the graph.
// UI thread; allocates. Internal.

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/slot_recording.hpp>
#include <evenflow/engine/stretch.hpp>

#include "clip_player.hpp"
#include "timeline_runs.hpp"

#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace evenflow::engine {

// Gives the audio a clip plays: the clip's own, or a copy converted to the
// device's sample rate (AUD-5), or backwards (TED-10). Needs a clip that is not offline.
struct SelectedAudio {
    std::shared_ptr<const AudioData> audio;
    // What it plays the other way round, if that was played: only to compare with.
    const AudioData* turned = nullptr;
};
using AudioSelector = std::function<SelectedAudio(const AudioClip&)>;

// Gives the stretchers of a track that holds a clip in Smooth (AUD-30),
// the same for the track and pitch setting (AUD-43) in every graph; or null, and the clip plays with
// Tape.
using StretcherSelector =
    std::function<std::shared_ptr<StretcherPool>(TrackId, const PitchSetting&)>;

// The notes of a clip as they play. `begins`: where in it a groove begins (GRV-7).
[[nodiscard]] MidiClipNode notes_node(const Project& project, const MidiClip& clip, Tick begins);

class ClipCompiler {
public:
    // Each clip plays the audio `select` returns for its own, and one in Smooth plays through
    // the stretchers that `stretchers` gives for its track (none: with Tape). All three have to
    // outlive this.
    ClipCompiler(const Project& project, const AudioSelector& select,
                 const StretcherSelector& stretchers)
        : project_(project), select_(select), stretchers_(stretchers)
    {
    }

    // Those in its Slots, from the first Scene on, then what plays from `recordings` into
    // Slots of it until its clip is in the Project.
    [[nodiscard]] std::vector<ClipNode>
    grid(const Track& track, std::span<const std::shared_ptr<SlotRecording>> recordings) const;
    [[nodiscard]] TimelineRuns timeline(const Track& track) const;

private:
    [[nodiscard]] AudioClipNode sound_of(const Track& track, const AudioClip& clip,
                                         Tick groove_begins) const;

    const Project& project_;
    const AudioSelector& select_;
    const StretcherSelector& stretchers_;
};

} // namespace evenflow::engine
