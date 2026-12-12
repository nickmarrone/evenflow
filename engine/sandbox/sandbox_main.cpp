// SPDX-License-Identifier: AGPL-3.0-or-later

// The Sandbox process (ADR 0005, ADR 0014, PLG-11): runs plugins for the
// engine, so a plugin that crashes takes down only this process.
//
//     evenflow-sandbox <shared memory name> <engine process id>
//
// It hosts CLAP plugins directly with the CLAP headers. Its main thread serves
// the engine's control requests (load, activate, unload, quit), runs the
// plugins' main-thread callbacks, and ends the process when the engine has
// gone. Its audio thread serves blocks: for each, it runs the slots the engine
// named, in order, from and into the shared memory (sandbox_protocol.hpp).
//
// The audio thread waits for the engine with a bounded wait, so it also comes
// round between blocks to stop processing a plugin the main thread wants to
// deactivate: CLAP wants start_processing() and stop_processing() on the audio
// thread and activate() and deactivate() on the main thread, with processing
// stopped. A plugin being changed plays silence meanwhile.

#include "sandbox_protocol.hpp"

#include <evenflow/engine/ipc.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/sandbox.hpp>
#include <evenflow/engine/version.hpp>

#include <clap/clap.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <crtdbg.h>
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/resource.h>
#endif
#ifdef __linux__
#include <sys/prctl.h>
#endif

namespace fs = std::filesystem;
using namespace evenflow::engine;
namespace protocol = evenflow::engine::sandbox_protocol;
using namespace std::chrono_literals;

