// SPDX-License-Identifier: AGPL-3.0-or-later

#include "next_action_node.hpp"

#include "render_graph.hpp"
#include "track_player.hpp"

#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/next_action.hpp>
#include <evenflow/engine/next_outcome.hpp>

#include <algorithm>
#include <vector>

namespace evenflow::engine {
namespace {

using Choice = NextActionNode::Choice;

// One of a run: a clip, or a Scene.
struct Candidate {
    std::uint64_t id = 0;
    bool active = true;
};
using Run = std::vector<Candidate>;

// The one that is `step` from the one at `at`, passing over those that are not active, and
// round from either end to the other; that one itself if there is no other.
std::uint64_t neighbour(const Run& run, std::size_t at, std::ptrdiff_t step)
{
    const auto count = static_cast<std::ptrdiff_t>(run.size());
    auto place = static_cast<std::ptrdiff_t>(at);
    for (std::ptrdiff_t tried = 1; tried < count; ++tried) {
        place = (place + step + count) % count;
        if (run[static_cast<std::size_t>(place)].active) {
            return run[static_cast<std::size_t>(place)].id;
        }
    }
    return run[at].id;
}

// The first or, from the other end, the last that is active.
std::uint64_t end_of(const Run& run, std::size_t at, bool last)
{
    for (std::size_t n = 0; n < run.size(); ++n) {
        const Candidate& one = run[last ? run.size() - 1 - n : n];
        if (one.active) {
            return one.id;
        }
    }
    return run[at].id;
}

// The clip in the Scene that `choice` names; an empty Slot does as when its Scene is
// launched (GRID-40).
Choice jump(const Project& project, const Track& track, SceneId scene)
{
    const auto& scenes = project.scenes();
    const auto found = std::ranges::find(scenes, scene, &Scene::id);
    const auto position = static_cast<std::size_t>(found - scenes.begin());
    if (found == scenes.end() || position >= track.slots.size()) {
        return {};
    }
    const Slot& slot = track.slots[position];
    if (slot.empty()) {
        return {.kind = slot.stop_mark ? Choice::Kind::stop : Choice::Kind::play_on};
    }
    if (!(slot.clip ? slot.clip->active : slot.midi_clip->active)) {
        return {}; // which launching does nothing with
    }
    return {.kind = Choice::Kind::launch,
            .target = static_cast<std::uint64_t>(slot.clip ? slot.clip->id : slot.midi_clip->id)};
}

// What `choice` does for the one of `run` at `at`; `jump(scene)` says what a jump does.
template <typename Jump>
Choice compile(const Run& run, std::size_t at, const NextAction::Choice& choice, const Jump& jump)
{
    const auto launch = [](std::uint64_t id) {
        return Choice{.kind = Choice::Kind::launch, .target = id};
    };
    switch (choice.what) {
    case NextChoice::play_on: return {};
    case NextChoice::stop: return {.kind = Choice::Kind::stop};
    case NextChoice::again: return launch(run[at].id);
    case NextChoice::previous: return launch(neighbour(run, at, -1));
    case NextChoice::next: return launch(neighbour(run, at, 1));
    case NextChoice::first: return launch(end_of(run, at, false));
    case NextChoice::last: return launch(end_of(run, at, true));
    case NextChoice::any: return {.kind = Choice::Kind::any};
    case NextChoice::other: return {.kind = Choice::Kind::other};
    case NextChoice::jump: return jump(choice.scene);
    }
    return {};
}

template <typename Jump>
NextActionNode compile(const Run& run, std::size_t first, std::size_t at, const NextAction& action,
                       Tick length, const Jump& jump)
{
    if (!action.on) {
        return {};
    }
    return {.on = true,
            .a = compile(run, at, action.a, jump),
            .b = compile(run, at, action.b, jump),
            .chance = action.chance / 100.0,
            .times = action.times,
            .length = action.fixed ? action.length.value_or(length) : 0,
            .run_first = first,
            .run_count = run.size()};
}

} // namespace

void compile_next_actions(const Project& project, const Track& track, std::span<ClipNode> clips)
{
    if (!project.next_actions()) {
        return;
    }
    std::size_t first = 0; // of the run, among `clips`
    std::size_t scene = 0;
    while (first < clips.size() && scene < track.slots.size()) {
        std::size_t count = 0;
        while (scene + count < track.slots.size() && !track.slots[scene + count].empty()) {
            ++count;
        }
        Run run;
        for (const ClipNode& clip : clips.subspan(first, count)) {
            run.push_back({.id = static_cast<std::uint64_t>(clip.id), .active = clip.active});
        }
        for (std::size_t at = 0; at < count; ++at) {
            const Slot& slot = track.slots[scene + at];
            const TimeSignature signature =
                (slot.clip ? slot.clip->time_signature : slot.midi_clip->time_signature)
                    .value_or(project.time_signature());
            clips[first + at].next = compile(
                run, first, at, slot.clip ? slot.clip->next_action : slot.midi_clip->next_action,
                signature.ticks_per_bar(),
                [&](SceneId to) { return jump(project, track, to); });
        }
        first += count;
        scene += count + 1; // past the empty Slot that ends it
    }
}

std::optional<NextOutcome> next_outcome(const Project& project, const Track& track,
                                        std::size_t scene)
{
    const auto& slots = track.slots;
    if (!project.next_actions() || scene >= slots.size() || slots[scene].empty()) {
        return std::nullopt;
    }
    const Slot& slot = slots[scene];
    const NextAction& action = slot.clip ? slot.clip->next_action : slot.midi_clip->next_action;
    if (!action.on) {
        return std::nullopt;
    }
    // The positions of the run stand for its clips.
    std::size_t first = scene;
    while (first > 0 && !slots[first - 1].empty()) {
        --first;
    }
    Run run;
    for (std::size_t at = first; at < slots.size() && !slots[at].empty(); ++at) {
        run.push_back({.id = at, .active = slots[at].clip ? slots[at].clip->active
                                                          : slots[at].midi_clip->active});
    }
    const auto jump_to = [&](SceneId to) {
        Choice choice = jump(project, track, to);
        if (choice.kind == Choice::Kind::launch) {
            const auto found = std::ranges::find(project.scenes(), to, &Scene::id);
            choice.target = static_cast<std::uint64_t>(found - project.scenes().begin());
        }
        return choice;
    };
    const Choice a = compile(run, scene - first, action.a, jump_to);
    const Choice b = compile(run, scene - first, action.b, jump_to);
    if (a != b && action.chance > 0 && action.chance < 100) {
        return NextOutcome{NextOutcome::Kind::by_chance};
    }
    const Choice& sure = action.chance > 0 ? a : b;
    switch (sure.kind) {
    case Choice::Kind::play_on: return NextOutcome{NextOutcome::Kind::play_on};
    case Choice::Kind::stop: return NextOutcome{NextOutcome::Kind::stop};
    case Choice::Kind::launch:
        return NextOutcome{NextOutcome::Kind::launch, static_cast<std::size_t>(sure.target)};
    case Choice::Kind::any:
    case Choice::Kind::other: break;
    }
    return NextOutcome{NextOutcome::Kind::by_chance};
}

void compile_next_actions(const Project& project, std::span<SceneNode> scenes)
{
    if (!project.next_actions()) {
        return;
    }
    const auto holds_a_clip = [&](std::size_t scene) {
        return std::ranges::any_of(project.tracks(), [scene](const Track& track) {
            return scene < track.slots.size() && !track.slots[scene].empty();
        });
    };
    const auto jump = [&](SceneId to) {
        const bool there = std::ranges::find(project.scenes(), to, &Scene::id)
                           != project.scenes().end();
        return Choice{.kind = there ? Choice::Kind::launch : Choice::Kind::play_on,
                      .target = static_cast<std::uint64_t>(to)};
    };
    std::size_t first = 0;
    while (first < scenes.size()) {
        std::size_t count = 0;
        Run run;
        while (first + count < scenes.size() && holds_a_clip(first + count)) {
            run.push_back({.id = static_cast<std::uint64_t>(scenes[first + count].id)});
            ++count;
        }
        if (count == 0) {
            // An empty Scene is in no run, and all but itself is out of its reach.
            run.push_back({.id = static_cast<std::uint64_t>(scenes[first].id)});
            count = 1;
        }
        for (std::size_t at = 0; at < count; ++at) {
            const Scene& scene = project.scenes()[first + at];
            const TimeSignature signature =
                scene.time_signature.value_or(project.time_signature());
            scenes[first + at].next =
                compile(run, first, at, scene.next_action, 4 * signature.ticks_per_bar(), jump);
        }
        first += count;
    }
}

double chance(std::uint64_t id, std::uint64_t question, std::uint64_t draw) noexcept
    EVENFLOW_REALTIME
{
    constexpr double below_one = 0x1.fffffffffffffp-1;
    // A series of its own for each question.
    return std::min((random_value(id * 2 + question, draw) + 1.0) / 2.0, below_one);
}

bool can_play(const ClipNode& clip) noexcept EVENFLOW_REALTIME
{
    return clip.active;
}

bool can_play(const SceneNode&) noexcept EVENFLOW_REALTIME
{
    return true;
}

} // namespace evenflow::engine
