// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The parameters of one plugin instance, and how they change as it plays
// (PLG-20, PLG-23): the values the user sets, and the modulation that moves them.
//
// A value the user sets is the parameter's Base Value. It goes to the plugin as
// a parameter value, on the first frame of the next block the plugin runs, and
// waits for that as long as the plugin runs none. Modulation goes in one of two
// ways, at several frames of a block while it moves (MOD-13):
//
//  - Where the plugin takes the format's own modulation events, each is the
//    distance from the value the plugin has: the plugin adds it on and never
//    loses the value itself, so nothing is to be put back when it ends.
//  - Elsewhere, which is everywhere in VST3, as a series of parameter values.
//    These take the place of the user's, which is *held* here meanwhile: the
//    plugin gets it once the modulation has ended, and whoever asks for the
//    parameter's value or saves the plugin's state needs held_values().
//
// What the plugin was last sent is kept here, with the instance, and not in a
// render graph: an edit that replaces the graph sends nothing that the plugin
// already has.

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/sandbox.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

class DestinationValues;
class InstrumentNotes;
struct DestinationBlock;
struct DestinationRange;

// Whether Amounts can move the parameter: it is listed for the user, and it has a
// range to move in.
[[nodiscard]] bool is_destination(const PluginParameter& parameter) noexcept;
// The range it moves in, for one that is.
[[nodiscard]] DestinationRange destination_range(const PluginParameter& parameter) noexcept;

struct ParameterValue {
    std::uint32_t parameter = 0;
    double value = 0.0;

    friend bool operator==(const ParameterValue&, const ParameterValue&) = default;
};

class PluginParameters {
public:
    // While modulation moves a parameter, the plugin hears of it at least every
    // this many frames (PLG-23), as long as there is room for that many events.
    static constexpr std::size_t point_spacing = 32;

    // One of the instance's parameters that is a Destination in a render graph.
    struct Modulated {
        std::size_t parameter = 0;
        std::size_t destination = 0; // DestinationValues::Index
    };

    // Any thread, before the instance plays: what the plugin publishes, with the
    // values it has.
    explicit PluginParameters(const std::vector<PluginParameter>& parameters);

    // UI thread.

    // The parameter `id`, its value the one the user last set; null if the
    // plugin has none with that id.
    [[nodiscard]] const PluginParameter* find(std::uint32_t id) const noexcept;
    // Sets its value. Never waits: the last value set before a block is the one
    // the plugin gets. False, doing nothing, if the plugin has no such parameter.
    bool set(std::uint32_t id, double value) noexcept;
    // Takes over the value the plugin gave the parameter itself (PLG-22): it is
    // the Base Value from now on, and the plugin is not sent what it has already.
    // Returns whether that is news, which a begin and an end always are. Outside
    // of a gesture a value does not count while one the user set here is on its
    // way to the plugin, or if modulation may have given it to the plugin: there
    // are plugins that repeat what they were sent.
    bool follow(const PluginEdit& edit) noexcept;
    // For a graph being compiled in which this instance plays `device`: adds
    // the parameters that `amounts` and `lanes` move to its Destinations, and also those
    // that these moved in a graph before, so that what an edit took away can
    // fade out. Allocates.
    [[nodiscard]] std::vector<Modulated> add_destinations(
        DeviceId device, const std::vector<ModulationAmount>& amounts,
        const std::vector<AutomationLane>& lanes, DestinationValues& values);
    // The values the user set of the parameters that have been modulated by
    // their value: what the plugin has may be wherever that moved them. Also those on their
    // way to the plugin, which gets them only when it plays.
    [[nodiscard]] std::vector<ParameterValue> held_values() const;
    // Before the instance plays: the values held when its state was saved.
    void hold(const std::vector<ParameterValue>& values) noexcept;
    // The plugin may have lost the modulation it was sent: it is sent again.
    void send_again() noexcept { send_again_.store(true, std::memory_order_release); }

    // Audio thread.

    // Before the Destinations are worked out for a block: hands them the values
    // the user has set by now.
    void set_bases(std::span<const Modulated> modulated,
                   DestinationValues& values) noexcept EVENFLOW_REALTIME;
    // Adds what the plugin in `slot` is to hear of the block of `frames` frames
    // that is being put together for it. Events there is no room for wait for
    // the next block.
    // `notes` are those it plays, which were sent for the block, or null: a parameter that
    // takes modulation of each note gets each one's own from the frame it starts on (VOX-9).
    // As CLAP has it, that takes the place of what all have, and holds it too.
    void send(Sandbox& sandbox, SandboxSlot slot, std::span<const Modulated> modulated,
              const DestinationValues& values, std::size_t frames,
              const InstrumentNotes* notes = nullptr) noexcept EVENFLOW_REALTIME;

private:
    struct Parameter {
        // UI thread. Its value is the one the user last set.
        PluginParameter info;
        // UI thread: it was a Destination in a graph of this instance.
        bool modulated = false;
        // UI thread: the plugin may have another value than `info` says.
        bool held = false;
        // UI thread: the user holds its control in the plugin's editor.
        bool touched = false;

        // UI thread to audio thread: a value set and not yet taken, and whether
        // the plugin has it already.
        enum class Change : std::uint8_t { none, set, followed };
        std::atomic<double> set_value{0.0};
        std::atomic<Change> change{Change::none};

        // Audio thread: the value the user set, and whether it is still to be
        // sent to the plugin.
        double base = 0.0;
        bool waiting = false;
        // What the plugin has: its value, and the modulation on it.
        double value = 0.0;
        double modulation = 0.0;
        // The same of each note, by its place (InstrumentNotes::sounding()): NaN for one that
        // was sent none. Empty unless it takes them.
        std::vector<double> of_notes{};
    };

    [[nodiscard]] Parameter* parameter(std::uint32_t id) noexcept;
    void hand_over(Parameter& parameter, double value, Parameter::Change change) noexcept;
    void send_values(Sandbox& sandbox, SandboxSlot slot) noexcept EVENFLOW_REALTIME;
    // Sends where modulation has the parameter at `frame`, if the plugin does not
    // have that; `next` is the frame after that for which it will hear of it.
    static void send_point(Sandbox& sandbox, SandboxSlot slot, Parameter& moved,
                           const DestinationBlock& block, std::size_t frame,
                           std::size_t next) noexcept EVENFLOW_REALTIME;

    static void send_to_note(Sandbox& sandbox, SandboxSlot slot, Parameter& moved,
                             std::size_t destination, const InstrumentNotes& notes,
                             std::size_t place, const DestinationValues& values,
                             std::size_t frame) noexcept EVENFLOW_REALTIME;

    // In the order of their ids. Never resized: they hold atomics.
    std::vector<Parameter> parameters_;
    // Whether any parameter has a `change`, and whether any is `waiting`.
    std::atomic<bool> any_set_{false};
    bool any_waiting_ = false;
    std::atomic<bool> send_again_{false};
};

} // namespace evenflow::engine
