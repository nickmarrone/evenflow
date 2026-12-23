// SPDX-License-Identifier: AGPL-3.0-or-later

#include "scene_player.hpp"

#include "render_graph.hpp"

#include <algorithm>

namespace evenflow::engine {
namespace {

const SceneNode* find(std::span<const SceneNode> scenes, std::uint64_t id) noexcept
    EVENFLOW_REALTIME
{
    for (const SceneNode& scene : scenes) {
        if (static_cast<std::uint64_t>(scene.id) == id) {
            return &scene;
        }
    }
    return nullptr;
}

} // namespace

void ScenePlayer::launch(SceneId scene, const LaunchQuantization& quantization) noexcept
    EVENFLOW_REALTIME
{
    waiting_ = Waiting{.scene = scene, .quantization = quantization};
}

void ScenePlayer::stop_all(const LaunchQuantization& quantization) noexcept EVENFLOW_REALTIME
{
    waiting_ = Waiting{.scene = std::nullopt, .quantization = quantization};
}

void ScenePlayer::cancel() noexcept EVENFLOW_REALTIME
{
    waiting_.reset();
}

void ScenePlayer::cancel(SceneId scene) noexcept EVENFLOW_REALTIME
{
    if (waiting_ && waiting_->scene == scene) {
        waiting_.reset();
    }
}

void ScenePlayer::reset() noexcept EVENFLOW_REALTIME
{
    waiting_.reset();
    playing_.reset();
    draws_ = 0;
}

std::optional<Tick> ScenePlayer::due_at(const TransportBlock& block) const noexcept
    EVENFLOW_REALTIME
{
    if (!playing_ || !next_.on) {
        return std::nullopt;
    }
    Tick due = started_ + next_.length;
    if (next_.length == 0) {
        if (through_.ticks == 0 && through_.frames == 0) {
            return std::nullopt; // nothing in it plays through
        }
        due = started_ + through_.ticks;
        if (const std::int64_t left = through_.frames - played_; left > 0) {
            const TickPosition end = block.along().advance(block.start(), left);
            // The tick that frame plays, unless ticks are longer than frames.
            const bool plays_it = block.along().samples_until(block.start(), end.tick) == left;
            due = std::max(due, end.tick + (plays_it ? 0 : 1));
        }
    }
    return std::max(due, block.first_tick());
}

void ScenePlayer::draw(const SceneNode& scene, std::span<const SceneNode> scenes) noexcept
    EVENFLOW_REALTIME
{
    next_ = scene.next;
    through_ = scene.through;
    drawn_ = next_.on ? draw_next(next_, static_cast<std::uint64_t>(scene.id), scenes, draws_++)
                      : NextActionNode::Choice{};
}

void ScenePlayer::follow(const TransportBlock& block,
                         std::span<const SceneNode> scenes) noexcept EVENFLOW_REALTIME
{
    if (!block.playing()) {
        if (!block.launches_wait()) {
            reset();
        }
        playing_.reset();
        return;
    }
    if (!playing_) {
        return;
    }
    started_ += block.moved();
    const SceneNode* const scene = find(scenes, static_cast<std::uint64_t>(*playing_));
    if (scene == nullptr) {
        playing_.reset();
        return;
    }
    through_ = scene->through;
    if (scene->next != next_) {
        const bool was_on = next_.on;
        draw(*scene, scenes); // anew (NEXT-7)
        const Tick after = next_.length > 0 ? next_.length : through_.ticks;
        if (!was_on || started_ + after < block.first_tick()) {
            started_ = block.first_tick(); // its time begins now
            played_ = 0;
        }
    }
}

std::optional<ScenePlayer::Turn>
ScenePlayer::next_turn(const TransportBlock& block, std::span<const SceneNode> scenes) const noexcept
    EVENFLOW_REALTIME
{
    using Next = NextActionNode::Choice::Kind;
    if (!block.playing()) {
        return std::nullopt;
    }
    const std::optional<Tick> due = due_at(block);
    if (waiting_) {
        const Tick by_hand =
            next_launch_boundary(block.first_tick(), waiting_->quantization, block.meter());
        // Both at once: what is replaced has no say any more.
        if (!due || by_hand <= *due) {
            const SceneNode* const scene =
                waiting_->scene ? find(scenes, static_cast<std::uint64_t>(*waiting_->scene))
                                : nullptr;
            return Turn{.kind = scene != nullptr ? Turn::Kind::start : Turn::Kind::stop,
                        .scene = scene,
                        .tick = by_hand};
        }
    }
    if (!due) {
        return std::nullopt;
    }
    const SceneNode* const next =
        drawn_.kind == Next::launch ? find(scenes, drawn_.target) : nullptr;
    return Turn{.kind = next != nullptr             ? Turn::Kind::start
                        : drawn_.kind == Next::stop ? Turn::Kind::stop
                                                    : Turn::Kind::play_on,
                .scene = next,
                .tick = *due,
                .by_itself = true};
}

std::optional<ScenePlayer::Turn>
ScenePlayer::turn_in(const TransportBlock& block, std::span<const SceneNode> scenes) const noexcept
    EVENFLOW_REALTIME
{
    const std::optional<Turn> turn = next_turn(block, scenes);
    return turn && block.contains(turn->tick) ? turn : std::nullopt;
}

void ScenePlayer::take(const Turn& turn, std::uint32_t frame,
                       std::span<const SceneNode> scenes) noexcept EVENFLOW_REALTIME
{
    if (!turn.by_itself) {
        waiting_.reset();
    }
    const SceneNode* const scene =
        turn.kind != Turn::Kind::play_on ? turn.scene
        : playing_                       ? find(scenes, static_cast<std::uint64_t>(*playing_))
                                         : nullptr;
    playing_.reset();
    if (scene != nullptr) {
        playing_ = scene->id;
        started_ = turn.tick;
        played_ = -std::int64_t{frame};
        draw(*scene, scenes);
    }
}

} // namespace evenflow::engine
