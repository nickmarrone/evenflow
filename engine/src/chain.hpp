// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The chain of a track (TRK-1), or of Main (MIX-7): its Instrument and its effects,
// plugins and those that come with Evenflow, in one order, and what they make of a
// sound.
//
// Plugins run in Sandboxes (PLG-10, PLG-11), Evenflow's own effects
// (effect_node.hpp) here. So a chain plays a block in steps:
//  - begin() takes the sound, and runs our effects up to the first plugin;
//  - send_next() hands the next run of plugins to their Sandbox: as many as follow
//    each other in one Sandbox, so that they cost one round trip. An effect of ours
//    ends a run, and takes its turn before the next is sent. Who calls it waits for
//    that Sandbox before calling it again (BlockRenderer), and says late() if it
//    is not done in time;
//  - finish() gives the sound back, with the effects after the last plugin.
// All of it is within the block, so a chain across Sandboxes adds no latency. Each
// chain keeps its own place, so many can go through their steps together, and their
// Sandboxes work at the same time. A chain with nothing for a Sandbox to do
// (needs_rounds()) needs only begin() and finish().
//
// A chain is silent if it cannot play: a plugin of it is missing (PLG-50) or
// crashed (PLG-12), or a Sandbox is late. Its own effects go on all the same, so that
// they are where they should be when it plays again.
//
// A plugin that is switched off (TRK-3) or still loading (PLG-13) is left out:
// what reaches it goes on to the next, unchanged. It counts as reporting its latency
// all the same, so switching it moves nothing (LAT-1). Delaying the sound by the
// difference is for who holds the chain.
//
// What a Device listens to (SIDE-1) is put into buffers of the chain (side()) before
// begin(). One whose sidechain is listened to in place of its output (SIDE-4) ends a run
// too.
//
// With an Instrument, the chain has the notes on their way to it (PLG-24), and gives
// them to its Sandbox with the block or drops them.
//
// A Stack (STK-1) is an item of the chain whose Layers are chains of their own
// (StackNode). When its turn comes, each Layer is begun on a copy of the sound, and
// the chain's further calls of send_next() hand on to the Layers until none has more
// to send; then each Layer finishes, is delayed to line up with the latest of them
// (STK-4, LAT-4), goes through its strip (STK-10), and the sum is the sound the chain
// goes on with. So the Layers' Sandboxes work in the same rounds as each other's, and
// a Layer that cannot play is silent alone.
//
// The Layers of an Instrument Stack are begun on what reaches the Instrument position,
// which is silence. The chain of each has the notes of its own Instrument.

#include <evenflow/engine/delay_line.hpp>
#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/level_meter.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/plugin_parameters.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/sandbox.hpp>

#include "recent_transport.hpp"
#include "block_sandboxes.hpp"
#include "effect_node.hpp"
#include "side_input.hpp"
#include "instrument_notes.hpp"
#include "note_zones.hpp"
#include "strip_gains.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace evenflow::engine {

// What a chain plays in one go: `frames` frames of a device block, from frame `first`
// on.
struct ChainBlock {
    // The sound that goes in, and what the chain makes of it in its place.
    double* left = nullptr;
    double* right = nullptr;
    // Where to put the sound as it is before the effects (TRK-24): what goes in, or with
    // an Instrument what that puts out. Null if nothing asks for it.
    double* dry_left = nullptr;
    double* dry_right = nullptr;
    std::size_t first = 0;
    std::size_t frames = 0;
    // How long switching an effect fades.
    std::size_t fade_frames = 1;
    // Where the chain's settings and parameters are in these frames, and the
    // time (tempo and transport) they are for.
    const DestinationValues* values = nullptr;
    ModulationTime time{};
    // Where the transport has been, and how long before the end of that these frames begin:
    // what the plugins are told of it. Null: nothing.
    const RecentTransport* transport = nullptr;
    std::int64_t ago = 0;
    // The Device whose sidechain is heard in place of its output (SIDE-4), if any.
    DeviceId listened{};
    // What comes in on the device, for the Hardware Devices.
    DeviceInputs inputs{};
};

struct LayerNode;

