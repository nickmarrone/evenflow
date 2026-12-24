// SPDX-License-Identifier: AGPL-3.0-or-later

#include "sound_takes.hpp"

#include "render_graph.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::engine {

bool SoundTakes::add(std::unique_ptr<SoundTake> take)
{
    reclaim();
    if (takes_.size() == capacity) {
        return false;
    }
    takes_.push_back(std::move(take));
    added_.try_push(takes_.back().get()); // there are no more than it has room for
    return true;
}

void SoundTakes::stop(std::uint32_t number) noexcept
{
    for (const auto& take : takes_) {
        if (take->number == number) {
            take->stop.store(true, std::memory_order_release);
        }
    }
}

void SoundTakes::reclaim()
{
    std::erase_if(takes_, [](const auto& take) {
        return take->done.load(std::memory_order_acquire);
    });
}

bool SoundTakes::has(TrackId track) const noexcept
{
    return std::ranges::any_of(takes_, [track](const auto& take) {
        return take->track == track && !take->done.load(std::memory_order_acquire)
               && !take->stop.load(std::memory_order_acquire);
    });
}

void SoundTakes::begin_block(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    while (active_.size() < capacity) {
        const auto take = added_.try_pop();
        if (!take) {
            break;
        }
        active_.push_back(*take);
    }
    for (SoundTake* const take : active_) {
        if (take->takes_tracks) {
            for (std::vector<float>& side : take->brought) {
                std::fill_n(side.begin(), std::min(frames, side.size()), 0.0F);
            }
        }
    }
}

void SoundTakes::listen(RenderGraph& graph, std::size_t from) noexcept EVENFLOW_REALTIME
{
    if (active_.empty() && !listened_) {
        return;
    }
    for (TrackNode& node : graph.tracks()) {
        node.block.clips_rest = false;
    }
    listened_ = !active_.empty();
    for (SoundTake* const take : active_) {
        TrackNode* const node = graph.find(take->track);
        if (node == nullptr) {
            continue;
        }
        if (take->takes_tracks) {
            // Of two takes of a track, the older one is over soon and is brought no more.
            node->block.brought = {take->brought[0].data() + from, take->brought[1].data() + from};
        }
        // What is on its Timeline makes room for what is recorded there (REC-15).
        node->block.clips_rest = node->block.clips_rest
                                 || (take->state == SoundTake::State::records
                                     && !node->playing.player.with_grid());
    }
}

void SoundTakes::stop_listening(RenderGraph& graph) noexcept EVENFLOW_REALTIME
{
    for (SoundTake* const take : active_) {
        if (TrackNode* const node = graph.find(take->track)) {
            node->block.brought = {};
        }
    }
}

void SoundTakes::write(std::span<const float* const> inputs, std::uint64_t frame,
                       std::size_t frames, bool gap,
                       std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    for (SoundTake* const each : active_) {
        SoundTake& take = *each;
        if (take.state == SoundTake::State::waits) {
            if (take.stop.load(std::memory_order_acquire)) {
                end(take);
            }
            continue;
        }
        const bool leaves = take.state == SoundTake::State::leaves;
        const std::size_t count =
            leaves ? static_cast<std::size_t>(std::min<std::uint64_t>(
                         frames, take.ends_at - std::min(take.ends_at, frame)))
                   : frames;
        const auto from_device = [&](std::size_t side) noexcept EVENFLOW_REALTIME -> const float* {
            if (!take.input) {
                return nullptr;
            }
            const std::uint32_t channel =
                side == 1 && take.input->right ? *take.input->right : take.input->left;
            return channel < inputs.size() ? inputs[channel] : nullptr;
        };
        std::array<const float*, 2> sides{from_device(0), from_device(1)};
        if (take.takes_tracks || gap || take.step_left > 0) {
            const std::size_t ring = take.held[0].size();
            for (std::size_t side = 0; side < 2; ++side) {
                std::size_t at = take.held_at;
                std::size_t left = take.step_left;
                std::vector<float>& whole = take.whole[side];
                for (std::size_t n = 0; n < count; ++n) {
                    float sample = 0.0F;
                    if (sides[side] != nullptr && std::isfinite(sides[side][n])) {
                        sample = sides[side][n];
                    }
                    if (take.takes_tracks) {
                        float brought = take.brought[side][n];
                        if (ring > 0) {
                            std::swap(brought, take.held[side][at]);
                            at = at + 1 == ring ? 0 : at + 1;
                        }
                        sample += brought;
                    }
                    if (gap && n == 0) {
                        take.step[side] = take.last[side] - sample;
                        left = fade_frames;
                    }
                    if (left > 0) {
                        sample += take.step[side] * static_cast<float>(left)
                                  / static_cast<float>(fade_frames);
                        --left;
                    }
                    whole[n] = sample;
                }
                if (side == 1) {
                    take.held_at = at;
                    take.step_left = left;
                }
                sides[side] = whole.data();
            }
        }
        if (count > 0) {
            for (std::size_t side = 0; side < 2; ++side) {
                const float last = sides[side] != nullptr ? sides[side][count - 1] : 0.0F;
                take.last[side] = std::isfinite(last) ? last : 0.0F;
            }
            take.recorder->write(*take.sound, sides[0], sides[1], count);
        }
        if (leaves && frame + frames >= take.ends_at) {
            end(take);
        }
    }
    drop_ended();
}

void SoundTakes::end(SoundTake& take) noexcept EVENFLOW_REALTIME
{
    take.recorder->end(*take.sound);
    take.over = true;
}

void SoundTakes::drop_ended() noexcept EVENFLOW_REALTIME
{
    std::size_t kept = 0;
    for (SoundTake* const take : active_) {
        if (!take->over) {
            active_[kept++] = take;
        } else {
            take->done.store(true, std::memory_order_release); // it may be gone after this
        }
    }
    active_.resize(kept); // which only makes it smaller
}

void SoundTakes::end_all() noexcept EVENFLOW_REALTIME
{
    begin_block(0);
    for (SoundTake* const take : active_) {
        end(*take);
    }
    drop_ended();
}

} // namespace evenflow::engine