namespace {

// Exit codes; the engine only cares whether the process runs.
constexpr int exit_ok = 0;
constexpr int exit_usage = 2;
constexpr int exit_bad_memory = 3;

// How often each thread comes round when nothing wakes it.
constexpr auto control_poll = 100ms;
constexpr auto audio_poll = 20ms;
// How long the main thread waits for the audio thread to let go of a plugin.
constexpr auto pause_timeout = 2s;

std::string utf8(const fs::path& path)
{
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

fs::path path_from_utf8(const std::string& text)
{
    return fs::path(std::u8string(text.begin(), text.end()));
}

// ---- Plugin libraries ---------------------------------------------------------

// A CLAP library, loaded and initialised once and kept until the process ends:
// a library may hold threads or exit handlers, and unloading saves nothing a
// Sandbox needs.
class Libraries {
public:
    // The entry point of the CLAP file `file`. Throws std::runtime_error.
    const clap_plugin_entry_t& entry(const fs::path& file)
    {
        if (const auto found = loaded_.find(file); found != loaded_.end()) {
            return *found->second;
        }
        const fs::path module = clap_module_path(file);
#ifdef _WIN32
        HMODULE library = LoadLibraryExW(module.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (library == nullptr) {
            throw std::runtime_error("cannot load " + utf8(file) + " (error " +
                                     std::to_string(GetLastError()) + ")");
        }
        void* symbol = reinterpret_cast<void*>(GetProcAddress(library, "clap_entry"));
#else
        void* library = dlopen(module.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (library == nullptr) {
            const char* why = dlerror();
            throw std::runtime_error("cannot load " + utf8(file) + ": " +
                                     (why != nullptr ? why : "unknown error"));
        }
        void* symbol = dlsym(library, "clap_entry");
#endif
        const auto* entry = static_cast<const clap_plugin_entry_t*>(symbol);
        if (entry == nullptr) {
            throw std::runtime_error(utf8(file) + " has no clap_entry");
        }
        if (!clap_version_is_compatible(entry->clap_version)) {
            throw std::runtime_error(utf8(file) + " was built for an incompatible CLAP version");
        }
        if (!entry->init(utf8(file).c_str())) {
            throw std::runtime_error(utf8(file) + ": the plugin library's init failed");
        }
        loaded_.emplace(file, entry);
        return *entry;
    }

private:
    std::map<fs::path, const clap_plugin_entry_t*> loaded_;
};

// ---- One plugin instance ------------------------------------------------------

union ClapEvent {
    clap_event_header_t header;
    clap_event_note_t note;
    clap_event_note_expression_t expression;
    clap_event_param_value_t param_value;
    clap_event_param_mod_t param_mod;
    clap_event_midi_t midi;
};

clap_event_header_t header_for(std::uint32_t time, std::uint16_t type, std::size_t size)
{
    clap_event_header_t header{};
    header.size = static_cast<std::uint32_t>(size);
    header.time = time;
    header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    header.type = type;
    header.flags = 0;
    return header;
}

// The CLAP event for `event`, at frame `time`.
ClapEvent to_clap(const PluginEvent& event, std::uint32_t time) noexcept
{
    ClapEvent out{};
    switch (event.kind) {
    case PluginEvent::Kind::note_on:
    case PluginEvent::Kind::note_off:
    case PluginEvent::Kind::note_choke: {
        const auto type = event.kind == PluginEvent::Kind::note_on    ? CLAP_EVENT_NOTE_ON
                          : event.kind == PluginEvent::Kind::note_off ? CLAP_EVENT_NOTE_OFF
                                                                      : CLAP_EVENT_NOTE_CHOKE;
        out.note.header =
            header_for(time, static_cast<std::uint16_t>(type), sizeof(clap_event_note_t));
        out.note.note_id = event.note_id;
        out.note.port_index = event.port;
        out.note.channel = event.channel;
        out.note.key = event.key;
        out.note.velocity = event.value;
        break;
    }
    case PluginEvent::Kind::note_expression:
        out.expression.header =
            header_for(time, CLAP_EVENT_NOTE_EXPRESSION, sizeof(clap_event_note_expression_t));
        out.expression.expression_id = static_cast<clap_note_expression>(event.id);
        out.expression.note_id = event.note_id;
        out.expression.port_index = event.port;
        out.expression.channel = event.channel;
        out.expression.key = event.key;
        out.expression.value = event.value;
        break;
    case PluginEvent::Kind::param_value:
        out.param_value.header =
            header_for(time, CLAP_EVENT_PARAM_VALUE, sizeof(clap_event_param_value_t));
        out.param_value.param_id = event.id;
        out.param_value.cookie = nullptr; // the engine has none; CLAP allows that
        out.param_value.note_id = event.note_id;
        out.param_value.port_index = event.port;
        out.param_value.channel = event.channel;
        out.param_value.key = event.key;
        out.param_value.value = event.value;
        break;
    case PluginEvent::Kind::param_mod:
        out.param_mod.header =
            header_for(time, CLAP_EVENT_PARAM_MOD, sizeof(clap_event_param_mod_t));
        out.param_mod.param_id = event.id;
        out.param_mod.cookie = nullptr;
        out.param_mod.note_id = event.note_id;
        out.param_mod.port_index = event.port;
        out.param_mod.channel = event.channel;
        out.param_mod.key = event.key;
        out.param_mod.amount = event.value;
        break;
    case PluginEvent::Kind::midi:
        out.midi.header = header_for(time, CLAP_EVENT_MIDI, sizeof(clap_event_midi_t));
        out.midi.port_index = static_cast<std::uint16_t>(std::max<std::int16_t>(event.port, 0));
        out.midi.data[0] = event.midi[0];
        out.midi.data[1] = event.midi[1];
        out.midi.data[2] = event.midi[2];
        break;
    }
    return out;
}

// A note as the MIDI message that says the same, for a plugin that takes its
// notes only so; any other event as it is.
PluginEvent as_midi(const PluginEvent& event) noexcept
{
    const bool on = event.kind == PluginEvent::Kind::note_on;
    const bool off = event.kind == PluginEvent::Kind::note_off ||
                     event.kind == PluginEvent::Kind::note_choke;
    if ((!on && !off) || event.key < 0 || event.key > 127) {
        return event;
    }
    const auto channel = static_cast<unsigned>(std::clamp<int>(event.channel, 0, 15));
    // An on with no velocity would be an off.
    const double velocity = std::clamp(std::round(event.value * 127.0), on ? 1.0 : 0.0, 127.0);
    PluginEvent message = event;
    message.kind = PluginEvent::Kind::midi;
    message.midi = {static_cast<std::uint8_t>((on ? 0x90u : 0x80u) | channel),
                    static_cast<std::uint8_t>(event.key), static_cast<std::uint8_t>(velocity)};
    return message;
}

// Copies `text` into a fixed field, cutting it to fit with its ending 0.
void copy_text(char* field, std::size_t capacity, const char* text)
{
    if (capacity == 0) {
        return;
    }
    const std::string_view whole(text);
    const std::size_t length = std::min(whole.size(), capacity - 1);
    std::memcpy(field, whole.data(), length);
    field[length] = '\0';
}

class Instance {
public:
    Instance()
    {
        host_.clap_version = CLAP_VERSION;
        host_.host_data = this;
        host_.name = "Evenflow";
        host_.vendor = "Evenflow";
        host_.url = "https://github.com/nickmarrone/evenflow";
        host_.version = version_.c_str();
        host_.get_extension = [](const clap_host_t*, const char*) -> const void* { return nullptr; };
        host_.request_restart = [](const clap_host_t*) {};
        host_.request_process = [](const clap_host_t*) {};
        host_.request_callback = [](const clap_host_t* host) {
            static_cast<Instance*>(host->host_data)
                ->callback_requested_.store(true, std::memory_order_release);
        };
        events_.resize(Sandbox::event_capacity);
        order_.resize(Sandbox::event_capacity);
    }
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;

    // ---- Main thread ----

    [[nodiscard]] bool loaded() const noexcept { return plugin_ != nullptr; }

    // Creates plugin `id` from `entry` and activates it. Throws std::runtime_error.
    void load(const clap_plugin_entry_t& entry, const std::string& id, double sample_rate,
              std::uint32_t max_frames)
    {
        const auto* factory =
            static_cast<const clap_plugin_factory_t*>(entry.get_factory(CLAP_PLUGIN_FACTORY_ID));
        if (factory == nullptr) {
            throw std::runtime_error("the plugin's library has no plugin factory");
        }
        const clap_plugin_t* plugin = factory->create_plugin(factory, &host_, id.c_str());
        if (plugin == nullptr) {
            throw std::runtime_error("the library has no plugin " + id);
        }
        if (!plugin->init(plugin)) {
            plugin->destroy(plugin);
            throw std::runtime_error("the plugin " + id + " failed to initialise");
        }
        plugin_ = plugin;
        try {
            start(sample_rate, max_frames);
        } catch (...) {
            plugin_->destroy(plugin_);
            plugin_ = nullptr;
            throw;
        }
        ready_.store(true, std::memory_order_release);
    }

    // Activates it again with another rate or block size. Throws.
    void reactivate(double sample_rate, std::uint32_t max_frames)
    {
        if (!pause()) {
            throw std::runtime_error("the plugin did not stop processing");
        }
        if (active_) {
            plugin_->deactivate(plugin_);
            active_ = false;
        }
        try {
            start(sample_rate, max_frames);
        } catch (...) {
            resume();
            throw;
        }
        resume();
    }

    // Deactivates and destroys it. False if the audio thread would not let go
    // of it (a plugin stuck in its process call), which leaves it in place.
    bool unload()
    {
        if (plugin_ == nullptr) {
            return true;
        }
        ready_.store(false, std::memory_order_release);
        if (!pause()) {
            return false;
        }
        if (active_) {
            plugin_->deactivate(plugin_);
            active_ = false;
        }
        plugin_->destroy(plugin_);
        plugin_ = nullptr;
        inputs_.clear();
        outputs_.clear();
        resume();
        return true;
    }

    // Fills `records` with the parameters from `first` on, as many as fit, and
    // returns how many there are in all. Throws std::runtime_error.
    std::uint32_t list_parameters(std::uint32_t first, std::uint32_t& filled,
                                  protocol::ParameterRecord* records, std::size_t capacity) const
    {
        filled = 0;
        const auto* params =
            static_cast<const clap_plugin_params_t*>(plugin_->get_extension(plugin_, CLAP_EXT_PARAMS));
        if (params == nullptr || params->count == nullptr || params->get_info == nullptr) {
            return 0;
        }
        const std::uint32_t total = params->count(plugin_);
        for (std::uint32_t index = first; index < total && filled < capacity; ++index) {
            clap_param_info_t info{};
            if (!params->get_info(plugin_, index, &info)) {
                throw std::runtime_error("the plugin did not describe its parameters");
            }
            protocol::ParameterRecord& record = records[filled++];
            record = {};
            record.id = info.id;
            record.flags = ((info.flags & CLAP_PARAM_IS_STEPPED) != 0 ? protocol::parameter_stepped : 0u) |
                           ((info.flags & CLAP_PARAM_IS_HIDDEN) != 0 ? protocol::parameter_hidden : 0u) |
                           ((info.flags & CLAP_PARAM_IS_READONLY) != 0 ? protocol::parameter_read_only : 0u);
            record.min = info.min_value;
            record.max = info.max_value;
            record.default_value = info.default_value;
            record.value = info.default_value;
            if (params->get_value != nullptr) {
                double value = 0.0;
                if (params->get_value(plugin_, info.id, &value)) {
                    record.value = value;
                }
            }
            copy_text(record.name, sizeof record.name, info.name);
            copy_text(record.module, sizeof record.module, info.module);
        }
        return total;
    }

    // The plugin's state, in pieces (PRJ-13). The piece at `offset` goes to
    // `piece` (up to `capacity` bytes, `count` of them). The first piece,
    // offset 0, makes the plugin save and keeps what it wrote for the rest.
    // False if the plugin has no state to save. Throws std::runtime_error.
    bool save_state_piece(std::uint64_t offset, std::uint64_t& total, std::uint32_t& count,
                          char* piece, std::size_t capacity)
    {
        count = 0;
        if (offset == 0) {
            state_.clear();
            const auto* ext = static_cast<const clap_plugin_state_t*>(
                plugin_->get_extension(plugin_, CLAP_EXT_STATE));
            if (ext == nullptr || ext->save == nullptr) {
                return false;
            }
            const clap_ostream_t stream{
                &state_, [](const clap_ostream_t* out, const void* buffer, std::uint64_t size) {
                    auto& bytes = *static_cast<std::vector<char>*>(out->ctx);
                    if (bytes.size() + size > Sandbox::max_state_bytes) {
                        return std::int64_t{-1};
                    }
                    const char* from = static_cast<const char*>(buffer);
                    bytes.insert(bytes.end(), from, from + size);
                    return static_cast<std::int64_t>(size);
                }};
            if (!ext->save(plugin_, &stream)) {
                state_.clear();
                throw std::runtime_error("the plugin could not save its state");
            }
            state_total_ = state_.size();
        } else if (offset > state_total_ || state_.size() != state_total_) {
            throw std::runtime_error("no saved state to continue from");
        }
        total = state_total_;
        count = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(capacity, state_total_ - offset));
        if (count != 0) { // an empty state has no data pointer to copy from
            std::memcpy(piece, state_.data() + offset, count);
        }
        if (offset + count >= state_total_) {
            std::vector<char>().swap(state_); // the last piece: let go of it
            state_total_ = 0;
        }
        return true;
    }

    // Takes the piece at `offset` of a state of `total` bytes; once all of it
    // is here, gives it to the plugin. Throws std::runtime_error, also if the
    // plugin refuses it.
    void load_state_piece(std::uint64_t offset, std::uint64_t total, const char* piece,
                          std::uint32_t count)
    {
        if (total > Sandbox::max_state_bytes) {
            throw std::runtime_error("the plugin's state is too large");
        }
        if (offset == 0) {
            std::vector<char>().swap(state_);
            state_.reserve(static_cast<std::size_t>(total));
        } else if (offset != state_.size()) {
            throw std::runtime_error("the pieces of the plugin's state came out of order");
        }
        state_.insert(state_.end(), piece, piece + count);
        if (state_.size() < total) {
            return;
        }
        std::vector<char> whole;
        whole.swap(state_);
        const auto* ext = static_cast<const clap_plugin_state_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_STATE));
        if (ext == nullptr || ext->load == nullptr) {
            throw std::runtime_error("the plugin takes no state");
        }
        struct Reader {
            const std::vector<char>& bytes;
            std::size_t at = 0;
        } reader{whole};
        const clap_istream_t stream{
            &reader, [](const clap_istream_t* in, void* buffer, std::uint64_t size) {
                auto& source = *static_cast<Reader*>(in->ctx);
                const std::size_t take = static_cast<std::size_t>(
                    std::min<std::uint64_t>(size, source.bytes.size() - source.at));
                if (take != 0) { // an empty state has no data pointer to copy from
                    std::memcpy(buffer, source.bytes.data() + source.at, take);
                }
                source.at += take;
                return static_cast<std::int64_t>(take);
            }};
        if (!ext->load(plugin_, &stream)) {
            throw std::runtime_error("the plugin refused its state");
        }
    }

    // Runs the plugin's main-thread callback if it asked for one.
    void run_callback()
    {
        if (callback_requested_.exchange(false, std::memory_order_acq_rel) && plugin_ != nullptr) {
            plugin_->on_main_thread(plugin_);
        }
    }

    // ---- Audio thread ----

    // Between blocks: lets go of the plugin if the main thread asked.
    void service() noexcept
    {
        if (pause_requested_.load(std::memory_order_acquire) &&
            !paused_.load(std::memory_order_relaxed)) {
            if (processing_) {
                plugin_->stop_processing(plugin_);
                processing_ = false;
            }
            paused_.store(true, std::memory_order_release);
        }
    }

    // As the audio thread ends: stops processing for good, so the main thread
    // can unload the plugin without waiting for it.
    void release() noexcept
    {
        pause_requested_.store(true, std::memory_order_release);
        if (processing_) {
            plugin_->stop_processing(plugin_);
            processing_ = false;
        }
        paused_.store(true, std::memory_order_release);
    }

    // Runs one block from `in` into `out` (two channels each, `frames` long)
    // with `events`, or writes silence if the plugin is not ready.
    void process(std::uint32_t frames, float* const in[2], float* const out[2],
                 const PluginEvent* events, std::uint32_t event_count) noexcept
    {
        std::fill_n(out[0], frames, 0.0f);
        std::fill_n(out[1], frames, 0.0f);
        if (!ready_.load(std::memory_order_acquire) ||
            pause_requested_.load(std::memory_order_acquire) || frames == 0 ||
            frames > max_frames_) {
            return;
        }
        if (!processing_) {
            if (!plugin_->start_processing(plugin_)) {
                return;
            }
            processing_ = true;
        }

        // The main ports use the shared memory; any others their own buffers.
        if (main_input_ >= 0) {
            Port& port = inputs_[static_cast<std::size_t>(main_input_)];
            for (std::size_t c = 0; c < std::min<std::size_t>(port.channels, 2); ++c) {
                port.pointers[c] = in[c];
            }
        }
        if (main_output_ >= 0) {
            Port& port = outputs_[static_cast<std::size_t>(main_output_)];
            for (std::size_t c = 0; c < std::min<std::size_t>(port.channels, 2); ++c) {
                port.pointers[c] = out[c];
            }
        }

        // In order of time, keeping the given order among equal times; a time
        // past the block is taken as its last frame.
        event_count_ = std::min(event_count, Sandbox::event_capacity);
        for (std::uint32_t n = 0; n < event_count_; ++n) {
            events_[n] = to_clap(midi_notes_ ? as_midi(events[n]) : events[n],
                                 std::min(events[n].offset, frames - 1));
            std::uint32_t at = n;
            while (at > 0 && events_[order_[at - 1]].header.time > events_[n].header.time) {
                order_[at] = order_[at - 1];
                --at;
            }
            order_[at] = n;
        }
        const clap_input_events_t in_events{this, &Instance::event_count, &Instance::event_at};
        const clap_output_events_t out_events{
            nullptr, [](const clap_output_events_t*, const clap_event_header_t*) { return true; }};

        clap_process_t data{};
        data.steady_time = -1;
        data.frames_count = frames;
        data.transport = nullptr;
        data.audio_inputs = input_buffers_.empty() ? nullptr : input_buffers_.data();
        data.audio_outputs = output_buffers_.empty() ? nullptr : output_buffers_.data();
        data.audio_inputs_count = static_cast<std::uint32_t>(input_buffers_.size());
        data.audio_outputs_count = static_cast<std::uint32_t>(output_buffers_.size());
        data.in_events = &in_events;
        data.out_events = &out_events;
        if (plugin_->process(plugin_, &data) == CLAP_PROCESS_ERROR) {
            std::fill_n(out[0], frames, 0.0f);
            std::fill_n(out[1], frames, 0.0f);
            return;
        }
        // A mono output plays on both sides (TRK-4).
        if (main_output_ >= 0 && outputs_[static_cast<std::size_t>(main_output_)].channels == 1) {
            std::copy_n(out[0], frames, out[1]);
        }
    }

private:
    // One audio port as the plugin declared it, with room for every channel
    // it has; the main ports' first two channels point into the shared memory
    // instead, block by block.
    struct Port {
        std::uint32_t channels = 0;
        std::vector<std::vector<float>> storage;
        std::vector<float*> pointers;
    };

    static std::uint32_t event_count(const clap_input_events_t* list)
    {
        return static_cast<const Instance*>(list->ctx)->event_count_;
    }
    static const clap_event_header_t* event_at(const clap_input_events_t* list,
                                               std::uint32_t index)
    {
        const auto* self = static_cast<const Instance*>(list->ctx);
        return &self->events_[self->order_[index]].header;
    }

    // Reads the plugin's ports, makes room for them, and activates it.
    void start(double sample_rate, std::uint32_t max_frames)
    {
        const auto* ports = static_cast<const clap_plugin_audio_ports_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_AUDIO_PORTS));
        read_ports(ports, true, max_frames, inputs_, input_buffers_, main_input_);
        read_ports(ports, false, max_frames, outputs_, output_buffers_, main_output_);
        midi_notes_ = takes_only_midi_notes();
        if (!plugin_->activate(plugin_, sample_rate, 1, max_frames)) {
            throw std::runtime_error("the plugin refused to activate");
        }
        active_ = true;
        max_frames_ = max_frames;
    }

    // Whether the plugin's first note port, where its notes go, takes them as
    // MIDI messages and not as CLAP's own note events.
    [[nodiscard]] bool takes_only_midi_notes() const
    {
        const auto* ports = static_cast<const clap_plugin_note_ports_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_NOTE_PORTS));
        clap_note_port_info_t info{};
        if (ports == nullptr || ports->count(plugin_, true) == 0 ||
            !ports->get(plugin_, 0, true, &info)) {
            return false;
        }
        return (info.supported_dialects & CLAP_NOTE_DIALECT_CLAP) == 0 &&
               (info.supported_dialects & CLAP_NOTE_DIALECT_MIDI) != 0;
    }

    void read_ports(const clap_plugin_audio_ports_t* ports, bool is_input, std::uint32_t frames,
                    std::vector<Port>& list, std::vector<clap_audio_buffer_t>& buffers,
                    int& main) const
    {
        list.clear();
        buffers.clear();
        main = -1;
        const std::uint32_t count = ports != nullptr ? ports->count(plugin_, is_input) : 0;
        list.resize(count);
        for (std::uint32_t n = 0; n < count; ++n) {
            clap_audio_port_info_t info{};
            if (!ports->get(plugin_, n, is_input, &info)) {
                throw std::runtime_error("the plugin did not describe its audio ports");
            }
            Port& port = list[n];
            port.channels = info.channel_count;
            port.storage.assign(info.channel_count, std::vector<float>(frames, 0.0f));
            for (std::vector<float>& channel : port.storage) {
                port.pointers.push_back(channel.data());
            }
            if (main < 0 && (info.flags & CLAP_AUDIO_PORT_IS_MAIN) != 0) {
                main = static_cast<int>(n);
            }
        }
        if (main < 0 && count > 0) {
            main = 0;
        }
        for (Port& port : list) {
            clap_audio_buffer_t buffer{};
            buffer.data32 = port.pointers.data();
            buffer.data64 = nullptr;
            buffer.channel_count = port.channels;
            buffer.latency = 0;
            buffer.constant_mask = 0;
            buffers.push_back(buffer);
        }
    }

    // Asks the audio thread to stop processing the plugin and waits until it
    // has: it comes round between blocks, at least every audio_poll.
    bool pause()
    {
        pause_requested_.store(true, std::memory_order_release);
        const auto deadline = std::chrono::steady_clock::now() + pause_timeout;
        while (!paused_.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                return false;
            }
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }

    void resume()
    {
        // In this order, so the audio thread never takes the old answer for
        // a new request.
        pause_requested_.store(false, std::memory_order_release);
        paused_.store(false, std::memory_order_release);
    }

    std::string version_{evenflow::engine::version()};
    clap_host_t host_{};
    const clap_plugin_t* plugin_ = nullptr;
    std::atomic<bool> ready_{false};
    std::atomic<bool> pause_requested_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> callback_requested_{false};
    bool active_ = false;      // main thread
    bool processing_ = false;  // audio thread
    std::uint32_t max_frames_ = 0;

    std::vector<Port> inputs_;
    std::vector<Port> outputs_;
    std::vector<clap_audio_buffer_t> input_buffers_;
    std::vector<clap_audio_buffer_t> output_buffers_;
    // The state being saved or loaded in pieces (main thread).
    std::vector<char> state_;
    std::uint64_t state_total_ = 0;
    int main_input_ = -1;
    int main_output_ = -1;
    bool midi_notes_ = false;
    std::vector<ClapEvent> events_;
    std::vector<std::uint32_t> order_;
    std::uint32_t event_count_ = 0;
};

