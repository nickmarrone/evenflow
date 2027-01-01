// SPDX-License-Identifier: AGPL-3.0-or-later

#include "clap_plugin.hpp"

#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/plugin_presets.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/spsc_queue.hpp>
#include <evenflow/engine/version.hpp>

#include <clap/clap.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace evenflow::sandbox {

namespace fs = std::filesystem;
namespace protocol = engine::sandbox_protocol;
using engine::ExpressionWay;
using engine::PluginEdit;
using engine::PluginEvent;
using engine::Sandbox;
using engine::utf8;

namespace {

union ClapEvent {
    clap_event_header_t header;
    clap_event_note_t note;
    clap_event_note_expression_t expression;
    clap_event_param_value_t param_value;
    clap_event_param_mod_t param_mod;
    clap_event_midi_t midi;
    clap_event_transport_t transport;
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

clap_event_transport_t transport_event(const engine::PluginTransport& from)
{
    const auto beats = [](double quarters) {
        return static_cast<clap_beattime>(
            std::llround(quarters * static_cast<double>(CLAP_BEATTIME_FACTOR)));
    };
    clap_event_transport_t event{};
    event.header = header_for(from.frame, CLAP_EVENT_TRANSPORT, sizeof event);
    event.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE
                  | CLAP_TRANSPORT_HAS_SECONDS_TIMELINE | CLAP_TRANSPORT_HAS_TIME_SIGNATURE;
    if (from.playing) {
        event.flags |= CLAP_TRANSPORT_IS_PLAYING;
    }
    if (from.loops) {
        event.flags |= CLAP_TRANSPORT_IS_LOOP_ACTIVE;
    }
    const auto seconds = [&](double quarters) {
        return static_cast<clap_sectime>(std::llround(
            quarters * 60.0 / from.bpm * static_cast<double>(CLAP_SECTIME_FACTOR)));
    };
    event.song_pos_beats = beats(from.quarters);
    event.song_pos_seconds = static_cast<clap_sectime>(
        std::llround(from.seconds * static_cast<double>(CLAP_SECTIME_FACTOR)));
    event.tempo = from.bpm;
    event.loop_start_beats = beats(from.loop_start);
    event.loop_end_beats = beats(from.loop_end);
    event.loop_start_seconds = seconds(from.loop_start);
    event.loop_end_seconds = seconds(from.loop_end);
    event.bar_start = beats(from.bar_start);
    event.bar_number = from.bar;
    event.tsig_num = from.numerator;
    event.tsig_denom = from.denominator;
    return event;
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

// What its editors go into here.
#if defined(_WIN32)
constexpr const char* window_api = CLAP_WINDOW_API_WIN32;
#elif defined(__APPLE__)
constexpr const char* window_api = CLAP_WINDOW_API_COCOA;
#else
constexpr const char* window_api = CLAP_WINDOW_API_X11;
#endif

clap_window_t window_for(std::uintptr_t handle)
{
    clap_window_t window{};
    window.api = window_api;
#if defined(_WIN32) || defined(__APPLE__)
    window.ptr = reinterpret_cast<void*>(handle);
#else
    window.x11 = static_cast<clap_xwnd>(handle);
#endif
    return window;
}

// What a plugin asks of its editor's window, from whatever thread.
struct EditorRequests {
    std::atomic<bool> close{false};
    // Width and height in one, 0 being none.
    std::atomic<std::uint64_t> size{0};

    static std::uint64_t packed(WindowSize size)
    {
        return (std::uint64_t{size.width} << 32) | size.height;
    }
};

// A plugin's editor through CLAP's gui extension.
class ClapEditor final : public EditorView {
public:
    ClapEditor(const clap_plugin_t& plugin, const clap_plugin_gui_t& gui, EditorRequests& requests,
               EditorWindow*& window, WindowSystem& system, std::uint64_t owner)
        : plugin_(plugin), gui_(gui), requests_(requests), window_(window)
    {
        requests_.close = false;
        requests_.size = 0;
        const bool embeds = gui_.is_api_supported(&plugin_, window_api, false);
        if (!embeds && !gui_.is_api_supported(&plugin_, window_api, true)) {
            throw std::runtime_error("the plugin's editor cannot open on this system");
        }
        own_window_ = !embeds;
        // Asks for a display, so the plugin does not have to fail for want of one.
        const double scale = system.scale();
        if (!gui_.create(&plugin_, window_api, own_window_)) {
            throw std::runtime_error("the plugin could not make its editor");
        }
#ifndef __APPLE__
        if (gui_.set_scale != nullptr) {
            (void)gui_.set_scale(&plugin_, scale);
        }
#else
        (void)scale;
#endif
        if (own_window_ && owner != 0 && gui_.set_transient != nullptr) {
            const clap_window_t above = window_for(static_cast<std::uintptr_t>(owner));
            (void)gui_.set_transient(&plugin_, &above);
        }
    }
    ~ClapEditor() override
    {
        gui_.destroy(&plugin_);
        window_ = nullptr;
    }

    WindowSize size() override
    {
        WindowSize size;
        if (!gui_.get_size(&plugin_, &size.width, &size.height)) {
            throw std::runtime_error("the plugin's editor has no size");
        }
        return size;
    }

    bool resizable() override
    {
        return gui_.can_resize != nullptr && gui_.can_resize(&plugin_);
    }

    void attach(EditorWindow& window) override
    {
        window_ = &window;
        const clap_window_t parent = window_for(window.handle());
        if (!gui_.set_parent(&plugin_, &parent)) {
            throw std::runtime_error("the plugin's editor would not go into its window");
        }
    }

    WindowSize fit(WindowSize wanted) override
    {
        WindowSize size = wanted;
        return gui_.adjust_size != nullptr
                       && gui_.adjust_size(&plugin_, &size.width, &size.height)
                   ? size
                   : wanted;
    }

    void resized(WindowSize size) override
    {
        (void)gui_.set_size(&plugin_, size.width, size.height);
    }

    void shown(bool visible) override
    {
        (void)(visible ? gui_.show(&plugin_) : gui_.hide(&plugin_));
    }

    void follow() override
    {
        const std::uint64_t size = requests_.size.exchange(0);
        if (size != 0 && window_ != nullptr) {
            window_->resize({static_cast<std::uint32_t>(size >> 32),
                             static_cast<std::uint32_t>(size & 0xffffffffu)});
        }
    }

    bool has_own_window() const override { return own_window_; }

    void set_title(const std::string& title) override
    {
        if (gui_.suggest_title != nullptr) {
            gui_.suggest_title(&plugin_, title.c_str());
        }
    }

    bool closed() const override { return requests_.close; }

private:
    const clap_plugin_t& plugin_;
    const clap_plugin_gui_t& gui_;
    EditorRequests& requests_;
    EditorWindow*& window_; // the plugin's, while it has one
    bool own_window_ = false;
};

class ClapPlugin final : public PluginInstance {
public:
    ClapPlugin()
    {
        host_.clap_version = CLAP_VERSION;
        host_.host_data = this;
        host_.name = "Evenflow";
        host_.vendor = "Evenflow";
        host_.url = "https://github.com/nickmarrone/evenflow";
        host_.version = version_.c_str();
        host_.get_extension = [](const clap_host_t*, const char* id) -> const void* {
            static constexpr clap_host_latency_t latency{[](const clap_host_t* host) {
                static_cast<ClapPlugin*>(host->host_data)->request_restart();
            }};
            static constexpr clap_host_params_t params{
                // The plugin changed values by itself, as a preset picked in its
                // editor does. A new list of parameters is not followed yet.
                [](const clap_host_t* host, clap_param_rescan_flags flags) {
                    if ((flags & (CLAP_PARAM_RESCAN_VALUES | CLAP_PARAM_RESCAN_ALL)) != 0) {
                        static_cast<ClapPlugin*>(host->host_data)
                            ->values_changed_.store(true, std::memory_order_release);
                    }
                },
                [](const clap_host_t*, clap_id, clap_param_clear_flags) {},
                [](const clap_host_t* host) {
                    static_cast<ClapPlugin*>(host->host_data)
                        ->flush_requested_.store(true, std::memory_order_release);
                }};
            // Whether a preset was loaded is what from_location() returns.
            static constexpr clap_host_preset_load_t presets{
                [](const clap_host_t*, std::uint32_t, const char*, const char*, std::int32_t,
                   const char*) {},
                [](const clap_host_t* host, std::uint32_t, const char*, const char*) {
                    static_cast<ClapPlugin*>(host->host_data)
                        ->values_changed_.store(true, std::memory_order_release);
                }};
            if (std::strcmp(id, CLAP_EXT_PRESET_LOAD) == 0
                || std::strcmp(id, CLAP_EXT_PRESET_LOAD_COMPAT) == 0) {
                return &presets;
            }
            if (std::strcmp(id, CLAP_EXT_LATENCY) == 0) {
                return &latency;
            }
            if (std::strcmp(id, CLAP_EXT_PARAMS) == 0) {
                return &params;
            }
            return editor_extension(id);
        };
        host_.request_restart = [](const clap_host_t* host) {
            static_cast<ClapPlugin*>(host->host_data)->request_restart();
        };
        host_.request_process = [](const clap_host_t*) {};
        host_.request_callback = [](const clap_host_t* host) {
            static_cast<ClapPlugin*>(host->host_data)
                ->callback_requested_.store(true, std::memory_order_release);
        };
        // A note that is tuned is two events.
        events_.resize(2 * Sandbox::event_capacity + Sandbox::transport_capacity);
        order_.resize(events_.size());
        given_order_.resize(Sandbox::event_capacity);
    }

    ~ClapPlugin() override
    {
        if (plugin_ != nullptr) {
            plugin_->destroy(plugin_);
        }
    }

    // Creates plugin `id` from `entry`. Throws std::runtime_error.
    void create(const clap_plugin_entry_t& entry, const std::string& id)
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
        params_ = static_cast<const clap_plugin_params_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_PARAMS));
    }

