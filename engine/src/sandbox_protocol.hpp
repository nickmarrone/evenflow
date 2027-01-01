// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The memory the engine and a Sandbox process share (ADR 0014): its layout is
// the whole protocol between them. Internal to the engine (sandbox.cpp) and
// the Sandbox executable (engine/sandbox/); both are built from this header,
// so they always agree, and the Sandbox checks the version and size anyway.
//
// The engine creates the memory, writes the header, sets up the signals and
// starts `evenflow-sandbox <memory name> <engine process id>`.
//
// Control (UI thread <-> the Sandbox's main thread): one request at a time.
// The engine writes the request's fields, then `request_id` (release), and
// posts `control_request`. The Sandbox answers in the reply fields, then
// `reply_id` = request_id (release), and posts `control_reply`.
//
// Blocks (audio thread <-> the Sandbox's audio thread): the engine writes the
// block's frames, entries, inputs and events, then `block_requested` (release)
// = the block's number, and posts `block_request`. The Sandbox runs the
// entries in order and writes each slot's output, then `block_done` (release)
// = that number, and posts `block_done_signal`. The engine writes a new block
// only once `block_done` equals the last number it handed over, so the two
// sides never touch a block's memory at once. Signals only wake: each side
// reads the counters to see what is new, so a late or lost wake-up is harmless.
//
// Edits (the Sandbox's main thread -> UI thread): what the plugins did to their
// own parameters goes through a ring. The Sandbox writes a record, then
// `edits_written` (release); the engine reads up to that, then says so in
// `edits_read` (release). The Sandbox keeps what does not fit and tries later.

#include <evenflow/engine/ipc.hpp>
#include <evenflow/engine/sandbox.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>

