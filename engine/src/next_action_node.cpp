// SPDX-License-Identifier: AGPL-3.0-or-later

#include "next_action_node.hpp"

#include "track_player.hpp"

#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/next_action.hpp>

#include <algorithm>

namespace evenflow::engine {
namespace {

using Choice = NextActionNode::Choice;

// The clip among `run` that is `step` from the one at `at`, passing over those that are not
// active, and round from either end to the other; that one itself if there is no other.
ClipId neighbour(std::span<const ClipNode> run, std::size_t at, std::ptrdiff_t step)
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
ClipId end_of(std::span<const ClipNode> run, std::size_t at, bool last)
{
    for (std::size_t n = 0; n < run.size(); ++n) {
        const ClipNode& clip = run[last ? run.size() - 1 - n : n];
        if (clip.active) {
            return clip.id;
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
    return {.kind = Choice::Kind::launch, .clip = slot.clip ? slot.clip->id : slot.midi_clip->id};
}

Choice compile(const Project& project, const Track& track, std::span<const ClipNode> run,
               std::size_t at, const NextAction::Choice& choice)
{
    const auto launch = [](ClipId clip) {
        return Choice{.kind = Choice::Kind::launch, .clip = clip};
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
    case NextChoice::jump: return jump(project, track, choice.scene);
    }
    return {};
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
        const std::span<ClipNode> run = clips.subspan(first, count);
        for (std::size_t at = 0; at < count; ++at) {
            const Slot& slot = track.slots[scene + at];
            const NextAction& action = slot.clip ? slot.clip->next_action
                                                 : slot.midi_clip->next_action;
            if (!action.on) {
                continue;
            }
            const TimeSignature signature =
                (slot.clip ? slot.clip->time_signature : slot.midi_clip->time_signature)
                    .value_or(project.time_signature());
            run[at].next = {
                .on = true,
                .a = compile(project, track, run, at, action.a),
                .b = compile(project, track, run, at, action.b),
                .chance = action.chance / 100.0,
                .times = action.times,
                .length = action.fixed ? action.length.value_or(signature.ticks_per_bar()) : 0,
                .run_first = first,
                .run_count = count};
        }
        first += count;
        scene += count + 1; // past the empty Slot that ends it
    }
}

NextActionNode::Choice draw_next(const ClipNode& clip, std::span<const ClipNode> clips,
                                 std::uint64_t draw) noexcept EVENFLOW_REALTIME
{
    const NextActionNode& next = clip.next;
    // From 0 to below 1, in a series of its own for each clip and each question.
    const auto chance = [&](std::uint64_t question) noexcept EVENFLOW_REALTIME {
        constexpr double below_one = 0x1.fffffffffffffp-1;
        const std::uint64_t series = static_cast<std::uint64_t>(clip.id) * 2 + question;
        return std::min((random_value(series, draw) + 1.0) / 2.0, below_one);
    };
    Choice choice = chance(0) < next.chance ? next.a : next.b;
    if (choice.kind != Choice::Kind::any && choice.kind != Choice::Kind::other) {
        return choice;
    }
    const auto run = clips.subspan(std::min(next.run_first, clips.size()),
                                   std::min(next.run_count, clips.size() - std::min(next.run_first, clips.size())));
    const auto fits = [&](const ClipNode& one) noexcept EVENFLOW_REALTIME {
        return one.active && (choice.kind == Choice::Kind::any || one.id != clip.id);
    };
    std::size_t count = 0;
    for (const ClipNode& one : run) {
        count += fits(one) ? 1U : 0U;
    }
    ClipId drawn = clip.id; // the only one: Again (NEXT-4)
    auto left = static_cast<std::size_t>(chance(1) * static_cast<double>(count));
    for (const ClipNode& one : run) {
        if (fits(one) && left-- == 0) {
            drawn = one.id;
            break;
        }
    }
    return {.kind = Choice::Kind::launch, .clip = drawn};
}

} // namespace evenflow::engine
