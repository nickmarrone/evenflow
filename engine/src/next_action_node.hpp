// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Next Action of a clip or a Scene as compiled: all it can lead to is known, but for a
// choice at random, which is drawn as it plays.

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

namespace evenflow::engine {

struct ClipNode;
struct SceneNode;

struct NextActionNode {
    struct Choice {
        // any and other: one of the run, or one but this.
        enum class Kind : std::uint8_t { play_on, stop, launch, any, other };
        Kind kind = Kind::play_on;
        std::uint64_t target = 0; // for launch: the id of the clip or Scene
        friend bool operator==(const Choice&, const Choice&) noexcept = default;
    };
    bool on = false;
    Choice a;
    Choice b;
    double chance = 1.0; // of a
    int times = 1;
    Tick length = 0; // how long after the launch it is due; 0: linked (NEXT-5)
    // The run: where the first of it is among the track's clips, or the Scenes, and how many
    // it has.
    std::size_t run_first = 0;
    std::size_t run_count = 0;

    friend bool operator==(const NextActionNode&, const NextActionNode&) noexcept = default;
};

// UI thread. `clips` are the track's as compiled, one for each Slot that is filled, in
// their order.
void compile_next_actions(const Project& project, const Track& track, std::span<ClipNode> clips);

// The same for the Scenes, for which a run is of those that hold a clip (NEXT-10).
void compile_next_actions(const Project& project, std::span<SceneNode> scenes);

// From 0 to below 1: the answer to one of the questions of the `draw`th draw for the clip or
// Scene `id`, always the same (NEXT-14).
[[nodiscard]] double chance(std::uint64_t id, std::uint64_t question, std::uint64_t draw) noexcept
    EVENFLOW_REALTIME;

// Whether a choice at random can fall on it.
[[nodiscard]] bool can_play(const ClipNode& clip) noexcept EVENFLOW_REALTIME;
[[nodiscard]] bool can_play(const SceneNode& scene) noexcept EVENFLOW_REALTIME;

// What `next`, of the clip or Scene `id`, does in the end: play_on, stop, or launch. `all` are
// the track's clips, or the Scenes.
template <typename Node>
[[nodiscard]] NextActionNode::Choice
draw_next(const NextActionNode& next, std::uint64_t id, std::span<const Node> all,
          std::uint64_t draw) noexcept EVENFLOW_REALTIME
{
    using Choice = NextActionNode::Choice;
    const Choice choice = chance(id, 0, draw) < next.chance ? next.a : next.b;
    if (choice.kind != Choice::Kind::any && choice.kind != Choice::Kind::other) {
        return choice;
    }
    const std::size_t first = std::min(next.run_first, all.size());
    const auto run = all.subspan(first, std::min(next.run_count, all.size() - first));
    const auto fits = [&](const Node& one) noexcept EVENFLOW_REALTIME {
        return can_play(one)
               && (choice.kind == Choice::Kind::any || static_cast<std::uint64_t>(one.id) != id);
    };
    std::size_t count = 0;
    for (const Node& one : run) {
        count += fits(one) ? 1U : 0U;
    }
    std::uint64_t drawn = id; // the only one: Again (NEXT-4)
    auto left = static_cast<std::size_t>(chance(id, 1, draw) * static_cast<double>(count));
    for (const Node& one : run) {
        if (fits(one) && left-- == 0) {
            drawn = static_cast<std::uint64_t>(one.id);
            break;
        }
    }
    return {.kind = Choice::Kind::launch, .target = drawn};
}

} // namespace evenflow::engine