    // ---- Main thread ----

    void run_offline() override
    {
        const auto* const render = static_cast<const clap_plugin_render_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_RENDER));
        if (render != nullptr && render->set != nullptr) {
            (void)render->set(plugin_, CLAP_RENDER_OFFLINE);
        }
    }

    void activate(double sample_rate, std::uint32_t max_frames, bool) override
    {
        const auto* ports = static_cast<const clap_plugin_audio_ports_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_AUDIO_PORTS));
        read_ports(ports, true, max_frames, inputs_, input_buffers_, main_input_);
        read_ports(ports, false, max_frames, outputs_, output_buffers_, main_output_);
        // The first other input with a channel takes the sidechain.
        sidechain_ = -1;
        for (std::size_t n = 0; n < inputs_.size() && sidechain_ < 0; ++n) {
            if (static_cast<int>(n) != main_input_ && inputs_[n].channels > 0) {
                sidechain_ = static_cast<int>(n);
            }
        }
        const std::uint32_t dialects = note_dialects();
        takes_mpe_ = (dialects & CLAP_NOTE_DIALECT_MIDI_MPE) != 0;
        takes_midi_ = takes_mpe_ || (dialects & CLAP_NOTE_DIALECT_MIDI) != 0;
        midi_notes_ = takes_midi_ && (dialects & CLAP_NOTE_DIALECT_CLAP) == 0;
        takes_notes_ = (dialects & CLAP_NOTE_DIALECT_CLAP) != 0;
        if (!plugin_->activate(plugin_, sample_rate, 1, max_frames)) {
            throw std::runtime_error("the plugin refused to activate");
        }
        restarted(); // a plugin may say its latency changed as it is activated
    }

    void deactivate() noexcept override { plugin_->deactivate(plugin_); }

    [[nodiscard]] bool takes_sidechain() const override { return sidechain_ >= 0; }
    [[nodiscard]] bool tunes_notes() const override { return takes_notes_; }
    [[nodiscard]] ExpressionWay expression_way() const override
    {
        return takes_notes_ ? ExpressionWay::each_note
               : takes_mpe_ ? ExpressionWay::channels
                            : ExpressionWay::most_recent;
    }

    [[nodiscard]] std::vector<std::string> further_outputs() const override
    {
        std::vector<std::string> names;
        for (std::size_t n = 0; n < outputs_.size(); ++n) {
            if (static_cast<int>(n) != main_output_) {
                names.push_back(outputs_[n].name);
            }
        }
        return names;
    }

    std::uint32_t latency() override
    {
        const auto* ext = static_cast<const clap_plugin_latency_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_LATENCY));
        return ext != nullptr && ext->get != nullptr ? ext->get(plugin_) : 0;
    }

    std::uint32_t list_parameters(std::uint32_t first, std::uint32_t& filled,
                                  protocol::ParameterRecord* records,
                                  std::size_t capacity) override
    {
        filled = 0;
        const clap_plugin_params_t* const params = params_;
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
            const auto flag = [&info](std::uint32_t clap, std::uint32_t ours) {
                return (info.flags & clap) != 0 ? ours : 0U;
            };
            record.flags = flag(CLAP_PARAM_IS_STEPPED, protocol::parameter_stepped)
                           | flag(CLAP_PARAM_IS_HIDDEN, protocol::parameter_hidden)
                           | flag(CLAP_PARAM_IS_READONLY, protocol::parameter_read_only)
                           | flag(CLAP_PARAM_IS_MODULATABLE, protocol::parameter_modulatable);
            // A note sent as MIDI has no id to name it by.
            if ((info.flags & CLAP_PARAM_IS_MODULATABLE) != 0 && !midi_notes_) {
                record.flags |=
                    flag(CLAP_PARAM_IS_MODULATABLE_PER_NOTE_ID, protocol::parameter_per_note);
            }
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

    bool save_state(std::vector<char>& bytes) override
    {
        const auto* ext = static_cast<const clap_plugin_state_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_STATE));
        if (ext == nullptr || ext->save == nullptr) {
            return false;
        }
        const clap_ostream_t stream{
            &bytes, [](const clap_ostream_t* out, const void* buffer, std::uint64_t size) {
                auto& into = *static_cast<std::vector<char>*>(out->ctx);
                if (into.size() + size > Sandbox::max_state_bytes) {
                    return std::int64_t{-1};
                }
                const char* from = static_cast<const char*>(buffer);
                into.insert(into.end(), from, from + size);
                return static_cast<std::int64_t>(size);
            }};
        if (!ext->save(plugin_, &stream)) {
            throw std::runtime_error("the plugin could not save its state");
        }
        return true;
    }

    void load_state(const std::vector<char>& bytes) override
    {
        if (const auto preset = engine::clap_preset_place({bytes.data(), bytes.size()})) {
            load_preset(*preset);
            return;
        }
        const auto* ext = static_cast<const clap_plugin_state_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_STATE));
        if (ext == nullptr || ext->load == nullptr) {
            throw std::runtime_error("the plugin takes no state");
        }
        struct Reader {
            const std::vector<char>& bytes;
            std::size_t at = 0;
        } reader{bytes};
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

    // Has the plugin read one of its presets itself (BRW-9).
    void load_preset(const engine::ClapPresetPlace& preset)
    {
        const void* found = plugin_->get_extension(plugin_, CLAP_EXT_PRESET_LOAD);
        if (found == nullptr) {
            found = plugin_->get_extension(plugin_, CLAP_EXT_PRESET_LOAD_COMPAT);
        }
        const auto* ext = static_cast<const clap_plugin_preset_load_t*>(found);
        if (ext == nullptr || ext->from_location == nullptr
            || !ext->from_location(plugin_,
                                   preset.in_plugin ? CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN
                                                    : CLAP_PRESET_DISCOVERY_LOCATION_FILE,
                                   preset.in_plugin ? nullptr : preset.file.c_str(),
                                   preset.key.empty() ? nullptr : preset.key.c_str())) {
            throw std::runtime_error("the plugin could not load its preset");
        }
    }

    void run_callback() override
    {
        if (callback_requested_.exchange(false, std::memory_order_acq_rel)) {
            plugin_->on_main_thread(plugin_);
        }
        PluginInstance::run_callback();
    }

    std::unique_ptr<EditorView> make_editor(WindowSystem& system, std::uint64_t owner) override
    {
        const auto* gui = static_cast<const clap_plugin_gui_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_GUI));
        if (gui == nullptr) {
            return nullptr;
        }
        return std::make_unique<ClapEditor>(*plugin_, *gui, editor_requests_, editor_window_,
                                            system, owner);
    }

    // ---- Audio thread ----

    // With no block to process, this is how a plugin says what its user did in its
    // editor.
    void between_blocks() noexcept override
    {
        if (!flush_requested_.exchange(false, std::memory_order_acq_rel) || params_ == nullptr
            || params_->flush == nullptr) {
            return;
        }
        event_count_ = 0;
        const clap_input_events_t in_events{this, &ClapPlugin::event_count, &ClapPlugin::event_at};
        const clap_output_events_t out_events{this, &ClapPlugin::take_event};
        params_->flush(plugin_, &in_events, &out_events);
    }

    bool start_processing() noexcept override { return plugin_->start_processing(plugin_); }

    void stop_processing() noexcept override { plugin_->stop_processing(plugin_); }

    void reset() noexcept override { plugin_->reset(plugin_); }

    void process(std::uint32_t frames, float* const in[2], float* const out[2],
                 const float* const* sidechain, const PluginEvent* events,
                 std::uint32_t event_count,
                 std::span<const engine::PluginTransport> transport) noexcept override
    {
        // The main ports use the shared memory; any others their own buffers.
        if (sidechain_ >= 0) {
            const Port& port = inputs_[static_cast<std::size_t>(sidechain_)];
            fill_sidechain(port.pointers.data(), port.channels, sidechain, frames);
        }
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

        ended_count_ = 0;
        event_count_ = 0;
        const std::uint32_t given = std::min(event_count, Sandbox::event_capacity);
        order_by_time(events, given, frames, given_order_.data());
        for (std::uint32_t n = 0; n < given; ++n) {
            const PluginEvent& event = events[given_order_[n]];
            if (event.kind == PluginEvent::Kind::midi && !takes_midi_) {
                continue;
            }
            events_[event_count_] = to_clap(midi_notes_ ? as_midi(event) : event,
                                            std::min(event.offset, frames - 1));
            order_[event_count_] = event_count_;
            ++event_count_;
            // The note's own tuning comes right after its start. In MIDI there is none.
            if (event.kind == PluginEvent::Kind::note_on && event.tune != 0.0 && !midi_notes_) {
                PluginEvent tuning = event;
                tuning.kind = PluginEvent::Kind::note_expression;
                tuning.id = CLAP_NOTE_EXPRESSION_TUNING;
                tuning.value = event.tune;
                events_[event_count_] = to_clap(tuning, std::min(event.offset, frames - 1));
                order_[event_count_] = event_count_;
                ++event_count_;
            }
        }
        clap_event_transport_t begins{};
        if (!transport.empty()) {
            begins = transport_event(transport.front());
            for (const engine::PluginTransport& change : transport.subspan(1)) {
                insert(transport_event(change), change.frame);
            }
        }
        const clap_input_events_t in_events{this, &ClapPlugin::event_count, &ClapPlugin::event_at};
        const clap_output_events_t out_events{this, &ClapPlugin::take_event};

        clap_process_t data{};
        data.steady_time = -1;
        data.frames_count = frames;
        data.transport = transport.empty() ? nullptr : &begins;
        data.audio_inputs = input_buffers_.empty() ? nullptr : input_buffers_.data();
        data.audio_outputs = output_buffers_.empty() ? nullptr : output_buffers_.data();
        data.audio_inputs_count = static_cast<std::uint32_t>(input_buffers_.size());
        data.audio_outputs_count = static_cast<std::uint32_t>(output_buffers_.size());
        data.in_events = &in_events;
        data.out_events = &out_events;
        if (plugin_->process(plugin_, &data) == CLAP_PROCESS_ERROR) {
            std::fill_n(out[0], frames, 0.0f);
            std::fill_n(out[1], frames, 0.0f);
            silence_further(frames);
            return;
        }
        // A mono output plays on both sides (TRK-4).
        if (main_output_ >= 0 && outputs_[static_cast<std::size_t>(main_output_)].channels == 1) {
            std::copy_n(out[0], frames, out[1]);
        }
    }

    [[nodiscard]] std::span<const engine::EndedNote> ended_notes() const noexcept override
    {
        return std::span<const engine::EndedNote>(ended_.data(), ended_count_);
    }

    [[nodiscard]] Channels further_output(std::size_t n) noexcept override
    {
        if (main_output_ < 0) {
            return {}; // it has no outputs
        }
        const std::size_t index = n < static_cast<std::size_t>(main_output_) ? n : n + 1;
        if (index >= outputs_.size() || outputs_[index].pointers.empty()) {
            return {};
        }
        const std::vector<float*>& channels = outputs_[index].pointers;
        return {channels[0], channels[channels.size() > 1 ? 1 : 0]};
    }