namespace evenflow::engine {

namespace sandbox_protocol {

inline constexpr std::uint32_t magic = 0x45564653; // "EVFS"
inline constexpr std::uint32_t version = 16;

inline constexpr std::size_t path_capacity = 4096;
inline constexpr std::size_t id_capacity = 256;
inline constexpr std::size_t message_capacity = 1024;
inline constexpr std::size_t title_capacity = 256;
// How many parameters one list_parameters reply holds, and how long a name or
// a module name in it can be (longer ones are cut).
inline constexpr std::size_t parameter_batch = 32;
inline constexpr std::size_t parameter_text_capacity = 128;

// A plugin's format, in a load request.
inline constexpr std::uint32_t format_clap = 0;
inline constexpr std::uint32_t format_vst3 = 1;

inline constexpr std::uint32_t parameter_stepped = 1;
inline constexpr std::uint32_t parameter_hidden = 2;
inline constexpr std::uint32_t parameter_read_only = 4;
inline constexpr std::uint32_t parameter_modulatable = 8;
inline constexpr std::uint32_t parameter_per_note = 16;
inline constexpr std::uint32_t parameter_ours = 32;

// One parameter in a reply.
struct ParameterRecord {
    std::uint32_t id;
    std::uint32_t flags; // parameter_stepped and the others above, or'ed
    double min;
    double max;
    double default_value;
    double value;
    char name[parameter_text_capacity];   // ends with a 0
    char module[parameter_text_capacity]; // ends with a 0
};

enum class Command : std::uint32_t {
    none = 0,
    hello,     // reply: the Sandbox's process id
    load,      // format, path, plugin_id, slot, load, sample_rate, max_frames, sidechain;
               // reply: takes_sidechain, tunes_notes, expression_way
    activate,  // slot, sample_rate, max_frames, sidechain
    unload,    // slot
    list_parameters, // slot, first_parameter; reply: parameter_total, parameter_count, parameters
    list_outputs, // slot; reply: output_count, output_names
    save_state, // slot, state_offset; reply: state_available, state_total, state_count, state
    load_state, // slot, state_offset, state_total, state_count, state
    open_editor,  // slot, title, owner; one that is open is brought to the front
    close_editor, // slot
    title_editor, // slot, title
    show_editors, // show: all that are open, or hides them
    quit,      // unload everything and end; no reply
};

// A plugin's editor: there is none, or its window shows or is hidden.
inline constexpr std::uint32_t editor_none = 0;
inline constexpr std::uint32_t editor_shown = 1;
inline constexpr std::uint32_t editor_hidden = 2;

// How many edits wait for the engine at most; a power of two.
inline constexpr std::uint32_t edit_capacity = 1024;

// Something a plugin did to one of its parameters.
struct EditRecord {
    std::uint32_t slot;
    std::uint32_t load; // the request that filled the slot, see Shared::load
    PluginEdit edit;
};

// Of Shared::crashed, where it is no slot.
inline constexpr std::uint32_t crashed_none = 0xffff'ffff;
inline constexpr std::uint32_t crashed_elsewhere = 0xffff'fffe;

// One plugin instance to run in a block.
struct Entry {
    std::uint32_t slot = 0;
    std::uint32_t chained = 0; // nonzero: its input is the previous entry's output
    std::uint32_t reset = 0;   // nonzero: it forgets what it heard before this block
    // Which of its outputs after the first are wanted, bit n for further output n, and
    // where they go: the first of them to further[further_at], the next to the one after.
    std::uint32_t outputs = 0;
    std::uint32_t further_at = 0;
    std::uint32_t sidechain = 0; // nonzero: the slot's sidechain holds something for it
    std::uint32_t transport_count = 0; // in the slot's `transport`
};

// What one plugin instance gets and gives in a block.
struct SlotMemory {
    float input[2][Sandbox::max_block_frames];
    float output[2][Sandbox::max_block_frames];
    float sidechain[2][Sandbox::max_block_frames];
    std::uint32_t event_count;
    PluginEvent events[Sandbox::event_capacity];
    std::uint32_t ended_count;
    EndedNote ended[Sandbox::ended_capacity];
    PluginTransport transport[Sandbox::transport_capacity];
};

// An output of a plugin after its first, in a block.
struct FurtherOutput {
    float channels[2][Sandbox::max_block_frames];
};

// Names the signals by (Windows); POSIX keeps them in the memory itself.
inline std::string signal_name(const std::string& memory, const char* which)
{
    return memory + "-" + which;
}

} // namespace sandbox_protocol

// Every field is either an atomic or written by one side before a release
// store that the other side's acquire load sees, as described above. The
// engine constructs it in place in the zeroed memory before starting the
// Sandbox.
struct Sandbox::Shared {
    std::uint32_t magic;
    std::uint32_t version;
    std::uint64_t size; // sizeof(Shared), so a mismatched build is refused
    std::uint32_t offline; // nonzero: its plugins are told that they do not run in real time

    ipc::SignalStorage control_request;
    ipc::SignalStorage control_reply;
    ipc::SignalStorage block_request;
    ipc::SignalStorage block_done_signal;

    // ---- Control ----
    alignas(64) std::atomic<std::uint64_t> request_id;
    sandbox_protocol::Command command;
    std::uint32_t format; // load: sandbox_protocol::format_clap or format_vst3
    std::uint32_t slot;
    std::uint32_t load; // load: a number no other load had, which its edits carry
    double sample_rate;
    std::uint32_t max_frames;
    std::uint32_t sidechain; // load and activate: nonzero if the plugin gets one
    char path[sandbox_protocol::path_capacity];         // UTF-8, ends with a 0
    char plugin_id[sandbox_protocol::id_capacity];      // ends with a 0
    std::uint32_t first_parameter;                       // list_parameters: where to begin
    char title[sandbox_protocol::title_capacity]; // UTF-8, ends with a 0
    std::uint64_t owner; // open_editor: the application's X11 window, or 0
    std::uint32_t show;  // show_editors: nonzero to show them
    alignas(64) std::atomic<std::uint64_t> reply_id;
    std::uint32_t ok; // nonzero: the request succeeded
    std::int64_t process_id;
    char message[sandbox_protocol::message_capacity]; // why it failed; ends with a 0
    std::uint32_t takes_sidechain; // load: nonzero if the plugin has an input for one
    std::uint32_t tunes_notes;     // load: nonzero if single notes of it can be tuned
    std::uint32_t expression_way;  // load: an ExpressionWay
    std::uint32_t parameter_total;                    // list_parameters: all the plugin has
    std::uint32_t parameter_count;                    // list_parameters: how many are in `parameters`
    sandbox_protocol::ParameterRecord parameters[sandbox_protocol::parameter_batch];
    // list_outputs: how many outputs the plugin has after its first, and what it calls
    // them (each ends with a 0).
    std::uint32_t output_count;
    char output_names[Sandbox::further_outputs][sandbox_protocol::parameter_text_capacity];
    // save_state and load_state: one piece of a plugin's state, state_count
    // bytes of the state_total that begin at state_offset. A save asks for the
    // piece at state_offset (0 makes the plugin save, the rest are served from
    // that copy) and is answered with state_available (0: the plugin has no
    // state to save), the whole state's size and the piece.
    std::uint32_t state_available;
    std::uint64_t state_total;
    std::uint64_t state_offset;
    std::uint32_t state_count;
    char state[Sandbox::state_chunk];

