// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What comes from the controls, buttons and pads of controllers, and the controls that a hand
// has taken over, here or with one of those.

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/controller_mapping.hpp>
#include <evenflow/engine/device_connections.hpp>
#include <evenflow/engine/graphs_in_play.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/spsc_queue.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::engine {

class LiveMidi;
class Recorder;
class RenderGraph;
class ScenePlayer;
class TransportBlock;
struct ControllerNode;

// A message of a MIDI port, on its way to the audio thread (Engine::answer()) or from it
// (Controllers::take_heard()).
struct PortMessage {
    std::uint32_t port = 0;
    MidiMessage message{};
};

// A control that a hand has taken over from the Range mapping that drives it (MOD-24).
struct HeldControl {
    ModulationDestination destination{};
    double value = 0.0; // of the control, in the Destination's own units
    // Nothing else drives it: it is held for the recording (REC-4), and then for as long as it
    // is not released.
    bool alone = false;

    friend bool operator==(const HeldControl&, const HeldControl&) = default;
};
// One taken over, moved on or, if not `holds`, given back (Controllers::take_over()).
struct HandMove {
    HeldControl control{};
    bool holds = true;
    // Given back only if no controller has moved it after this move of one; 0 for any case.
    std::uint64_t unless_after = 0;
};

// Where a controller has put a parameter that nothing else drives: its new Base Value
// (Controllers::take_moves()).
struct ControlMove {
    ModulationDestination destination{};
    double value = 0.0; // in the units of HeldControl::value

    friend bool operator==(const ControlMove&, const ControlMove&) = default;
};
// What the audio thread tells of it.
struct ControllerMove {
    ControlMove move{};
    std::uint64_t number = 0; // 0 if it moved nothing
    bool layered = false;
    ControllerMappingId mapping{};
    std::optional<double> waits_at{};
};

// A control that does nothing until it passes the parameter's value (MAP-8).
struct WaitingControl {
    ControllerMappingId mapping{};
    ModulationDestination destination{};
    double at = 0.0; // the value where the control stands, in the units of HeldControl::value

    friend bool operator==(const WaitingControl&, const WaitingControl&) = default;
};

// The Engine has one, and calls what is private; the rest is for the UI thread.
//
// What a control moves, a button does and a pad launches is compiled into the graph, as
// ControllerTables. Here is what goes back and forth between the threads, and what is held.
class Controllers {
public:
    // All are the Engine's: the graphs it plays, what it records, the Project it compiled last
    // and the device's inputs. `compile_again` compiles that Project once more.
    Controllers(GraphsInPlay<RenderGraph>& graphs, Recorder& recorder,
                const std::optional<Project>& project, const std::vector<MidiInputPort>& inputs,
                std::function<void()> compile_again)
        : graphs_(graphs), recorder_(recorder), project_(project), inputs_(inputs),
          compile_again_(std::move(compile_again))
    {
    }

    // Puts a control that a Range mapping or a Lane drives where a hand has it: they wait
    // until it is released (MOD-24, MOD-26), and its value goes there from where it is. It is
    // no part of the Project: undo, saving, stopping the transport and changing between Grid
    // and Timeline do not touch it, and it ends when neither is left (MOD-27).
    void take_over(const ModulationDestination& destination, double value);
    // Gives it back to them, in release_seconds (MOD-25), or all of them.
    void release(const ModulationDestination& destination);
    void release_all();
    // Those held, in the order they were taken.
    [[nodiscard]] std::span<const HeldControl> all_held() const noexcept { return held_; }
    [[nodiscard]] const HeldControl* held(const ModulationDestination& destination) const noexcept;
    // What controllers have moved since the last call (MAP-5), each parameter once, where it is
    // now. One that a Range mapping or a Lane drives, or any while a performance is recorded,
    // is held as by take_over(), and is not among these. These are heard already: the caller
    // makes them the Base Values, and with the next call the controllers let go of them. UI
    // thread, regularly.
    [[nodiscard]] std::vector<ControlMove> take_moves();
    // What the buttons of DeviceConnections::triggers did since the last call, in order. Those
    // that the engine acts on by itself are among them. UI thread, regularly.
    [[nodiscard]] std::vector<ControlPress> take_presses();
    // What pads did since the last call that is the UI's to do. UI thread, regularly.
    [[nodiscard]] std::vector<PadPress> take_pad_presses();
    // What comes in on the ports with Remote on, mapped or not, for as long as it is asked for:
    // a control is found by moving it (MAP-3). UI thread, regularly while it is on.
    struct Heard {
        std::string port;
        MidiMessage message{};
    };
    void hear(bool on) noexcept { hears_.store(on, std::memory_order_relaxed); }
    [[nodiscard]] std::vector<Heard> take_heard();
    // Where the parameter of a mapping is between the mapping's ends, from 0 to 1, and what its
    // control last said that it is; none for what is not known. `moves` until the control has
    // been quiet for a while (MAP-14). None if nothing listens to it. UI thread.
    struct Place {
        std::optional<double> stands{};
        std::optional<double> heard{};
        bool moves = false;
    };
    static constexpr double quiet_seconds = 0.5;
    [[nodiscard]] std::optional<Place> place(ControllerMappingId mapping) noexcept;