private:
    static ClapPlugin& of(const clap_host_t* host)
    {
        return *static_cast<ClapPlugin*>(host->host_data);
    }

    // What an editor needs of its host.
    static const void* editor_extension(const char* id)
    {
        static constexpr clap_host_gui_t gui{
            [](const clap_host_t*) {}, // the hints are asked for when they are needed
            [](const clap_host_t* host, std::uint32_t width, std::uint32_t height) {
                ClapPlugin& self = of(host);
                if (width == 0 || height == 0) {
                    return false;
                }
                const WindowSize size{width, height};
                if (std::this_thread::get_id() != self.main_thread_) {
                    self.editor_requests_.size = EditorRequests::packed(size);
                } else if (self.editor_window_ != nullptr) {
                    self.editor_window_->resize(size);
                }
                return true; // if it has no window yet, it will be asked for its size
            },
            [](const clap_host_t*) { return false; }, // that is for the user to ask for
            [](const clap_host_t* host) {
                of(host).editor_requests_.close = true;
                return true;
            },
            [](const clap_host_t* host, bool) { of(host).editor_requests_.close = true; }};
        static constexpr clap_host_timer_support_t timers{
            [](const clap_host_t* host, std::uint32_t period, clap_id* timer) {
                ClapPlugin& self = of(host);
                // The plugin learns the number before the timer first runs.
                const auto number = std::make_shared<clap_id>(CLAP_INVALID_ID);
                *number = self.work().add_timer(std::chrono::milliseconds(period), [&self, number] {
                    const auto* ext = static_cast<const clap_plugin_timer_support_t*>(
                        self.plugin_->get_extension(self.plugin_, CLAP_EXT_TIMER_SUPPORT));
                    if (ext != nullptr) {
                        ext->on_timer(self.plugin_, *number);
                    }
                });
                *timer = *number;
                return true;
            },
            [](const clap_host_t* host, clap_id timer) {
                return of(host).work().remove_timer(timer);
            }};
        if (std::strcmp(id, CLAP_EXT_GUI) == 0) {
            return &gui;
        }
        if (std::strcmp(id, CLAP_EXT_TIMER_SUPPORT) == 0) {
            return &timers;
        }
#ifndef _WIN32
        static constexpr clap_host_posix_fd_support_t files{
            [](const clap_host_t* host, int file, clap_posix_fd_flags_t flags) {
                of(host).add_file(file, flags);
                return true;
            },
            [](const clap_host_t* host, int file, clap_posix_fd_flags_t flags) {
                ClapPlugin& self = of(host);
                if (!self.remove_file(file)) {
                    return false;
                }
                self.add_file(file, flags);
                return true;
            },
            [](const clap_host_t* host, int file) { return of(host).remove_file(file); }};
        if (std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT) == 0) {
            return &files;
        }
