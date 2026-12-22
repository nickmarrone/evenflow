// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Scene that plays, the one launched and waiting to, and the Next Action by which one
// follows another (NEXT-10 to 13). The clips are the tracks' own: this only says what they
// are to do and when.

#include "next_action_node.hpp"
#include "track_player.hpp"

#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/transport.hpp>

#include <cstdint>
#include <optional>
#include <span>

namespace evenflow::engine {

struct SceneNode;

// Audio thread only. In each block: follow(); then, as long as there is one, turn_in() and
// take() for what comes in it; and passed() with the frames that were rendered of it.
class ScenePlayer {
public:
    // Something that comes: `scene` starts, all clips stop, or what plays plays on.
    struct Turn {
        enum class Kind : std::uint8_t { start, stop, play_on };
        Kind kind = Kind::play_on;
        const SceneNode* scene = nullptr; // the one that starts
        Tick tick = 0;
        bool by_itself = false; // by a Next Action, so that no track knows of it yet
    };

    // The user's: `scene` starts, or all clips stop, on the next boundary of `quantization`.
    void launch(SceneId scene, const LaunchQuantization& quantization) noexcept EVENFLOW_REALTIME;
    void stop_all(const LaunchQuantization& quantization) noexcept EVENFLOW_REALTIME;
    // Drops what waits (GRID-41), or only `scene`.
    void cancel() noexcept EVENFLOW_REALTIME;
    void cancel(SceneId scene) noexcept EVENFLOW_REALTIME;
    // The transport stopped, and with it all there was (NEXT-13).
    void reset() noexcept EVENFLOW_REALTIME;

    // Follows the transport, and takes up an edit. `scenes` are always the graph's.
    void follow(const TransportBlock& block, std::span<const SceneNode> scenes) noexcept
        EVENFLOW_REALTIME;
    // What comes next, and when, as far as is known at this tempo.
    [[nodiscard]] std::optional<Turn> next_turn(const TransportBlock& block,
                                                std::span<const SceneNode> scenes) const noexcept
        EVENFLOW_REALTIME;
    // That, if it is in `block`.
    [[nodiscard]] std::optional<Turn> turn_in(const TransportBlock& block,
                                              std::span<const SceneNode> scenes) const noexcept
        EVENFLOW_REALTIME;
    // It happens, on this frame of what is rendered next.
    void take(const Turn& turn, std::uint32_t frame, std::span<const SceneNode> scenes) noexcept
        EVENFLOW_REALTIME;
    void passed(std::uint32_t frames) noexcept EVENFLOW_REALTIME { played_ += frames; }

private:
    struct Waiting {
        std::optional<SceneId> scene; // or all stop
        LaunchQuantization quantization{};
    };
    // When the Next Action of the Scene playing is due, if it has one.
    [[nodiscard]] std::optional<Tick> due_at(const TransportBlock& block) const noexcept
        EVENFLOW_REALTIME;
    void draw(const SceneNode& scene, std::span<const SceneNode> scenes) noexcept
        EVENFLOW_REALTIME;

    std::optional<Waiting> waiting_;
    std::optional<SceneId> playing_;
    Tick started_ = 0;              // or when its time began again (Play on)
    std::int64_t played_ = 0;       // frames from then to the next to be rendered
    NextActionNode next_;           // the Scene's
    PlayLength through_;            // when it has played through
    NextActionNode::Choice drawn_;  // what `next_` comes to
    std::uint64_t draws_ = 0;       // since the transport started (NEXT-14)
};

} // namespace evenflow::engine