// A Stack in a chain (STK-1, STK-3): its Layers, each with a chain of its own.
struct StackNode {
    DeviceId id{};
    // Switched off (TRK-3), what reaches it goes on unchanged, as past a plugin that is
    // switched off: it counts as reporting its latency all the same.
    bool enabled = true;
    // An Instrument Stack: what it puts out is the sound before the effects (TRK-24).
    bool is_instrument = false;
    std::vector<std::unique_ptr<LayerNode>> layers;
    // Its Layer Selector (STK-22): the Destination, and the control, which the UI thread
    // sets at any time (Chain::set()).
    DestinationValues::Index selector = 0;
    std::unique_ptr<std::atomic<double>> selector_value;
    // For how many frames what a Layer with plugins puts out has to be silent before it
    // rests (STK-25).
    static constexpr double rest_after_seconds = 5.0;
    std::size_t rest_after = 0;
    // How many frames make a slot of the Layers' meters (LevelMeter).
    std::size_t meter_slot_frames = 1;
    // Its Layers are in the rounds of the block being played.
    bool active = false;

    StackNode();
    StackNode(StackNode&&) noexcept;
    StackNode& operator=(StackNode&&) noexcept;
    ~StackNode();
};

class Chain {
public:
    // ---- UI thread, to compile it ---------------------------------------------

    // Adds a Device at the end. Its settings, or those of its parameters that
    // `amounts` and `lanes` move, join `destinations`.
    void add(const PluginDevice& device, ResolvedPlugin resolved,
             const std::vector<ModulationAmount>& amounts,
             const std::vector<AutomationLane>& lanes, DestinationValues& destinations);
    void add(const EffectDevice& device, double sample_rate, DestinationValues& destinations,
             const HardwareLink& link = {});
    // The last one added is a Hardware Instrument whose notes are heard (HWD-1): what it
    // sends is for hardware_sends().
    void send_notes();
    // Calls `visit` with each Hardware Effect in it, or in its Layers, that sends (HWD-4).
    template <typename Visit>
    void for_each_send(const Visit& visit);
    // Calls `visit` with each of those in it, or in its Layers, and with what it sends.
    template <typename Visit>
    void for_each_hardware(const Visit& visit);
    // Its Layers' chains are complete: each is lined up here with the latest of them.
    void add(StackNode stack);
    // Has it keep what one of its plugins puts out on a further output (PLG-60), for
    // further_output(), once the plugin is added, in a Layer or not. Nothing if it has no such plugin.
    void take(PluginOutput output);
    // The Layers it is in play by these (STK-22), the outermost first: which notes go to
    // its Instrument.
    void choose_by(std::vector<LayerChoice> choices) { choices_ = std::move(choices); }
    // Whether something is in its Instrument position, playing or not.
    [[nodiscard]] bool has_instrument() const noexcept;
    // Calls `visit` with the notes on their way to each plugin Instrument that is loaded,
    // its own or those in its Layers at any depth (STK-1), and with the zones of those
    // Layers, the outermost first (STK-20), and which they are. Those of one that is switched
    // off are dropped, and the ends owed to it wait.
    template <typename Visit>
    void for_each_notes(const Visit& visit, const std::vector<NoteZones>& through = {},
                        const std::vector<LayerId>& layers = {});
    // The rate its Devices' levels are measured at, in its Layers too.
    void measure_at(double sample_rate) noexcept;
    // Makes room for blocks of up to `frames` frames. Allocates.
    void reserve_block(std::size_t frames);
    // What its plugins report together, and how much of that the ones that run
    // add themselves, in frames (LAT-1).
    [[nodiscard]] std::size_t reported_latency() const noexcept;
    [[nodiscard]] std::size_t running_latency() const noexcept;
    // The same of its Instrument, or Instrument Stack, alone: how late the sound is before the effects.
    [[nodiscard]] std::size_t reported_dry_latency() const noexcept;
    [[nodiscard]] std::size_t running_dry_latency() const noexcept;
    // The same of all up to `device` and with it: how late what it puts out is.
    [[nodiscard]] std::size_t reported_latency_to(DeviceId device) const noexcept;
    [[nodiscard]] std::size_t running_latency_to(DeviceId device) const noexcept;
    // How late the sound is that reaches `device`, by what the plugins before it that run
    // add.
    [[nodiscard]] std::size_t running_latency_before(DeviceId device) const noexcept;
    // Tells `destinations` how late the sound is at each of its settings and
    // parameters, if it goes in `late` frames late (MOD-14).
    void set_lateness(DestinationValues& destinations, std::size_t late);
    // Tells the modulation where its Devices' settings are used: in `use`.
    void set_use(DestinationValues& destinations, DestinationUse use) const;

    // ---- UI thread, at any time -----------------------------------------------