    // ---- Latency ----
    // What the plugin in each slot reports, in frames (LAT-1); 0 for a slot
    // with none. The Sandbox's main thread writes it before it answers a
    // request that loaded or activated the plugin or gave it a state, and
    // whenever the plugin changes it (LAT-2). The engine reads it at any time.
    alignas(64) std::atomic<std::uint32_t> latency[Sandbox::slot_capacity];

    // ---- Broken signals ----
    // How many times the plugin in each slot began to put out a signal that is not
    // finite (SIG-5). Only grows, and wraps. The Sandbox's audio thread writes it
    // before it says the block is done; the engine reads it at any time.
    alignas(64) std::atomic<std::uint32_t> broken[Sandbox::slot_capacity];

    // ---- What runs ----
    // Nonzero for each slot whose plugin runs in the block now: it stays so if that hangs or
    // ends the process. The thread that runs it writes it.
    alignas(64) std::atomic<std::uint32_t> running[Sandbox::slot_capacity];
    // Written as the process crashes, as others may run beside the one that does: the slot
    // whose plugin ran on that thread, or crashed_elsewhere. Else crashed_none.
    alignas(64) std::atomic<std::uint32_t> crashed;

    // ---- Editors ----
    // The editor of the plugin in each slot: editor_none or the others. The
    // Sandbox's main thread writes it before it answers a request that changed
    // it, and when the user closes the window. The engine reads it at any time.
    alignas(64) std::atomic<std::uint32_t> editor[Sandbox::slot_capacity];

    // ---- Edits ----
    // Both only grow, and wrap: record n is at n % edit_capacity.
    alignas(64) std::atomic<std::uint32_t> edits_written;
    alignas(64) std::atomic<std::uint32_t> edits_read;
    sandbox_protocol::EditRecord edits[sandbox_protocol::edit_capacity];

    // ---- Blocks ----
    // How long a block lasts, in nanoseconds, while a device waits for each; else 0. The
    // thread that plays blocks in the Sandbox then asks to come before other programs.
    alignas(64) std::atomic<std::int64_t> block_time;
    alignas(64) std::atomic<std::uint64_t> block_requested;
    alignas(64) std::atomic<std::uint64_t> block_done;
    std::uint32_t frames;
    std::uint32_t entry_count;
    sandbox_protocol::Entry entries[Sandbox::slot_capacity];
    sandbox_protocol::SlotMemory slots[Sandbox::slot_capacity];
    // Shared out among the plugins of a block that have further outputs wanted.
    sandbox_protocol::FurtherOutput further[Sandbox::further_in_block];
};

static_assert(std::atomic<std::uint64_t>::is_always_lock_free,
              "the counters must work across processes, so they must be lock-free");
static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
static_assert(std::is_trivially_copyable_v<PluginEvent>);
static_assert(std::is_trivially_copyable_v<PluginTransport>);
static_assert(std::is_trivially_copyable_v<sandbox_protocol::ParameterRecord>);
static_assert(std::is_trivially_copyable_v<sandbox_protocol::EditRecord>);
static_assert((sandbox_protocol::edit_capacity & (sandbox_protocol::edit_capacity - 1)) == 0);

} // namespace evenflow::engine