// ---- The process ----------------------------------------------------------------

class SandboxProcess {
public:
    SandboxProcess(Sandbox::Shared& shared, const std::string& name)
        : shared_(shared),
          control_request_(ipc::CrossProcessSignal::open(
              shared.control_request, protocol::signal_name(name, "control-request"))),
          control_reply_(ipc::CrossProcessSignal::open(
              shared.control_reply, protocol::signal_name(name, "control-reply"))),
          block_request_(ipc::CrossProcessSignal::open(
              shared.block_request, protocol::signal_name(name, "block-request"))),
          block_done_(ipc::CrossProcessSignal::open(shared.block_done_signal,
                                                    protocol::signal_name(name, "block-done")))
    {
        for (auto& instance : instances_) {
            instance = std::make_unique<Instance>();
        }
    }

    // Serves requests until told to quit or the engine has gone.
    void run(const ipc::ParentWatch& parent)
    {
        std::thread audio([this] { serve_blocks(); });
        // Requests are numbered from 1, and the first may come before this
        // thread looks.
        std::uint64_t handled = 0;
        for (;;) {
            (void)control_request_.wait_for(control_poll);
            if (!parent.alive()) {
                break;
            }
            for (auto& instance : instances_) {
                instance->run_callback();
            }
            const std::uint64_t id = shared_.request_id.load(std::memory_order_acquire);
            if (id == handled) {
                continue;
            }
            handled = id;
            if (shared_.command == protocol::Command::quit) {
                break;
            }
            answer(id);
        }
        stop_.store(true, std::memory_order_release);
        audio.join();
        for (auto& instance : instances_) {
            (void)instance->unload();
        }
    }

private:
    void answer(std::uint64_t id)
    {
        shared_.ok = 0;
        shared_.message[0] = '\0';
        try {
            handle();
            shared_.ok = 1;
        } catch (const std::exception& error) {
            copy_text(shared_.message, sizeof shared_.message, error.what());
        }
        shared_.reply_id.store(id, std::memory_order_release);
        control_reply_.post();
    }

