// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/sandbox.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace evenflow::engine {

// The Sandboxes that have work in the device block being rendered, and where
// each is in the block's rounds (block_renderer.hpp). Audio thread only.
// A fixed array, so nothing allocates (RT-1): more Sandboxes than `capacity`
// with work in one block is more than the engine takes, and the chains that
// would need the surplus ones play silence.
class BlockSandboxes {
public:
    static constexpr std::size_t capacity = 128;

    struct Turn {
        Sandbox* sandbox = nullptr;
        // Its block is begun in this round: chains may be added, and then it is
        // submitted and waited for.
        bool open = false;
        // It has not finished an earlier block, or missed one of this block:
        // its plugins play silence for the rest of the block.
        bool late = false;
    };

    // A block of `frames` frames begins: no Sandbox has work yet.
    void begin_block(std::uint32_t frames) noexcept EVENFLOW_REALTIME
    {
        frames_ = frames;
        count_ = 0;
    }
    // A round begins: every Sandbox's block is closed.
    void begin_round() noexcept EVENFLOW_REALTIME
    {
        for (std::size_t n = 0; n < count_; ++n) {
            turns_[n].open = false;
        }
    }
    // The Sandbox to add a chain's run to in this round, its block begun the
    // first time it is asked for in the round. Null if it is late (a Sandbox
    // that is not done with an earlier block is not waited for, ADR 0014), or
    // there is no room for it.
    [[nodiscard]] Sandbox* open(Sandbox& sandbox) noexcept EVENFLOW_REALTIME
    {
        Turn* turn = nullptr;
        for (std::size_t n = 0; n < count_ && turn == nullptr; ++n) {
            turn = turns_[n].sandbox == &sandbox ? &turns_[n] : nullptr;
        }
        if (turn == nullptr) {
            if (count_ == capacity) {
                return nullptr;
            }
            turn = &turns_[count_++];
            *turn = Turn{.sandbox = &sandbox, .open = false, .late = false};
        }
        if (turn->late) {
            return nullptr;
        }
        if (!turn->open) {
            if (!sandbox.begin_block(frames_)) {
                turn->late = true;
                return nullptr;
            }
            turn->open = true;
        }
        return &sandbox;
    }
    [[nodiscard]] std::span<Turn> turns() noexcept EVENFLOW_REALTIME
    {
        return {turns_.data(), count_};
    }

private:
    std::array<Turn, capacity> turns_{};
    std::size_t count_ = 0;
    std::uint32_t frames_ = 0;
};

} // namespace evenflow::engine
