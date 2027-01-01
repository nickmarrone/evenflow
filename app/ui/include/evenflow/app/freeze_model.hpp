// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/bouncer.hpp>
#include <evenflow/app/freezer.hpp>
#include <evenflow/app/project_editor.hpp>

#include <string>
#include <vector>

namespace evenflow::engine {
class Engine;
}

namespace evenflow::app {

// What the window *Bounce* begins with.
struct BounceOffer {
    engine::BounceChoice choice;
    std::string what;     // "3 clips", "Pad", "Pad and 2 others"
    bool several = false; // clips on the Timeline of a track, which can become one
    bool loops = false;   // a clip in a Slot that is looped
};
// Of a clip in a Slot; of the clips or the time selected on the Timeline; and of whole tracks,
// Groups with all that is in them.
[[nodiscard]] BounceOffer offer_of_clip(const engine::Project& project, engine::ClipId clip);
[[nodiscard]] BounceOffer offer_of_spans(const engine::Project& project,
                                         std::vector<engine::TrackSpan> spans);
[[nodiscard]] BounceOffer offer_of_tracks(const engine::Project& project,
                                          const std::vector<engine::TrackId>& tracks);

// What the window shows of Freeze and Bounce (UI-164), and what its menus do.
//
// UI thread only. All it is given must outlive it.
class FreezeModel {
public:
    FreezeModel(ProjectEditor& editor, engine::Engine& engine);

    // How a track stands. What was rendered at another tempo is stretched (FRZ-5); of what is
    // missing nothing is heard until it is made again (FRZ-9).
    enum class State { not_frozen, waits, freezing, frozen, stretched, missing };
    [[nodiscard]] State state(engine::TrackId track) const;
    // That in words, "Freezing 40 %"; nothing for one that is not frozen.
    [[nodiscard]] std::string words(engine::TrackId track) const;

    // Of these tracks and what is in the Groups among them.
    [[nodiscard]] bool can_freeze(const std::vector<engine::TrackId>& tracks) const;
    [[nodiscard]] bool can_unfreeze(const std::vector<engine::TrackId>& tracks) const;
    // They return what there is to say. Freeze takes those that are not frozen, and Freeze
    // again those that are.
    std::string freeze(const std::vector<engine::TrackId>& tracks);
    std::string freeze_again(const std::vector<engine::TrackId>& tracks);
    std::string unfreeze(const std::vector<engine::TrackId>& tracks);

    // What the card in place of its first Device says: "Made at 124 BPM, now 126", or why it may
    // sound different (FRZ-6); nothing if there is nothing to say.
    [[nodiscard]] std::string remark(engine::TrackId track) const;

    std::string bounce(const engine::BounceChoice& choice, const engine::BounceSettings& settings);
    [[nodiscard]] std::string bounce_refusal(const engine::BounceChoice& choice,
                                             const engine::BounceSettings& settings) const
    {
        return engine::bounce_refusal(project_, choice, settings);
    }

    // Freezing or bouncing goes on, and of all of it so much is done.
    [[nodiscard]] bool busy() const { return freezer_.running() || bouncer_.running(); }
    [[nodiscard]] double progress() const;
    [[nodiscard]] std::string progress_words() const; // "Freezing Pad, 40 %"
    void cancel();

    // Call regularly. Returns what there is to say.
    std::string poll();
    // Makes again what is missing of the frozen tracks, once a Project is open (FRZ-9).
    std::string make_missing();

private:
    [[nodiscard]] std::vector<engine::TrackId>
    those(const std::vector<engine::TrackId>& tracks, bool frozen) const;
    std::string begin(const std::vector<engine::TrackId>& tracks);

    engine::Project& project_;
    Freezer freezer_;
    Bouncer bouncer_;
    std::string doubt_; // of what is being frozen
};

} // namespace evenflow::app