    // Sets its effects as the track's of the same ids are, and its Layers' strips.
    void set(const Track& track) noexcept;
    // The Layer with that id, in a Stack of it at any depth; null if it has none.
    [[nodiscard]] LayerNode* layer(LayerId layer) noexcept EVENFLOW_REALTIME;
    // What a Device of it puts out, in a Layer or not (UI-82): measured by the audio thread
    // and published after each block. Silent for one that does not play.
    struct DeviceLevel {
        LevelMeter meter;
        PublishedLevel level;
        bool measured = false; // in this block
    };
    // Null if it has no such Device.
    [[nodiscard]] DeviceLevel* level_of(DeviceId device) noexcept EVENFLOW_REALTIME;
    // The kind of one of its effects that come with Evenflow; null if it has none
    // with that id.
    [[nodiscard]] const EffectType* effect_type_of(DeviceId device) const noexcept;
    // What an effect of Evenflow's own publishes for its panel since the last
    // call, if it has one with that id and it has a reading.
    [[nodiscard]] std::optional<EffectReading> take_reading(DeviceId device) noexcept;
    // Its effect of Evenflow's own with that id; null if it has none.
    [[nodiscard]] EffectNode* effect_node(DeviceId device) noexcept EVENFLOW_REALTIME;

    // ---- Audio thread ---------------------------------------------------------

    // Has the effect with that id play just what this part of it works on (a band
    // of a parametric EQ, PEQ-8), and every other one all of its sound.
    void listen_to_band(DeviceId device, std::optional<std::size_t> band) noexcept
        EVENFLOW_REALTIME;

    // Whether a plugin Instrument in it, or in a Layer of it, is loaded.
    [[nodiscard]] bool plays_notes() const noexcept EVENFLOW_REALTIME;
    // The next of its plugins that cannot play (PLG-50) and was not told of yet, by
    // this or by the chain it took over from.
    [[nodiscard]] std::optional<DeviceId> take_missing() noexcept EVENFLOW_REALTIME;

    // The next of its Devices that began to put out a broken signal since it was last
    // told of (SIG-5). Such a block is silent, and the Device is reset.
    [[nodiscard]] std::optional<DeviceId> take_broken() noexcept EVENFLOW_REALTIME;
    // Has every Device forget what it heard: the plugins as they next run.
    void reset() noexcept EVENFLOW_REALTIME;
    // Only this one, in a Layer or not; a Stack with all that is in it.
    void reset(DeviceId device) noexcept EVENFLOW_REALTIME;

    // Before the values of a block are worked out: gives them the Base Values.
    void set_bases(DestinationValues& destinations) const noexcept EVENFLOW_REALTIME;
    // Then, at the start of the `frames` frames of the device block from `first` on, before
    // anything below: which of its Layers rest in them. One does whose input the selector
    // keeps closed, and which has rung out (STK-25).
    void let_rest(const DestinationValues& values, std::size_t first, std::size_t frames) noexcept
        EVENFLOW_REALTIME;
    // Whether it has a plugin that plays, in a Layer that rests or not.
    [[nodiscard]] bool plays_plugins() const noexcept EVENFLOW_REALTIME;
    // Whether a plugin of it has a turn in a block, so that there is more to do
    // between begin() and finish().
    [[nodiscard]] bool needs_rounds() const noexcept EVENFLOW_REALTIME;
    // Where what `device` listens to goes, before begin(): null if it listens to nothing.
    struct Side {
        double* left = nullptr;
        double* right = nullptr;
    };
    [[nodiscard]] Side side(DeviceId device) noexcept EVENFLOW_REALTIME;
    // Puts silence there, for every Device of it, in the first `frames` frames.
    void clear_sides(std::size_t frames) noexcept EVENFLOW_REALTIME;
    // What `block` points to stays where it is until finish().
    void begin(const ChainBlock& block) noexcept EVENFLOW_REALTIME;
    // Adds the next run to the block of its Sandbox, opened through `sandboxes`, if
    // there is one. What the last call sent is done by now. Returns whether there
    // is more after this.
    [[nodiscard]] bool send_next(BlockSandboxes& sandboxes) noexcept EVENFLOW_REALTIME;
    // `sandbox` did not do in time what it was last sent.
    void late(const Sandbox& sandbox) noexcept EVENFLOW_REALTIME;
    void finish() noexcept EVENFLOW_REALTIME;