    // The Scene that is selected, from which blocks of pads may go (GRID-80); until it is
    // told, or if it is gone, the first. Any thread.
    void set_selected_scene(SceneId scene) noexcept
    {
        selected_scene_.store(scene, std::memory_order_relaxed);
    }
    [[nodiscard]] SceneId selected_scene() const noexcept
    {
        return selected_scene_.load(std::memory_order_relaxed);
    }
    // Those that wait to be picked up, as of the last call of take_moves().
    [[nodiscard]] std::vector<WaitingControl> waiting() const;
    static constexpr double release_seconds = 0.05;

private:
    friend class Engine;

    // ---- UI thread --------------------------------------------------------------

    // Before `project` is compiled: what is not in it, or is driven by nothing any more, is
    // not held either.
    void let_go_of_gone(const Project& project);
    // What a hand or a control may hold in it, for which a graph has a place.
    [[nodiscard]] std::vector<ModulationDestination> by_hand(const Project& project) const;
    void send_hand(const HeldControl& control, bool holds);
    // Sends what waits in unsent_hands_, as far as there is room. Regularly.
    void send_hands();

    // ---- Audio thread, once for each block or part of one, in this order --------

    void prepare(double rate) noexcept { rate_ = rate; } // while there is no block
    // Hears the buttons of the whole block, before the transport runs in it. `runs` is whether
    // it does now.
    struct Presses {
        std::optional<std::uint32_t> plays{}; // on that frame
        std::optional<std::uint32_t> stops{};
        bool silences = false;
        std::optional<std::uint32_t> launches{}; // a pad does, on that frame
    };
    [[nodiscard]] Presses hear_buttons(const AudioBlock& block, bool runs) noexcept
        EVENFLOW_REALTIME;
    // Launches from pads, each on the first tick from its frame on.
    void launch(const AudioBlock& block, const TransportBlock& transport,
                ScenePlayer& scenes) noexcept EVENFLOW_REALTIME;
    // What take_heard() gives out.
    void report(const AudioBlock& block) noexcept EVENFLOW_REALTIME;
    void apply_hands(const TransportBlock& block) noexcept EVENFLOW_REALTIME;
    // Moves what the messages in `midi` are mapped to, and takes those out of what the tracks
    // hear (MAP-2).
    void apply(const TransportBlock& block, std::uint32_t frames, LiveMidi& midi) noexcept
        EVENFLOW_REALTIME;

    // What the pads do in the whole block: `hit` gets a node, what is hit of it, the row of
    // targets or Scene that this is by now, if there is one, and the frame.
    template <class Function>
    void for_each_hit(const AudioBlock& block, Function hit) noexcept EVENFLOW_REALTIME;
    // Where a control that is at `position`, or has gone so many `steps`, puts the parameter.
    void turn(RenderGraph& current, ControllerNode& node, double position, int steps,
              std::size_t frame, const TransportBlock& block) noexcept EVENFLOW_REALTIME;

    GraphsInPlay<RenderGraph>& graphs_;
    Recorder& recorder_;
    const std::optional<Project>& project_;
    const std::vector<MidiInputPort>& inputs_;
    std::function<void()> compile_again_;

    std::vector<HeldControl> held_;
    std::vector<HandMove> unsent_hands_; // the queue had no room: one for each control at most
    std::vector<ControllerMove> moved_; // given out by take_moves()
    std::vector<WaitingControl> waiting_;

    static constexpr std::size_t capacity = 256;
    static constexpr std::size_t heard_capacity = 1024;
    SpscQueue<HandMove, capacity> hands_; // to the audio thread
    SpscQueue<ControllerMove, capacity> moves_; // from it, as the rest are
    double seconds_ = 0.0; // of sound so far, on the audio thread
    SpscQueue<ControlPress, capacity> presses_;
    SpscQueue<PadPress, capacity> pad_presses_;
    SpscQueue<PortMessage, heard_capacity> heard_;
    std::atomic<SceneId> selected_scene_{};
    std::atomic<bool> hears_{false};

    double rate_ = 0.0;
    std::uint64_t number_ = 0; // audio thread: of the last move
};

} // namespace evenflow::engine
