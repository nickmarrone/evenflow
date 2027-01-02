// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the controls, buttons and pads of controllers do, compiled into a graph: on ports that
// are there and have Remote on. Controllers alone reads it and changes it.

#include <evenflow/engine/destination_values.hpp>

#include <evenflow/engine/controller_mapping.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

// A control that moves a parameter (MAP-1), on a port that is there and has Remote on.
struct ControllerNode {
    ControllerMapping mapping{};
    DestinationValues::Index place = 0; // of its Destination, in its own graph
    std::size_t port = 0;
    DestinationRange range{};
    double from = 0.0; // the travel at its ends
    double to = 1.0;
    // Where it was last put, by which of all the moves; 0 if by none.
    double value = 0.0;
    std::uint64_t number = 0;
    bool layered = false; // something else drove the parameter then
    ControlReader reader{};
    PickUp pick_up{};
    std::optional<double> waits_at{}; // where the control stands, in the units of `value`
    // What the UI thread knows.
    bool told = true;
    bool wait_told = true;
    // Where the control last said that it is, and for how many seconds it has said nothing.
    std::optional<double> heard{};
    double quiet = 0.0;
    bool busy = true; // one of RenderGraph::busy_controllers()

    // What it has gone through, for the same control in the next graph.
    void take_over_from(const ControllerNode& old) noexcept EVENFLOW_REALTIME
    {
        value = old.value;
        number = old.number;
        layered = old.layered;
        told = old.told;
        if (mapping.control == old.mapping.control && mapping.port == old.mapping.port) {
            reader = old.reader;
            heard = old.heard;
            quiet = old.quiet;
            if (from == old.from && to == old.to) {
                pick_up = old.pick_up;
                waits_at = old.waits_at;
                wait_told = old.wait_told;
            }
        }
    }
};

// A button that triggers a command, on a port that is there and has Remote on.
struct TriggerNode {
    ControlTrigger trigger{};
    std::size_t port = 0;
    bool down = false;
    // A switch that is the Project's: only told.
    std::optional<SwitchMappingId> mapping{};
    bool passes_on = false;
};

// Pads that launch, on a port that is there and has Remote on.
struct PadNode {
    struct Target {
        enum class Kind : std::uint8_t { none, empty, clip, group };
        Kind kind = Kind::none;
        TrackId track{};
        ClipId clip{};
    };
    PadMapping mapping{};
    std::size_t port = 0;
    std::vector<SceneId> scenes;
    // Of every Scene, those of as many tracks as the block has across; none for Scenes.
    std::vector<Target> targets;
    // For each pad that is down, the clip it holds, wherever the block is by then.
    struct Held {
        TrackId track{};
        ClipId clip{};
    };
    std::vector<std::optional<Held>> held;
};

// For the UI thread: where the parameter of a control is between the ends that it has for that,
// from 0 to 1, and what the control last said; below 0 if that is not known.
struct ControllerPlace {
    std::atomic<double> stands{-1.0};
    std::atomic<double> heard{-1.0};
    std::atomic<bool> moves{false}; // the control does, or did just now
};

class ControllerTables {
public:
    // For the builder of the graph.
    void add(TriggerNode node) { triggers_.push_back(std::move(node)); }
    void add(PadNode node) { pads_.push_back(std::move(node)); }
    void add(const std::vector<ControllerNode>& all); // once

    // The same control, button or pad goes on as it was in the graph before.
    void take_over_from(ControllerTables& previous) noexcept EVENFLOW_REALTIME;

private:
    friend class Controllers;

    [[nodiscard]] bool empty() const noexcept EVENFLOW_REALTIME
    {
        return controllers_.empty() && triggers_.empty() && pads_.empty();
    }
    // The number of the last move of any control to the Destination at `place`, which one of
    // them moves; 0 for none.
    void keep_move(DestinationValues::Index place, std::uint64_t number) noexcept
        EVENFLOW_REALTIME
    {
        last_moves_[place] = std::max(last_moves_[place], number);
    }
    [[nodiscard]] std::uint64_t last_move(DestinationValues::Index place) const noexcept
        EVENFLOW_REALTIME
    {
        return place < last_moves_.size() ? last_moves_[place] : 0;
    }
    // Places in controllers_, in their order, of those that this message can be for.
    [[nodiscard]] std::span<const std::size_t> hearing(const MidiMessage& message) const noexcept
        EVENFLOW_REALTIME
    {
        return by_number_[message.data1 % by_number_.size()];
    }

    std::vector<ControllerNode> controllers_;
    std::vector<ControllerPlace> places_; // one for each of controllers_, in their order
    // Those that said something lately or have something to tell. Of a thousand controls few
    // are, and a block looks at no more than these. They are all busy at first. There is room
    // for each once.
    std::vector<std::size_t> busy_;
    std::size_t next_calm_ = 0; // the one of the calm ones to look at next
    std::vector<std::uint64_t> last_moves_; // by the places of their Destinations
    // For each first byte of a message.
    std::array<std::vector<std::size_t>, 128> by_number_;
    std::vector<TriggerNode> triggers_;
    std::vector<PadNode> pads_;
};

} // namespace evenflow::engine