    // Whether it keeps `output`: take().
    [[nodiscard]] bool takes(PluginOutput output) const noexcept EVENFLOW_REALTIME;
    // What its plugin put out there in the block that is finished. Null if it did not
    // play, or the chain does not keep it.
    struct Sound {
        const double* left = nullptr;
        const double* right = nullptr;
    };
    [[nodiscard]] Sound further_output(PluginOutput output) const noexcept EVENFLOW_REALTIME;

    // Whether silence that goes in may come out as a sound of one of our effects
    // (FX-5). If not, and nothing needs_rounds(), skip() does for a block of silence.
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME;
    void skip(const DestinationValues& values, const ModulationTime& time,
              std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;

    // Goes on from where the same chain is in the graph being replaced (RT-2), whose
    // plugins then are this one's to run. Each Device goes on from itself, also where the
    // edit moved it into a Layer or out of one (STK-2). False if that cannot be: it has
    // an Instrument that may sound, and none of its plugins is in this one. Then
    // `old` plays on, to be faded out, and this one's effects begin anew.
    [[nodiscard]] bool take_over_from(Chain& old) noexcept EVENFLOW_REALTIME;
    // Plays the plugins that `old` did, which does so no more. The rest of it begins anew.
    void take_only_plugins_from(Chain& old) noexcept EVENFLOW_REALTIME
    {
        (void)take_plugins_from(old);
        old.retire();
    }

private:
    // A further output of a plugin that something takes.
    struct Further {
        std::uint32_t number = 0; // PluginOutput::number
        std::vector<double> left;
        std::vector<double> right;
        bool played = false; // in this block
    };
    struct Plugin {
        DeviceId id{};
        // Null: missing, or it did not load (PLG-50). Also null while `loading`, and
        // once it `crashed`.
        std::shared_ptr<HostedPlugin> hosted;
        bool is_instrument = false;
        // Switched off, the instance stays loaded and held, so switching it on needs
        // no load.
        bool enabled = true;
        bool loading = false;
        bool crashed = false;
        // What it reports, in frames (PLG-40).
        std::uint32_t latency = 0;
        // How many frames late the sound is that it gets.
        std::size_t lateness = 0;
        // Its parameters that are Destinations.
        std::vector<PluginParameters::Modulated> modulated{};
        // Of its further outputs those that are taken, by number, and a bit for each: what
        // Sandbox::want_outputs() takes.
        std::vector<Further> further{};
        std::uint32_t wanted = 0;
        // Where the Sandbox puts them, from when it is sent its block until they are
        // taken from there.
        std::optional<std::uint32_t> sent_to{};
        // The last call of send_next() sent it its block.
        bool sent = false;
        // Null if it has no sidechain and no source for one. Without a source, what an
        // edit took away still fades out there.
        std::unique_ptr<SideInput> side{};
        bool has_source = false;
        // It was told of as missing.
        bool reported = false;

        // Left out of the chain.
        [[nodiscard]] bool skipped() const noexcept EVENFLOW_REALTIME
        {
            return !enabled || loading;
        }
        [[nodiscard]] bool runs() const noexcept EVENFLOW_REALTIME
        {
            return !skipped() && hosted != nullptr;
        }
        // Should run but cannot.
        [[nodiscard]] bool missing() const noexcept EVENFLOW_REALTIME
        {
            return !skipped() && hosted == nullptr;
        }
    };
    using Entry = std::variant<Plugin, EffectNode, StackNode>;
    // Where it is in a block.
    enum class State : std::uint8_t {
        idle,    // not in one
        playing,
        silent,  // it cannot play
    };

    // Its plugin with that id, or one in a Layer at any depth; null if it has none.
    [[nodiscard]] Plugin* plugin(DeviceId device) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] const Plugin* plugin(DeviceId device) const noexcept EVENFLOW_REALTIME;
    // Whether it has this plugin, in a Layer too.
    [[nodiscard]] bool runs(const HostedPlugin& hosted) const noexcept EVENFLOW_REALTIME;
    // The notes on their way to that instance, here or in a Layer; null if it plays none.
    [[nodiscard]] InstrumentNotes* notes_of(const HostedPlugin& plugin) noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] InstrumentNotes* notes_of(DeviceId hardware) noexcept EVENFLOW_REALTIME;
    // Runs the Hardware Instrument that has its turn.
    void run_hardware(EffectNode& instrument) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::size_t dry_latency(bool running) const noexcept;
    // Its plugins, and those of its Layers, go on from the same ones anywhere in `old`, a
    // whole chain, with their notes. Whether any plays the same instance.
    [[nodiscard]] bool take_plugins_from(Chain& old) noexcept EVENFLOW_REALTIME;
    // The same for its effects and its Layers' strips. An effect that is not in `old`
    // comes in as a new one does.
    void take_sound_from(Chain& old) noexcept EVENFLOW_REALTIME;
    // What it listens to, if it has a sidechain.
    [[nodiscard]] static SideInput* side_of(Entry& entry) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] static DeviceId id_of(const Entry& entry) noexcept EVENFLOW_REALTIME;
    static void reset(Entry& entry) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::size_t latency_to(DeviceId device, bool running,
                                         bool inclusive = true) const noexcept;
    // Hands the plugin, which is in its Sandbox's block, what it listens to.
    void send_side(const HostedPlugin& hosted, SideInput& side, bool listened) noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] bool has_missing() const noexcept EVENFLOW_REALTIME;
    // The first plugin from entry `from` on that runs, or Stack that needs rounds:
    // entries_.size() if there is none.
    [[nodiscard]] std::size_t next_running(std::size_t from) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] static bool needs_rounds(const StackNode& stack) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] static bool takes_rounds(const Entry& entry) noexcept EVENFLOW_REALTIME;
    // Moves a Layer's input on to where the selector has it, and puts the block's sound
    // through it unless `left` is null.
    static void open_input(const StackNode& stack, LayerNode& layer,
                           const DestinationValues& values, double* left, double* right,
                           std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Moves a Layer on through silence, in which it does nothing.
    static void skip_layer(const StackNode& stack, LayerNode& layer,
                           const DestinationValues& values, const ModulationTime& time,
                           std::size_t frames, std::size_t fade_frames,
                           bool any_solo) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] static bool any_solo(const StackNode& stack) noexcept EVENFLOW_REALTIME;
    // Whether what it put out in the block, `left` and `right` and on further outputs, is
    // too soft to hear (FX-5).
    [[nodiscard]] bool put_out_silence(const double* left, const double* right,
                                       std::size_t frames) const noexcept EVENFLOW_REALTIME;
    // Its notes and those of its Layers.
    void rest_notes() noexcept EVENFLOW_REALTIME;
    void wake_notes(std::uint32_t first) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool notes_silent() const noexcept EVENFLOW_REALTIME;
    // Begins its Layers on the block's sound; silent if the chain is.
    void begin_stack(StackNode& stack) noexcept EVENFLOW_REALTIME;
    // Hands on to the Layers that have more to send. Whether any sent or has more.
    [[nodiscard]] bool send_to_layers(StackNode& stack, BlockSandboxes& sandboxes) noexcept
        EVENFLOW_REALTIME;
    // Finishes its Layers and puts their sum in the block's sound.
    void end_stack(StackNode& stack) noexcept EVENFLOW_REALTIME;
    // Runs it within the call, its Layers needing no rounds.
    void run_stack(StackNode& stack) noexcept EVENFLOW_REALTIME;
    // What the Stack adds to the latency of the sound: what its latest Layer reports,
    // or with `running` nothing while it is switched off.
    [[nodiscard]] static std::size_t latency_of(const StackNode& stack, bool running) noexcept;
    // Whether the chain or a Layer in it, at any depth, has this Device.
    [[nodiscard]] bool holds(DeviceId device) const noexcept EVENFLOW_REALTIME;
    // Its plugins, and those of its Layers, are no longer its to run.
    void retire() noexcept EVENFLOW_REALTIME;
    // Puts the block's sound through our effects from place_ up to entry `end`, which
    // is the next place.
    void run_effects_to(std::size_t end) noexcept EVENFLOW_REALTIME;
    // The output of the last plugin sent becomes the block's sound.
    void take_output() noexcept EVENFLOW_REALTIME;
    // Takes what else is wanted of the plugins that the last call of send_next() sent
    // their block: what the Instrument put out becomes the sound before the effects, and
    // the further outputs are kept.
    void take_sides() noexcept EVENFLOW_REALTIME;
    // Measures the block's sound as what entry `place` put out.
    void measure(std::size_t place) noexcept EVENFLOW_REALTIME;
    // Publishes the levels of the block; what was not measured in it was silent.
    void publish_levels(std::size_t frames) noexcept EVENFLOW_REALTIME;
    // Nothing was put out on any further output.
    void forget_further() noexcept EVENFLOW_REALTIME;
    // Silence from here on; drops the notes, if the Instrument has not been sent them.
    void fall_silent() noexcept EVENFLOW_REALTIME;

    // In order. What one is made of never moves once the graph is compiled.
    std::vector<Entry> entries_;
    // One for each of the entries.
    std::vector<std::unique_ptr<DeviceLevel>> levels_;
    std::size_t meter_slot_frames_ = 1;
    // The notes on their way to its own Instrument: null without one, or if that did not
    // load.
    std::unique_ptr<InstrumentNotes> notes_;
    // Where a Hardware Instrument puts what it sends: null without one.
    std::unique_ptr<PortNotes> port_notes_;
    std::vector<LayerChoice> choices_;
    // Whether the plugins are this chain's to run: once a newer graph has taken it
    // over they are not, so no instance runs twice in a block.
    bool live_ = true;

    // The block being played.
    State state_ = State::idle;
    ChainBlock block_{};
    std::size_t place_ = 0; // the next entry to have its turn
    const HostedPlugin* tail_ = nullptr; // the last plugin sent, if any was
    const Sandbox* in_ = nullptr;        // which Sandbox the last call sent to
    const HostedPlugin* instrument_ = nullptr; // the Instrument, if it sent to that
    SideInput* heard_ = nullptr; // what tail_ listens to, while that is heard
    bool notes_sent_ = false;    // the Instrument was sent the notes
    bool sent_ = false;          // the last call of send_next() sent a run, here or in a Layer
};

