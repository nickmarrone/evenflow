// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// When an effect that is a gate opened and shut (GAT-3), from the block it plays to the CV of the
// next one: it is heard there as many frames in, so one block late.

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <span>

namespace evenflow::engine {

class GateTape {
public:
    struct Change {
        std::size_t frame = 0; // in the block it was played in
        bool open = false;
        friend bool operator==(const Change&, const Change&) = default;
    };

    // Audio thread. `frame` frames into the block that is played now, it is open or shut.
    void tell(std::size_t frame, bool open) noexcept EVENFLOW_REALTIME
    {
        if (open == open_) {
            return;
        }
        forget_former();
        open_ = open;
        if (count_ == most) { // one more would undo the last one: so both can go
            --count_;
            return;
        }
        changes_[count_++] = {.frame = frame, .open = open};
    }
    // That block is over.
    void end_block() noexcept EVENFLOW_REALTIME
    {
        forget_former();
        over_ = true;
    }
    // Those of the last block, until they are taken or the next one plays.
    [[nodiscard]] std::span<const Change> changes() const noexcept EVENFLOW_REALTIME
    {
        return std::span(changes_).first(count_);
    }
    void take() noexcept EVENFLOW_REALTIME
    {
        count_ = 0;
        over_ = false;
    }

private:
    // What nobody took, because nothing listens, is gone with the next block.
    void forget_former() noexcept EVENFLOW_REALTIME
    {
        if (over_) {
            take();
        }
    }

    static constexpr std::size_t most = 32;
    std::array<Change, most> changes_{};
    std::size_t count_ = 0;
    bool over_ = false;
    bool open_ = false;
};

} // namespace evenflow::engine