    Instance& instance_for(bool must_be_loaded)
    {
        if (shared_.slot >= Sandbox::slot_capacity) {
            throw std::runtime_error("no such slot");
        }
        Instance& instance = *instances_[shared_.slot];
        if (instance.loaded() != must_be_loaded) {
            throw std::runtime_error(must_be_loaded ? "no plugin in that slot"
                                                    : "that slot already holds a plugin");
        }
        return instance;
    }

    void handle()
    {
        switch (shared_.command) {
        case protocol::Command::hello:
            shared_.process_id = ipc::current_process_id();
            return;
        case protocol::Command::load_clap: {
            Instance& instance = instance_for(false);
            const std::string path(shared_.path, strnlen_s(shared_.path, sizeof shared_.path));
            const std::string id(shared_.plugin_id,
                                 strnlen_s(shared_.plugin_id, sizeof shared_.plugin_id));
            instance.load(libraries_.entry(path_from_utf8(path)), id, shared_.sample_rate,
                          frames_asked());
            return;
        }
        case protocol::Command::activate:
            instance_for(true).reactivate(shared_.sample_rate, frames_asked());
            return;
        case protocol::Command::list_parameters:
            shared_.parameter_total =
                instance_for(true).list_parameters(shared_.first_parameter, shared_.parameter_count,
                                                   shared_.parameters, protocol::parameter_batch);
            return;
        case protocol::Command::save_state:
            shared_.state_available =
                instance_for(true).save_state_piece(shared_.state_offset, shared_.state_total,
                                                    shared_.state_count, shared_.state,
                                                    sizeof shared_.state)
                    ? 1u
                    : 0u;
            return;
        case protocol::Command::load_state:
            instance_for(true).load_state_piece(shared_.state_offset, shared_.state_total,
                                                shared_.state,
                                                std::min<std::uint32_t>(shared_.state_count,
                                                                        sizeof shared_.state));
            return;
        case protocol::Command::unload:
            if (!instance_for(true).unload()) {
                throw std::runtime_error("the plugin did not stop processing");
            }
            return;
        case protocol::Command::none:
        case protocol::Command::quit:
            break;
        }
        throw std::runtime_error("unknown request");
    }