// A Layer of a Stack (STK-4, STK-10): its chain, and its strip after it.
struct LayerNode {
    LayerId id{};
    NoteZones zones;   // which notes go to it
    NoteZone selector; // where the Layer Selector has it play
    Chain chain;
    DestinationValues::Index volume = 0;
    DestinationValues::Index pan = 0;
    DestinationValues::Index mute = 0;
    StripGains strip;
    // Set by the UI thread at any time (Chain::set()).
    std::atomic<double> gain{1.0};
    std::atomic<double> pan_value{0.0};
    std::atomic<bool> muted{false};
    std::atomic<bool> solo{false};
    // Delays it to line up with the Layer of the Stack whose sound is latest.
    DelayLine<2> align;
    // What goes through it in a block.
    std::vector<double> left;
    std::vector<double> right;
    // How far its input is open (STK-24), and whether it was closed in the whole block. In
    // an Instrument Stack only notes go in, and it is closed out of the selector zone.
    GainRamp input;
    bool closed = false;
    // For how many frames it has put out silence while closed. Then whether it may rest
    // from the next block on, and whether it does in this one (STK-25).
    std::size_t silent_frames = 0;
    bool may_rest = false;
    bool rests = false;
    // It has more to send in the block's rounds.
    bool more = false;
    // Its level after its strip (STK-10), measured by the audio thread and published for
    // the UI after each block.
    LevelMeter meter;
    PublishedLevel level;
};