#endif
        return nullptr;
    }

#ifndef _WIN32
    void add_file(int file, clap_posix_fd_flags_t flags)
    {
        const auto events = static_cast<short>(((flags & CLAP_POSIX_FD_READ) != 0 ? POLLIN : 0)
                                               | ((flags & CLAP_POSIX_FD_WRITE) != 0 ? POLLOUT : 0));
        const MainLoopWork::Id id = work().add_file(file, events, [this, file](short ready) {
            const auto* ext = static_cast<const clap_plugin_posix_fd_support_t*>(
                plugin_->get_extension(plugin_, CLAP_EXT_POSIX_FD_SUPPORT));
            clap_posix_fd_flags_t what = 0;
            if ((ready & (POLLIN | POLLHUP)) != 0) {
                what |= CLAP_POSIX_FD_READ;
            }
            if ((ready & POLLOUT) != 0) {
                what |= CLAP_POSIX_FD_WRITE;
            }
            if ((ready & (POLLERR | POLLNVAL)) != 0) {
                what |= CLAP_POSIX_FD_ERROR;
            }
            if (ext != nullptr) {
                ext->on_fd(plugin_, file, what);
            }
        });
        files_.emplace_back(file, id);
    }

    bool remove_file(int file)
    {
        const auto found = std::ranges::find(files_, file, &std::pair<int, MainLoopWork::Id>::first);
        if (found == files_.end()) {
            return false;
        }
        (void)work().remove_file(found->second);
        files_.erase(found);
        return true;
    }
