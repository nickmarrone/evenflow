// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/sandbox.hpp>
#include <evenflow/engine/transport.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace evenflow::engine {

// Where the transport has been, so that a plugin can be told the place of the sound it gets,
// which behind plugins with latency is one from a while ago (PLG-73). Audio thread only; a
// fixed array, so nothing allocates. What is longer ago than it holds counts as the oldest it
// does.
class RecentTransport {
public:
    // Forgets everything: another device.
    void clear() noexcept EVENFLOW_REALTIME { count_ = 0; }
    // The transport did `block`, after what came before.
    void add(const TransportBlock& block) noexcept EVENFLOW_REALTIME;
    // What to tell a plugin that gets `frames` frames, the first of which is `ago` before the
    // end of the last block added: at its frame 0, and wherever that changes. Returns how many
    // there are in `into`; the last that fit, if it changes more often.
    [[nodiscard]] std::size_t tell(std::int64_t ago, std::uint32_t frames,
                                   std::span<PluginTransport> into) const noexcept
        EVENFLOW_REALTIME;

private:
    // Frames in a row over which it went on the same way.
    struct Stretch {
        TickPosition start{};
        TickRate rate{48'000, Tempo{}};
        std::int64_t frames = 0;
        // Where it is after them, which the next goes on from if it is the same way.
        TickPosition end{};
        bool playing = false;
        Meter meter{};
        std::optional<LoopRange> loop{};
        std::optional<double> seconds{}; // at `start`, where the song changes its tempo
    };
    static constexpr std::size_t capacity = 256;
    // Before the numbers in TickRate::advance() become too large.
    static constexpr std::int64_t longest = 1 << 22;
    // Longer than any latency.
    static constexpr std::int64_t always = std::int64_t{1} << 40;

    // The one `n` before the last.
    [[nodiscard]] const Stretch& before_last(std::size_t n) const noexcept EVENFLOW_REALTIME
    {
        return stretches_[(next_ + capacity - 1 - n) % capacity];
    }
    [[nodiscard]] static PluginTransport told(const Stretch& stretch, std::int64_t at,
                                              std::uint32_t frame) noexcept EVENFLOW_REALTIME;

    std::array<Stretch, capacity> stretches_{};
    std::size_t next_ = 0;
    std::size_t count_ = 0;
};

} // namespace evenflow::engine