template <typename Visit>
void Chain::for_each_send(const Visit& visit)
{
    for (Entry& entry : entries_) {
        if (auto* const effect = std::get_if<EffectNode>(&entry);
            effect != nullptr && effect->send != nullptr) {
            visit(*effect);
        } else if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                layer->chain.for_each_send(visit);
            }
        }
    }
}

template <typename Visit>
void Chain::for_each_hardware(const Visit& visit)
{
    for (Entry& entry : entries_) {
        if (auto* const effect = std::get_if<EffectNode>(&entry);
            effect != nullptr && effect->is_instrument() && port_notes_ != nullptr) {
            visit(*effect, *port_notes_);
        } else if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                layer->chain.for_each_hardware(visit);
            }
        }
    }
}

template <typename Visit>
void Chain::for_each_notes(const Visit& visit, const std::vector<NoteZones>& through,
                           const std::vector<LayerId>& layers)
{
    if (notes_ != nullptr) {
        visit(*notes_, through, layers);
    }
    for (Entry& entry : entries_) {
        if (auto* const stack = std::get_if<StackNode>(&entry)) {
            for (const std::unique_ptr<LayerNode>& layer : stack->layers) {
                std::vector<NoteZones> inside = through;
                inside.push_back(layer->zones);
                std::vector<LayerId> within = layers;
                within.push_back(layer->id);
                layer->chain.for_each_notes(visit, inside, within);
            }
        }
    }
}

} // namespace evenflow::engine