    std::uint32_t frames_asked() const
    {
        return std::clamp<std::uint32_t>(shared_.max_frames, 1, Sandbox::max_block_frames);
    }

    static std::size_t strnlen_s(const char* text, std::size_t capacity)
    {
        return static_cast<std::size_t>(std::find(text, text + capacity, '\0') - text);
    }

    void serve_blocks()
    {
        std::uint64_t done = shared_.block_done.load(std::memory_order_acquire);
        while (!stop_.load(std::memory_order_acquire)) {
            (void)block_request_.wait_for(audio_poll);
            for (auto& instance : instances_) {
                instance->service();
            }
            const std::uint64_t requested = shared_.block_requested.load(std::memory_order_acquire);
            if (requested == done) {
                continue;
            }
            run_block();
            done = requested;
            shared_.block_done.store(done, std::memory_order_release);
            block_done_.post();
        }
        for (auto& instance : instances_) {
            instance->release();
        }
    }

    void run_block() noexcept
    {
        const std::uint32_t frames = std::min(shared_.frames, Sandbox::max_block_frames);
        const std::uint32_t count = std::min(shared_.entry_count, Sandbox::slot_capacity);
        float* previous[2] = {nullptr, nullptr};
        for (std::uint32_t n = 0; n < count; ++n) {
            const protocol::Entry& entry = shared_.entries[n];
            if (entry.slot >= Sandbox::slot_capacity) {
                continue;
            }
            protocol::SlotMemory& slot = shared_.slots[entry.slot];
            const bool chained = entry.chained != 0 && previous[0] != nullptr;
            float* const in[2] = {chained ? previous[0] : slot.input[0],
                                  chained ? previous[1] : slot.input[1]};
            float* const out[2] = {slot.output[0], slot.output[1]};
            instances_[entry.slot]->process(frames, in, out, slot.events,
                                            std::min(slot.event_count, Sandbox::event_capacity));
            previous[0] = out[0];
            previous[1] = out[1];
        }
    }

