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
        return take->track == track && take->goes_by_song()
               && !take->done.load(std::memory_order_acquire)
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
        if (take->takes_tracks || take->voltage) {
            for (std::vector<float>& side : take->brought) {
                std::fill_n(side.begin(), std::min(frames, side.size()), 0.0F);
            }
        }
    }
}

void SoundTakes::prepare(std::size_t block_frames)
{
    for (std::vector<float>& side : main_) {
        side.assign(block_frames, 0.0F);
    }
}

bool SoundTakes::has_main() const noexcept
{
    return std::ranges::any_of(takes_, [](const std::unique_ptr<SoundTake>& take) {
        return take->takes_main && take->memory == nullptr
               && !take->done.load(std::memory_order_acquire);
    });
}

bool SoundTakes::records_main() const noexcept EVENFLOW_REALTIME
{
    for (const SoundTake* const take : active_) {
        if (take->takes_main && take->memory == nullptr) {
            return true;
        }
    }
    return false;
}

void SoundTakes::take_main(const double* left, const double* right, std::size_t at,
                           std::size_t frames) noexcept EVENFLOW_REALTIME
{
    const std::size_t room = main_[0].size();
    const std::size_t count = std::min(frames, room - std::min(at, room));
    for (std::size_t n = 0; n < count; ++n) {
        main_[0][at + n] = static_cast<float>(left[n]);
        main_[1][at + n] = static_cast<float>(right[n]);
    }
}

void SoundTakes::listen(RenderGraph& graph, std::size_t from) noexcept EVENFLOW_REALTIME
{
    for (SoundTake* const take : active_) {
        TrackNode* const node = graph.find(take->track);
        if (node == nullptr) {
            continue;
        }
        if (take->takes_tracks) {
            // Two takes of a track share it: brought_for().
            node->block.brought = {take->brought[0].data() + from, take->brought[1].data() + from};
        }
        // As a MIDI Track's (REC-15).
        node->block.clips_rest = node->block.clips_rest
                                 || (take->state == SoundTake::State::records && take->goes_by_song()
                                     && !node->playing.player.with_grid());
    }
}

void SoundTakes::take_voltages(const RenderGraph& graph, std::size_t from,
                               std::size_t frames) noexcept EVENFLOW_REALTIME
{
    for (SoundTake* const take : active_) {
        if (take->voltage && from + frames <= take->brought[0].size()) {
            const std::span<float> left = std::span(take->brought[0]).subspan(from, frames);
            graph.read_tape(*take->voltage, left);
            std::ranges::copy(left, take->brought[1].begin() + static_cast<std::ptrdiff_t>(from));
        }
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

const std::array<std::vector<float>, 2>&
SoundTakes::brought_for(const SoundTake& take) const noexcept EVENFLOW_REALTIME
{
    const SoundTake* last = &take;
    if (take.voltage) {
        return take.brought;
    }
    for (const SoundTake* const each : active_) {
        if (each->track == take.track && each->takes_tracks) {
            last = each; // which listen() left there
        }
    }
    return last->brought;
}

void SoundTakes::write(std::span<const float* const> inputs, std::uint64_t frame,
                       std::size_t frames, bool gap, std::uint32_t lost,
                       std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    for (SoundTake* const each : active_) {
        SoundTake& take = *each;
        std::size_t first = 0; // of the block
        if (take.memory != nullptr) {
            if (take.stop.load(std::memory_order_acquire)) {
                end(take);
                continue;
            }
            take.state = SoundTake::State::records;
        }
        if (take.slot != nullptr) {
            using Of = SlotRecording::State;
            const Of slot = take.slot->state();
            if (slot == Of::dropped) {
                end(take);
                continue;
            }
            if (slot == Of::waits) {
                continue;
            }
            const std::uint64_t from = take.slot->from_frame();
            first = static_cast<std::size_t>(from - std::min(from, frame));
            take.begins_at = from;
            take.state = SoundTake::State::records;
            if (slot == Of::ended) {
                take.state = SoundTake::State::leaves;
                take.ends_at = take.slot->until_frame() + take.late;
            }
        }
        const bool waits = take.state == SoundTake::State::waits;
        if ((waits || take.state == SoundTake::State::nears)
            && take.stop.load(std::memory_order_acquire)) {
            end(take);
            continue;
        }
        if (waits) {
            continue;
        }
        const bool leaves = take.state == SoundTake::State::leaves;
        const std::size_t count =
            leaves ? static_cast<std::size_t>(std::min<std::uint64_t>(
                         frames, take.ends_at - std::min(take.ends_at, frame)))
                   : frames;
        first = std::min(first, count);
        const auto from_device = [&](std::size_t side) noexcept EVENFLOW_REALTIME -> const float* {
            if (!take.input) {
                return nullptr;
            }
            const std::uint32_t channel =
                side == 1 && take.input->right ? *take.input->right : take.input->left;
            return channel < inputs.size() ? inputs[channel] : nullptr;
        };
        std::array<const float*, 2> sides{from_device(0), from_device(1)};
        const bool brings = take.takes_tracks || take.voltage != nullptr;
        if (brings || take.takes_main || gap || take.step_left > 0) {
            const std::size_t ring = take.held[0].size();
            const auto& brought_here = brought_for(take);
            for (std::size_t side = 0; side < 2; ++side) {
                std::size_t at = take.held_at;
                std::size_t left = take.step_left;
                std::vector<float>& whole = take.whole[side];
                for (std::size_t n = first; n < count; ++n) {
                    float sample = 0.0F;
                    if (sides[side] != nullptr && std::isfinite(sides[side][n])) {
                        sample = sides[side][n];
                    }
                    if (brings) {
                        float brought = brought_here[side][n];
                        if (ring > 0) {
                            std::swap(brought, take.held[side][at]);
                            at = at + 1 == ring ? 0 : at + 1;
                        }
                        sample += brought;
                    }
                    if (take.takes_main) {
                        const float main = main_[side][n];
                        sample += std::isfinite(main) ? main : 0.0F;
                    }
                    if (gap && n == first) {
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
        if (count > first) {
            for (std::size_t side = 0; side < 2; ++side) {
                const float last = sides[side] != nullptr ? sides[side][count - 1] : 0.0F;
                take.last[side] = std::isfinite(last) ? last : 0.0F;
            }
            for (const float*& side : sides) {
                side = side != nullptr ? side + first : nullptr;
            }
            if (take.memory != nullptr) {
                take.memory->write(sides[0], sides[1], count - first, frame);
            } else {
                take.recorder->write(*take.sound, sides[0], sides[1], count - first);
            }
            if (take.slot != nullptr) {
                if (gap) {
                    take.slot->lose(lost);
                }
                take.slot->take(sides[0], sides[1], count - first);
            }
        }
        if (leaves && frame + frames >= take.ends_at) {
            end(take);
        }
    }
    drop_ended();
}

void SoundTakes::end(SoundTake& take) noexcept EVENFLOW_REALTIME
{
    if (take.memory != nullptr) {
        take.memory->end();
    } else {
        take.recorder->end(*take.sound);
    }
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