#endif

    // One audio port as the plugin declared it, with room for every channel
    // it has; the main ports' first two channels point into the shared memory
    // instead, block by block.
    struct Port {
        std::uint32_t channels = 0;
        std::string name;
        std::vector<std::vector<float>> storage;
        std::vector<float*> pointers;
    };

    // Audio thread: puts the change of the transport among the block's events, before those
    // of the same frame.
    void insert(const clap_event_transport_t& change, std::uint32_t frame) noexcept
    {
        if (event_count_ == events_.size()) {
            return;
        }
        const auto first = order_.begin();
        const auto last = first + static_cast<std::ptrdiff_t>(event_count_);
        const auto place = std::find_if(
            first, last, [&](std::uint32_t n) { return events_[n].header.time >= frame; });
        std::copy_backward(place, last, last + 1);
        *place = event_count_;
        events_[event_count_].transport = change;
        ++event_count_;
    }
    static std::uint32_t event_count(const clap_input_events_t* list)
    {
        return static_cast<const ClapPlugin*>(list->ctx)->event_count_;
    }
    static const clap_event_header_t* event_at(const clap_input_events_t* list,
                                               std::uint32_t index)
    {
        const auto* self = static_cast<const ClapPlugin*>(list->ctx);
        return &self->events_[self->order_[index]].header;
    }

    // Audio thread: an event from the plugin. Only the ends of notes, and what it does to a
    // parameter as a whole, matter here.
    static bool take_event(const clap_output_events_t* list, const clap_event_header_t* event)
    {
        auto* const self = static_cast<ClapPlugin*>(list->ctx);
        if (event->space_id != CLAP_CORE_EVENT_SPACE_ID) {
            return true;
        }
        if (event->type == CLAP_EVENT_NOTE_END) {
            const auto& note = *reinterpret_cast<const clap_event_note_t*>(event);
            if (self->ended_count_ < self->ended_.size()) {
                self->ended_[self->ended_count_++] = {
                    .note_id = note.note_id, .channel = note.channel, .key = note.key};
            }
            return true;
        }
        PluginEdit edit;
        if (event->type == CLAP_EVENT_PARAM_VALUE) {
            const auto& value = *reinterpret_cast<const clap_event_param_value_t*>(event);
            if (value.note_id >= 0 || value.key >= 0) {
                return true;
            }
            edit = {.parameter = value.param_id, .value = value.value};
        } else if (event->type == CLAP_EVENT_PARAM_GESTURE_BEGIN
                   || event->type == CLAP_EVENT_PARAM_GESTURE_END) {
            const auto& gesture = *reinterpret_cast<const clap_event_param_gesture_t*>(event);
            edit = {.kind = event->type == CLAP_EVENT_PARAM_GESTURE_BEGIN ? PluginEdit::Kind::begin
                                                                          : PluginEdit::Kind::end,
                    .parameter = gesture.param_id};
        } else {
            return true;
        }
        if (!self->audio_edits_.try_push(edit)) {
            // The main thread is far behind: it asks for the values instead.
            self->values_changed_.store(true, std::memory_order_release);
        }
        return true;
    }

    void collect_edits() override
    {
        // Before the edits are taken, so one that did not fit is not missed.
        const bool ask = values_changed_.exchange(false, std::memory_order_acq_rel);
        while (const auto edit = audio_edits_.try_pop()) {
            add_edit(edit->kind, edit->parameter, edit->value);
        }
        if (!ask || params_ == nullptr || params_->count == nullptr || params_->get_info == nullptr
            || params_->get_value == nullptr) {
            return;
        }
        const std::uint32_t total = params_->count(plugin_);
        for (std::uint32_t index = 0; index < total; ++index) {
            clap_param_info_t info{};
            double value = 0.0;
            if (params_->get_info(plugin_, index, &info)
                && params_->get_value(plugin_, info.id, &value)) {
                add_edit(PluginEdit::Kind::reported, info.id, value);
            }
        }
    }

    // What the plugin's first note port, where its notes go, takes: CLAP's own note events,
    // MIDI messages, or both. A controller's (MID-41) are only ever messages.
    [[nodiscard]] std::uint32_t note_dialects() const
    {
        const auto* ports = static_cast<const clap_plugin_note_ports_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_NOTE_PORTS));
        clap_note_port_info_t info{};
        if (ports == nullptr || ports->count(plugin_, true) == 0 ||
            !ports->get(plugin_, 0, true, &info)) {
            return 0;
        }
        return info.supported_dialects;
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
            port.name.assign(info.name, std::find(info.name, std::end(info.name), '\0'));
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

    std::string version_{engine::version()};
    clap_host_t host_{};
    const clap_plugin_t* plugin_ = nullptr;
    const clap_plugin_params_t* params_ = nullptr; // null if it has none
    const std::thread::id main_thread_ = std::this_thread::get_id();
    EditorRequests editor_requests_;
    EditorWindow* editor_window_ = nullptr; // what its editor is in