    Sandbox::Shared& shared_;
    ipc::CrossProcessSignal control_request_;
    ipc::CrossProcessSignal control_reply_;
    ipc::CrossProcessSignal block_request_;
    ipc::CrossProcessSignal block_done_;
    Libraries libraries_;
    std::array<std::unique_ptr<Instance>, Sandbox::slot_capacity> instances_;
    std::atomic<bool> stop_{false};
};

void quiet_crashes()
{
#ifdef _WIN32
    // A crash is a plugin's business here: never stop on a dialog.
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_DEBUG);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_DEBUG);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#else
    // No core dumps, and no waiting for a crash handler.
    const rlimit no_core{0, 0};
    setrlimit(RLIMIT_CORE, &no_core);
#endif
#ifdef __linux__
    prctl(PR_SET_DUMPABLE, 0);
#endif
}

int run(const std::string& name, std::int64_t parent_id)
{
    quiet_crashes();
    const ipc::ParentWatch parent(parent_id);
    ipc::SharedMemory memory;
    try {
        memory = ipc::SharedMemory::open(name, sizeof(Sandbox::Shared));
    } catch (const ipc::IpcError& error) {
        std::fprintf(stderr, "evenflow-sandbox: %s\n", error.what());
        return exit_bad_memory;
    }
    auto* shared = static_cast<Sandbox::Shared*>(memory.data());
    if (shared->magic != protocol::magic || shared->version != protocol::version ||
        shared->size != sizeof(Sandbox::Shared)) {
        std::fputs("evenflow-sandbox: the engine speaks another protocol version\n", stderr);
        return exit_bad_memory;
    }
    SandboxProcess process(*shared, name);
    process.run(parent);
    return exit_ok;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 3) {
        std::fputs("usage: evenflow-sandbox <shared memory name> <engine process id>\n", stderr);
        return exit_usage;
    }
    char* end = nullptr;
    const long long parent = std::strtoll(argv[2], &end, 10);
    if (end == argv[2] || *end != '\0' || parent <= 0) {
        std::fputs("evenflow-sandbox: the engine process id must be a positive number\n", stderr);
        return exit_usage;
    }
    const int code = run(argv[1], parent);
    // Skip plugin libraries' static destructors: the plugins are gone, and a
    // library's tidy-up is not the engine's business.
    std::_Exit(code);
}
