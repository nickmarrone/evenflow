// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Whether an edit changes what is being rendered in the background (FRZ-7, BNC-1).

#include <evenflow/engine/project.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

// What the sound of some tracks is made from, as the Project was when rendering them began: their
// clips and Devices, all that moves those, the tracks that they hear, and how time runs. What is
// only for the eye is not in it, nor what only plays live, and neither are the strips of tracks that
// are taken before theirs and hear no other.
//
// Where it is not certain what they hear, such as after a mapping to the Project's own Modulators
// from a track, all tracks count.
class RenderedFrom {
public:
    enum class Tap : std::uint8_t { before_strip, after_strip };

    RenderedFrom() = default; // of no tracks, which no edit changes
    RenderedFrom(const Project& project, std::vector<TrackId> tracks, Tap tap);

    // Whether the same would come out if they were rendered from this. False once one is gone.
    [[nodiscard]] bool same_in(const Project& project) const;

private:
    struct Contents {
        // Those rendered and those heard, and Main where it can be heard.
        std::vector<const Track*> tracks{};
        std::vector<TrackId> soloed{}; // where that counts
        bool strips = false;           // whether those of the tracks are heard
        TempoMap song{};
        ChosenTuning tuning{};
        std::optional<Scale> scale{};
        std::vector<Groove> grooves{};
        double groove_amount = 0.0;
        double cv_limit = 0.0;
        std::optional<Crossfader> crossfader{};
        std::vector<Modulator> modulators{};
        std::vector<ModulationAmount> amounts{};
        std::vector<AutomationLane> lanes{};
        std::vector<NotesCable> cables{};
        friend bool operator==(const Contents&, const Contents&) = default;
    };
    [[nodiscard]] static Contents contents_of(const Project& project,
                                              std::span<const TrackId> tracks, Tap tap);

    std::vector<TrackId> ids_;
    Tap tap_ = Tap::before_strip;
    Contents was_;              // but for the tracks:
    std::vector<Track> tracks_; // as they were
};

} // namespace evenflow::engine