#ifndef _WIN32
    std::vector<std::pair<int, MainLoopWork::Id>> files_;
#endif
    std::atomic<bool> callback_requested_{false};
    std::atomic<bool> flush_requested_{false};
    // Its values are to be asked for, as they changed in a way not told.
    std::atomic<bool> values_changed_{false};
    // From the audio thread to the main thread.
    engine::SpscQueue<PluginEdit, 1024> audio_edits_;

    std::vector<Port> inputs_;
    std::vector<Port> outputs_;
    std::vector<clap_audio_buffer_t> input_buffers_;
    std::vector<clap_audio_buffer_t> output_buffers_;
    int main_input_ = -1;
    int sidechain_ = -1; // the input that takes one
    int main_output_ = -1;
    bool takes_mpe_ = false;
    bool takes_notes_ = false; // as notes, with what is said of single ones
    bool midi_notes_ = false; // and nothing else
    bool takes_midi_ = false;
    std::vector<ClapEvent> events_;
    std::vector<std::uint32_t> order_;
    std::vector<std::uint32_t> given_order_; // of what process() is given
    std::uint32_t event_count_ = 0;
    std::array<engine::EndedNote, Sandbox::ended_capacity> ended_{};
    std::size_t ended_count_ = 0;
};

} // namespace

std::unique_ptr<PluginInstance> ClapHost::create(const fs::path& file, const std::string& id)
{
    auto plugin = std::make_unique<ClapPlugin>();
    plugin->create(entry(file), id);
    return plugin;
}

const clap_plugin_entry& ClapHost::entry(const fs::path& file)
{
    if (const auto found = loaded_.find(file); found != loaded_.end()) {
        return *found->second;
    }
    const fs::path module = engine::clap_module_path(file);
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

} // namespace evenflow::sandbox
