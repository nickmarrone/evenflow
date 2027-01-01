// SPDX-License-Identifier: AGPL-3.0-or-later

// The CLAP build of a test plugin (TEST-5). One source file, compiled once per
// plugin with EVENFLOW_TEST_PLUGIN_KIND set to a Kind. It records what it
// receives with the recorder log (common/recorder_log.hpp). Written straight
// against the CLAP headers.

#include "common/plugin_core.hpp"
#include "common/test_editor.hpp"

#include <clap/clap.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

#ifndef EVENFLOW_TEST_PLUGIN_KIND
#error "EVENFLOW_TEST_PLUGIN_KIND must be a Kind enumerator, e.g. Kind::crash"
#endif

namespace evenflow::test_plugins {
namespace {

constexpr Kind plugin_kind = EVENFLOW_TEST_PLUGIN_KIND;
constexpr PluginSpec plugin_spec = spec_for(plugin_kind);

// The strings CLAP wants as C strings: the spec's views all point at literals.
constexpr const char* c_str(std::string_view view)
{
    return view.data();
}

constexpr const char* const instrument_features[] = {
    CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, CLAP_PLUGIN_FEATURE_STEREO,
    nullptr};
constexpr const char* const effect_features[] = {
    CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_UTILITY, CLAP_PLUGIN_FEATURE_STEREO,
    nullptr};

const clap_plugin_descriptor_t descriptor = {
    CLAP_VERSION,
    c_str(plugin_spec.clap_id),
    c_str(plugin_spec.name),
    "Evenflow",
    "https://github.com/nickmarrone/evenflow",
    "",
    "",
    "1.0.0",
    c_str(plugin_spec.description),
    plugin_spec.takes_audio_input ? effect_features : instrument_features,
};

void copy_text(char* destination, std::size_t capacity, std::string_view text)
{
    std::snprintf(destination, capacity, "%.*s", static_cast<int>(text.size()), text.data());
}

class ClapInstance
{
public:
    explicit ClapInstance(const clap_host_t* host) : core_(plugin_kind, "clap"), host_(host)
    {
        plugin_.desc = &descriptor;
        plugin_.plugin_data = this;
        plugin_.init = [](const clap_plugin_t*) {
            // A plugin that is slow to load (recorder_log.hpp), for tests of PLG-13.
            if (const std::int64_t delay = load_delay_ms(); delay > 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(delay));
            }
            return true;
        };
        plugin_.destroy = [](const clap_plugin_t* plugin) { delete self(plugin); };
        plugin_.activate = [](const clap_plugin_t* plugin, double sample_rate, std::uint32_t,
                              std::uint32_t max_frames) {
            self(plugin)->core_.activate(sample_rate, max_frames);
            return true;
        };
        plugin_.deactivate = [](const clap_plugin_t* plugin) { self(plugin)->core_.deactivate(); };
        plugin_.start_processing = [](const clap_plugin_t*) { return true; };
        plugin_.stop_processing = [](const clap_plugin_t*) {};
        plugin_.reset = [](const clap_plugin_t* plugin) { self(plugin)->core_.reset(); };
        plugin_.process = [](const clap_plugin_t* plugin, const clap_process_t* process) {
            return self(plugin)->process(*process);
        };
        plugin_.get_extension = [](const clap_plugin_t*, const char* id) -> const void* {
            return extension(id);
        };
        plugin_.on_main_thread = [](const clap_plugin_t* plugin) {
            ClapInstance* const instance = self(plugin);
            if (instance->values_changed_.exchange(false)) {
                const auto* const params = static_cast<const clap_host_params_t*>(
                    instance->host_->get_extension(instance->host_, CLAP_EXT_PARAMS));
                if (params != nullptr) {
                    params->rescan(instance->host_, CLAP_PARAM_RESCAN_VALUES);
                }
            }
        };
    }

    const clap_plugin_t* plugin() const { return &plugin_; }

private:
    static ClapInstance* self(const clap_plugin_t* plugin)
    {
        return static_cast<ClapInstance*>(plugin->plugin_data);
    }

    // ---- events ----------------------------------------------------------

    static std::int64_t id_of(std::int32_t value) { return value; }

    void record(const clap_event_transport_t& told)
    {
        if (!core_.log().wants_transport()) {
            return;
        }
        const auto beats = [](clap_beattime time) {
            return static_cast<double>(time) / static_cast<double>(CLAP_BEATTIME_FACTOR);
        };
        const auto is = [&](std::uint32_t flag) {
            return static_cast<std::int64_t>((told.flags & flag) != 0 ? 1 : 0);
        };
        core_.log().event(
            "transport",
            {{"offset", static_cast<std::int64_t>(told.header.time)},
             {"playing", is(CLAP_TRANSPORT_IS_PLAYING)},
             {"tempo", told.tempo},
             {"beats", beats(told.song_pos_beats)},
             {"seconds", static_cast<double>(told.song_pos_seconds)
                             / static_cast<double>(CLAP_SECTIME_FACTOR)},
             {"bar_start", beats(told.bar_start)},
             {"numerator", static_cast<std::int64_t>(told.tsig_num)},
             {"denominator", static_cast<std::int64_t>(told.tsig_denom)},
             {"loops", is(CLAP_TRANSPORT_IS_LOOP_ACTIVE)},
             {"loop_start", beats(told.loop_start_beats)},
             {"loop_end", beats(told.loop_end_beats)}});
    }

    void handle(const clap_event_header_t& header)
    {
        if (header.space_id != CLAP_CORE_EVENT_SPACE_ID) {
            return;
        }
        RecorderLog& log = core_.log();
        const auto offset = static_cast<std::int64_t>(header.time);
        switch (header.type) {
        case CLAP_EVENT_NOTE_ON:
        case CLAP_EVENT_NOTE_OFF:
        case CLAP_EVENT_NOTE_CHOKE: {
            const auto& note = *reinterpret_cast<const clap_event_note_t*>(&header);
            const std::string_view kind = header.type == CLAP_EVENT_NOTE_ON    ? "note_on"
                                          : header.type == CLAP_EVENT_NOTE_OFF ? "note_off"
                                                                               : "note_choke";
            log.event(kind, {{"offset", offset},
                             {"note_id", id_of(note.note_id)},
                             {"port", id_of(note.port_index)},
                             {"channel", id_of(note.channel)},
                             {"key", id_of(note.key)},
                             {"velocity", note.velocity}});
            if (header.type == CLAP_EVENT_NOTE_ON) {
                core_.note_on(note.key, note.velocity);
                core_.crash_if_commanded_by_note(note.key);
            } else {
                core_.note_off(note.key);
                releasing_.push_back({.note = note, .left = release_frames()});
            }
            break;
        }
        case CLAP_EVENT_NOTE_EXPRESSION: {
            const auto& expression =
                *reinterpret_cast<const clap_event_note_expression_t*>(&header);
            log.event("note_expr", {{"offset", offset},
                                    {"note_id", id_of(expression.note_id)},
                                    {"port", id_of(expression.port_index)},
                                    {"channel", id_of(expression.channel)},
                                    {"key", id_of(expression.key)},
                                    {"expr", id_of(expression.expression_id)},
                                    {"value", expression.value}});
            break;
        }
        case CLAP_EVENT_PARAM_VALUE: {
            const auto& param = *reinterpret_cast<const clap_event_param_value_t*>(&header);
            log.event("param_value", {{"offset", offset},
                                      {"param", static_cast<std::int64_t>(param.param_id)},
                                      {"port", id_of(param.port_index)},
                                      {"channel", id_of(param.channel)},
                                      {"key", id_of(param.key)},
                                      {"note_id", id_of(param.note_id)},
                                      {"value", param.value}});
            if (param.param_id < param_slots) {
                if (param.param_id == param_mode && param.value != core_.value(param_mode)
                    && !environment(edits_env).empty()) {
                    edit(scripted_edits(param.value));
                }
                core_.set_value(param.param_id, param.value);
                core_.crash_if_commanded_by_param(param.param_id);
                ask_for_latency();
            }
            break;
        }
        case CLAP_EVENT_PARAM_MOD: {
            const auto& mod = *reinterpret_cast<const clap_event_param_mod_t*>(&header);
            log.event("param_mod", {{"offset", offset},
                                    {"param", static_cast<std::int64_t>(mod.param_id)},
                                    {"port", id_of(mod.port_index)},
                                    {"channel", id_of(mod.channel)},
                                    {"key", id_of(mod.key)},
                                    {"note_id", id_of(mod.note_id)},
                                    {"amount", mod.amount}});
            // A voice's own is only recorded.
            if (mod.param_id < param_slots && mod.note_id < 0 && mod.key < 0) {
                core_.set_modulation(mod.param_id, mod.amount);
            }
            break;
        }
        case CLAP_EVENT_TRANSPORT:
            record(*reinterpret_cast<const clap_event_transport_t*>(&header));
            break;
        case CLAP_EVENT_MIDI: {
            const auto& midi = *reinterpret_cast<const clap_event_midi_t*>(&header);
            log.event("midi", {{"offset", offset},
                               {"port", id_of(midi.port_index)},
                               {"status", id_of(midi.data[0])},
                               {"data1", id_of(midi.data[1])},
                               {"data2", id_of(midi.data[2])}});
            break;
        }
        default:
            break;
        }
    }

    // Does this to the plugin's own parameters, and tells the host, with the block
    // or flush that runs now.
    void edit(std::span<const ScriptedEdit> edits)
    {
        bool silent = false;
        for (const ScriptedEdit& each : edits) {
            if (each.kind == ScriptedEdit::Kind::value || each.kind == ScriptedEdit::Kind::silent) {
                core_.set_value(each.param, each.value);
            }
            if (each.kind == ScriptedEdit::Kind::silent) {
                silent = true;
            } else if (each.kind == ScriptedEdit::Kind::value) {
                clap_event_param_value_t event{};
                event.header = {sizeof event, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
                event.param_id = each.param;
                event.note_id = -1;
                event.port_index = -1;
                event.channel = -1;
                event.key = -1;
                event.value = each.value;
                out_events_->try_push(out_events_, &event.header);
            } else {
                clap_event_param_gesture_t event{};
                event.header = {sizeof event, 0, CLAP_CORE_EVENT_SPACE_ID,
                                static_cast<std::uint16_t>(each.kind == ScriptedEdit::Kind::begin
                                                               ? CLAP_EVENT_PARAM_GESTURE_BEGIN
                                                               : CLAP_EVENT_PARAM_GESTURE_END),
                                0};
                event.param_id = each.param;
                out_events_->try_push(out_events_, &event.header);
            }
        }
        if (silent) {
            // For the main thread to say.
            values_changed_.store(true);
            host_->request_callback(host_);
        }
    }

    // What its editor's user did since the last block or flush.
    void edit_if_asked()
    {
        if (editor_edits_.exchange(false)) {
            edit(drag_edits);
        }
    }

    // A new latency waits until the host activates the plugin again.
    void ask_for_latency()
    {
        if (core_.latency_is_stale()) {
            host_->request_restart(host_);
        }
    }

    // ---- audio -----------------------------------------------------------

    clap_process_status process(const clap_process_t& process)
    {
        core_.log().begin_block(process.frames_count);
        if (process.transport != nullptr) {
            record(*process.transport);
        }
        out_events_ = process.out_events;
        edit_if_asked();
        const clap_input_events_t* events = process.in_events;
        const std::uint32_t event_count = events->size(events);
        float** out = process.audio_outputs_count > 0 ? process.audio_outputs[0].data32 : nullptr;
        float** in = process.audio_inputs_count > 0 ? process.audio_inputs[0].data32 : nullptr;
        float** side = process.audio_inputs_count > 1 ? process.audio_inputs[1].data32 : nullptr;
        const bool stereo_out = out != nullptr && process.audio_outputs[0].channel_count >= 2;

        if (stereo_out && !plugin_spec.takes_audio_input) {
            for (std::uint32_t channel = 0; channel < 2; ++channel) {
                std::fill_n(out[channel], process.frames_count, 0.0f);
            }
        }

        std::uint32_t next_event = 0;
        std::uint32_t position = 0;
        while (position < process.frames_count) {
            while (next_event < event_count &&
                   events->get(events, next_event)->time <= position) {
                handle(*events->get(events, next_event++));
            }
            std::uint32_t end = process.frames_count;
            if (next_event < event_count) {
                end = std::min(end, events->get(events, next_event)->time);
            }
            if (stereo_out) {
                render(in, side, out, position, end - position);
                for (std::uint32_t n = 1; n < process.audio_outputs_count; ++n) {
                    core_.render_further(n - 1, out[0], out[1], process.audio_outputs[n].data32,
                                         position, end - position);
                }
            }
            position = end;
        }
        while (next_event < event_count) {
            handle(*events->get(events, next_event++));
        }
        end_notes(process.frames_count);
        core_.log().end_block();
        return CLAP_PROCESS_CONTINUE;
    }

    // How long a note goes on after it was let go, for its end to be reported (TEST-8).
    static std::int64_t release_frames()
    {
        const std::string frames = environment(release_env);
        return frames.empty() ? 0 : std::stoll(frames);
    }

    // Tells the host of the notes that are over with this block.
    void end_notes(std::uint32_t frames)
    {
        if (environment(release_env).empty()) {
            releasing_.clear();
            return;
        }
        for (Releasing& each : releasing_) {
            each.left -= frames;
            if (each.left <= 0) {
                clap_event_note_t event = each.note;
                event.header = {sizeof event, frames - 1, CLAP_CORE_EVENT_SPACE_ID,
                                CLAP_EVENT_NOTE_END, 0};
                out_events_->try_push(out_events_, &event.header);
            }
        }
        std::erase_if(releasing_, [](const Releasing& each) { return each.left <= 0; });
    }

    void render(float** in, float** side, float** out, std::uint32_t start, std::uint32_t count)
    {
        if (plugin_spec.takes_audio_input) {
            for (std::uint32_t channel = 0; channel < 2; ++channel) {
                if (in != nullptr) {
                    core_.render_effect(channel, in[channel] + start, out[channel] + start, count,
                                        side != nullptr ? side[channel] + start : nullptr);
                }
            }
        } else {
            core_.render_instrument(out[0] + start, out[1] + start, count);
        }
    }

    // ---- extensions ------------------------------------------------------

    static std::uint32_t param_count(const clap_plugin_t*)
    {
        return static_cast<std::uint32_t>(plugin_spec.param_ids.size());
    }

    static bool param_info(const clap_plugin_t*, std::uint32_t index, clap_param_info_t* info)
    {
        if (index >= plugin_spec.param_ids.size()) {
            return false;
        }
        const ParamSpec& spec = param_spec(plugin_spec.param_ids[index]);
        std::memset(info, 0, sizeof *info);
        info->id = spec.id;
        info->flags = CLAP_PARAM_IS_AUTOMATABLE;
        if (spec.hidden) {
            info->flags |= CLAP_PARAM_IS_HIDDEN;
        }
        if (spec.read_only) {
            info->flags |= CLAP_PARAM_IS_READONLY;
        }
        if (spec.steps > 0) {
            info->flags |= CLAP_PARAM_IS_STEPPED;
        } else {
            info->flags |= CLAP_PARAM_IS_MODULATABLE | CLAP_PARAM_IS_MODULATABLE_PER_NOTE_ID;
        }
        info->cookie = nullptr;
        copy_text(info->name, sizeof info->name, spec.name);
        info->module[0] = '\0';
        info->min_value = spec.min;
        info->max_value = spec.max;
        info->default_value = spec.default_value;
        return true;
    }

    static bool param_get_value(const clap_plugin_t* plugin, clap_id id, double* value)
    {
        if (!is_published(id)) {
            return false;
        }
        *value = self(plugin)->core_.value(id);
        return true;
    }

    static bool param_to_text(const clap_plugin_t*, clap_id id, double value, char* out,
                              std::uint32_t capacity)
    {
        if (!is_published(id)) {
            return false;
        }
        const ParamSpec& spec = param_spec(id);
        std::snprintf(out, capacity, spec.steps > 0 ? "%.0f %.*s" : "%.2f %.*s", value,
                      static_cast<int>(spec.unit.size()), spec.unit.data());
        return true;
    }

    static bool param_from_text(const clap_plugin_t*, clap_id id, const char* text, double* value)
    {
        if (!is_published(id)) {
            return false;
        }
        char* end = nullptr;
        const double parsed = std::strtod(text, &end);
        if (end == text) {
            return false;
        }
        *value = parsed;
        return true;
    }

    static void param_flush(const clap_plugin_t* plugin, const clap_input_events_t* in,
                            const clap_output_events_t* out)
    {
        ClapInstance* instance = self(plugin);
        instance->out_events_ = out;
        for (std::uint32_t i = 0; i < in->size(in); ++i) {
            instance->handle(*in->get(in, i));
        }
        instance->edit_if_asked();
        instance->core_.log().flush();
    }

    static bool is_published(clap_id id)
    {
        return std::find(plugin_spec.param_ids.begin(), plugin_spec.param_ids.end(), id) !=
               plugin_spec.param_ids.end();
    }

    static std::uint32_t audio_port_count(const clap_plugin_t*, bool is_input)
    {
        return is_input ? (plugin_spec.takes_audio_input ? 1u : 0u)
                              + (plugin_spec.takes_sidechain ? 1u : 0u)
                        : 1u + static_cast<std::uint32_t>(plugin_spec.further_outputs.size());
    }

    static bool audio_port_get(const clap_plugin_t*, std::uint32_t index, bool is_input,
                               clap_audio_port_info_t* info)
    {
        if (!is_input && index > 0 && index <= plugin_spec.further_outputs.size()) {
            const OutputSpec& output = plugin_spec.further_outputs[index - 1];
            info->id = 1 + index;
            copy_text(info->name, sizeof info->name, output.name);
            info->flags = 0;
            info->channel_count = output.channels;
            info->port_type = output.channels == 1 ? CLAP_PORT_MONO : CLAP_PORT_STEREO;
            info->in_place_pair = CLAP_INVALID_ID;
            return true;
        }
        if (is_input && index == 1 && plugin_spec.takes_sidechain) {
            info->id = 100;
            copy_text(info->name, sizeof info->name, "Sidechain");
            info->flags = 0;
            info->channel_count = 2;
            info->port_type = CLAP_PORT_STEREO;
            info->in_place_pair = CLAP_INVALID_ID;
            return true;
        }
        if (index != 0 || (is_input && !plugin_spec.takes_audio_input)) {
            return false;
        }
        info->id = is_input ? 0 : 1;
        copy_text(info->name, sizeof info->name, is_input ? "Input" : "Output");
        info->flags = CLAP_AUDIO_PORT_IS_MAIN;
        info->channel_count = 2;
        info->port_type = CLAP_PORT_STEREO;
        info->in_place_pair = CLAP_INVALID_ID;
        return true;
    }

    static std::uint32_t note_port_count(const clap_plugin_t*, bool is_input)
    {
        return is_input ? 1u : 0u;
    }

    static bool note_port_get(const clap_plugin_t*, std::uint32_t index, bool is_input,
                              clap_note_port_info_t* info)
    {
        if (index != 0 || !is_input) {
            return false;
        }
        info->id = 0;
        // With the environment variable EVENFLOW_TEST_PLUGIN_NOTES set to
        // "midi" it takes its notes only as MIDI messages, as some do, and with "mpe" as
        // MPE, where it says so.
        const bool mpe = environment("EVENFLOW_TEST_PLUGIN_NOTES") == "mpe";
        const bool midi_only = mpe || environment("EVENFLOW_TEST_PLUGIN_NOTES") == "midi";
        info->supported_dialects =
            CLAP_NOTE_DIALECT_MIDI | (mpe ? std::uint32_t{CLAP_NOTE_DIALECT_MIDI_MPE} : 0U);
        if (!midi_only) {
            info->supported_dialects |= CLAP_NOTE_DIALECT_CLAP;
        }
        info->preferred_dialect = midi_only ? CLAP_NOTE_DIALECT_MIDI : CLAP_NOTE_DIALECT_CLAP;
        copy_text(info->name, sizeof info->name, "Notes");
        return true;
    }

    // State: every parameter slot as a raw double.
    static bool state_save(const clap_plugin_t* plugin, const clap_ostream_t* stream)
    {
        const std::array<double, param_slots> values = self(plugin)->core_.values();
        const char* bytes = reinterpret_cast<const char*>(values.data());
        std::size_t remaining = sizeof values;
        while (remaining > 0) {
            const std::int64_t written = stream->write(stream, bytes, remaining);
            if (written <= 0) {
                return false;
            }
            bytes += written;
            remaining -= static_cast<std::size_t>(written);
        }
        // Then the padding, in pieces, if a test asked for any.
        const std::size_t padding = state_padding();
        std::string piece;
        for (std::size_t at = 0; at < padding;) {
            piece.clear();
            for (std::size_t n = 0; n < 4096 && at < padding; ++n, ++at) {
                piece.push_back(state_padding_byte(at));
            }
            if (stream->write(stream, piece.data(), piece.size())
                != static_cast<std::int64_t>(piece.size())) {
                return false;
            }
        }
        return true;
    }

    static bool state_load(const clap_plugin_t* plugin, const clap_istream_t* stream)
    {
        std::array<double, param_slots> values{};
        char* bytes = reinterpret_cast<char*>(values.data());
        std::size_t remaining = sizeof values;
        while (remaining > 0) {
            const std::int64_t read = stream->read(stream, bytes, remaining);
            if (read <= 0) {
                return false;
            }
            bytes += read;
            remaining -= static_cast<std::size_t>(read);
        }
        // Like many plugins, it takes the values as it reads them, before it
        // knows the rest is sound: a state it refuses may leave it changed.
        self(plugin)->core_.set_values(values);
        self(plugin)->ask_for_latency();
        // The padding must be there whole, and as it was made.
        const std::size_t padding = state_padding();
        std::vector<char> piece(4096);
        for (std::size_t at = 0; at < padding;) {
            const std::size_t want = std::min(piece.size(), padding - at);
            const std::int64_t read = stream->read(stream, piece.data(), want);
            if (read <= 0) {
                return false;
            }
            for (std::int64_t n = 0; n < read; ++n, ++at) {
                if (piece[static_cast<std::size_t>(n)] != state_padding_byte(at)) {
                    return false;
                }
            }
        }
        return true;
    }

    // ---- presets -----------------------------------------------------------

    // One in the plugin has its gain as its key; a file has it as its text.
    bool load_preset(std::uint32_t kind, const char* location, const char* key)
    {
        std::string text = key != nullptr ? key : "";
        if (kind == CLAP_PRESET_DISCOVERY_LOCATION_FILE) {
            std::ifstream in{std::filesystem::path(reinterpret_cast<const char8_t*>(location))};
            if (!(in >> text)) {
                return false;
            }
        }
        std::array<double, param_slots> values = core_.values();
        values[param_gain] = std::strtod(text.c_str(), nullptr);
        core_.set_values(values);
        return true;
    }

    // ---- the editor --------------------------------------------------------

    template <typename T>
    const T* host_extension(const char* id) const
    {
        return static_cast<const T*>(host_->get_extension(host_, id));
    }

    bool open_editor()
    {
        editor_.restart();
        const auto* const timers = host_extension<clap_host_timer_support_t>(CLAP_EXT_TIMER_SUPPORT);
        if (timers == nullptr || !timers->register_timer(host_, editor_timer_ms, &timer_)) {
            return false;
        }
#ifndef _WIN32
        // A file it watches, as a plugin with a display connection of its own does.
        const auto* const files = host_extension<clap_host_posix_fd_support_t>(CLAP_EXT_POSIX_FD_SUPPORT);
        if (files == nullptr || ::pipe(pipe_) != 0
            || !files->register_fd(host_, pipe_[0], CLAP_POSIX_FD_READ)) {
            return false;
        }
        const char byte = 'x';
        return ::write(pipe_[1], &byte, 1) == 1;
#else
        return true;
#endif
    }
    void close_editor()
    {
        (void)host_extension<clap_host_timer_support_t>(CLAP_EXT_TIMER_SUPPORT)
            ->unregister_timer(host_, timer_);
#ifndef _WIN32
        (void)host_extension<clap_host_posix_fd_support_t>(CLAP_EXT_POSIX_FD_SUPPORT)
            ->unregister_fd(host_, pipe_[0]);
        ::close(pipe_[0]);
        ::close(pipe_[1]);
#endif
        editor_.record("close");
    }

    void on_timer(clap_id timer)
    {
        if (timer != timer_) {
            editor_.record("wrong_timer");
            return;
        }
        const auto* const gui = host_extension<clap_host_gui_t>(CLAP_EXT_GUI);
        switch (editor_.next_step()) {
        case TestEditor::Step::edits: {
            editor_edits_.store(true);
            const auto* const params = host_extension<clap_host_params_t>(CLAP_EXT_PARAMS);
            params->request_flush(host_);
            break;
        }
        case TestEditor::Step::grow:
            if (gui->request_resize(host_, grown_editor_size.width, grown_editor_size.height)) {
                editor_.set_size(grown_editor_size);
            }
            break;
        case TestEditor::Step::close:
            // As one does whose user closed its window.
            gui->closed(host_, false);
            break;
        case TestEditor::Step::none:
            break;
        }
    }

    static const void* editor_extension(const char* id)
    {
        static const clap_plugin_gui_t gui = {
            [](const clap_plugin_t*, const char*, bool floating) {
                return floating == TestEditor::can("floating");
            },
            [](const clap_plugin_t*, const char**, bool*) { return false; },
            [](const clap_plugin_t* plugin, const char*, bool) {
                return self(plugin)->open_editor();
            },
            [](const clap_plugin_t* plugin) { self(plugin)->close_editor(); },
            [](const clap_plugin_t*, double) { return false; },
            [](const clap_plugin_t* plugin, std::uint32_t* width, std::uint32_t* height) {
                const EditorSize size = self(plugin)->editor_.size();
                *width = size.width;
                *height = size.height;
                return true;
            },
            [](const clap_plugin_t*) { return TestEditor::can("resizable"); },
            [](const clap_plugin_t*, clap_gui_resize_hints_t*) { return false; },
            [](const clap_plugin_t*, std::uint32_t* width, std::uint32_t* height) {
                const EditorSize fits = TestEditor::fit({*width, *height});
                *width = fits.width;
                *height = fits.height;
                return true;
            },
            [](const clap_plugin_t* plugin, std::uint32_t width, std::uint32_t height) {
                self(plugin)->editor_.set_size({width, height});
                return true;
            },
            [](const clap_plugin_t* plugin, const clap_window_t* window) {
                self(plugin)->editor_.record("open", window_number(*window));
                return true;
            },
            [](const clap_plugin_t* plugin, const clap_window_t* window) {
                self(plugin)->editor_.record("transient", window_number(*window));
                return true;
            },
            [](const clap_plugin_t* plugin, const char*) { self(plugin)->editor_.record("title"); },
            [](const clap_plugin_t* plugin) {
                self(plugin)->editor_.record("shown");
                return true;
            },
            [](const clap_plugin_t* plugin) {
                self(plugin)->editor_.record("hidden");
                return true;
            }};
        static const clap_plugin_timer_support_t timers = {
            [](const clap_plugin_t* plugin, clap_id timer) { self(plugin)->on_timer(timer); }};
        if (std::strcmp(id, CLAP_EXT_GUI) == 0) {
            return &gui;
        }
        if (std::strcmp(id, CLAP_EXT_TIMER_SUPPORT) == 0) {
            return &timers;
        }
#ifndef _WIN32
        static const clap_plugin_posix_fd_support_t files = {
            [](const clap_plugin_t* plugin, int file, clap_posix_fd_flags_t flags) {
                char byte = 0;
                if ((flags & CLAP_POSIX_FD_READ) != 0 && ::read(file, &byte, 1) == 1) {
                    self(plugin)->editor_.record("file");
                }
            }};
        if (std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT) == 0) {
            return &files;
        }
#endif
        return nullptr;
    }

    static std::int64_t window_number(const clap_window_t& window)
    {
#if defined(_WIN32) || defined(__APPLE__)
        return static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(window.ptr));
#else
        return static_cast<std::int64_t>(window.x11);
#endif
    }

    static const void* extension(const char* id)
    {
        static const clap_plugin_params_t params = {param_count, param_info, param_get_value,
                                                    param_to_text, param_from_text, param_flush};
        static const clap_plugin_audio_ports_t audio_ports = {audio_port_count, audio_port_get};
        static const clap_plugin_note_ports_t note_ports = {note_port_count, note_port_get};
        static const clap_plugin_state_t state = {state_save, state_load};
        static const clap_plugin_latency_t latency = {
            [](const clap_plugin_t* plugin) { return self(plugin)->core_.latency(); }};
        static const clap_plugin_render_t render = {
            [](const clap_plugin_t*) { return false; },
            [](const clap_plugin_t* plugin, clap_plugin_render_mode mode) {
                if (mode == CLAP_RENDER_OFFLINE) {
                    self(plugin)->core_.log().event("offline", {});
                }
                return true;
            }};
        if (std::strcmp(id, CLAP_EXT_PARAMS) == 0) {
            return &params;
        }
        if (std::strcmp(id, CLAP_EXT_RENDER) == 0) {
            return &render;
        }
        if ((plugin_kind == Kind::latent_effect || plugin_kind == Kind::sidechain)
            && std::strcmp(id, CLAP_EXT_LATENCY) == 0) {
            return &latency;
        }
        if (std::strcmp(id, CLAP_EXT_AUDIO_PORTS) == 0) {
            return &audio_ports;
        }
        if (std::strcmp(id, CLAP_EXT_NOTE_PORTS) == 0) {
            return &note_ports;
        }
        static const clap_plugin_preset_load_t preset_load = {
            [](const clap_plugin_t* plugin, std::uint32_t kind, const char* location,
               const char* key) { return self(plugin)->load_preset(kind, location, key); }};
        if (std::strcmp(id, CLAP_EXT_PRESET_LOAD) == 0 && !environment(presets_env).empty()) {
            return &preset_load;
        }
        if (std::strcmp(id, CLAP_EXT_STATE) == 0 && environment(no_state_env).empty()) {
            return &state;
        }
        return TestEditor::offered() ? editor_extension(id) : nullptr;
    }

    clap_plugin_t plugin_{};
    PluginCore core_;
    const clap_host_t* host_;
    struct Releasing {
        clap_event_note_t note{};
        std::int64_t left = 0;
    };
    std::vector<Releasing> releasing_;
    const clap_output_events_t* out_events_ = nullptr; // of the block or flush that runs
    std::atomic<bool> values_changed_{false};
    std::atomic<bool> editor_edits_{false};
    TestEditor editor_{plugin_spec.clap_id};
    clap_id timer_ = CLAP_INVALID_ID;
#ifndef _WIN32
    int pipe_[2] = {-1, -1};
#endif
};

// ---- entry point ---------------------------------------------------------

std::uint32_t factory_count(const clap_plugin_factory_t*)
{
    return 1;
}

const clap_plugin_descriptor_t* factory_descriptor(const clap_plugin_factory_t*,
                                                   std::uint32_t index)
{
    return index == 0 ? &descriptor : nullptr;
}

const clap_plugin_t* factory_create(const clap_plugin_factory_t*, const clap_host_t* host,
                                    const char* plugin_id)
{
    if (plugin_id == nullptr || std::strcmp(plugin_id, descriptor.id) != 0) {
        return nullptr;
    }
    return (new ClapInstance(host))->plugin();
}

const clap_plugin_factory_t factory = {factory_count, factory_descriptor, factory_create};

// The value of an environment variable, or nothing if it is not set.
[[maybe_unused]] std::optional<std::string> environment_value(const char* name)
{
#ifdef _WIN32
    char* owned = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&owned, &length, name) != 0 || owned == nullptr) {
        return std::nullopt;
    }
    std::string value{owned};
    std::free(owned);
    return value;
#else
    const char* value = std::getenv(name);
    if (value == nullptr) {
        return std::nullopt;
    }
    return std::string{value};
#endif
}

// The crash plugin can also fail while a host only scans it (PLG-2): with the
// environment variable EVENFLOW_TEST_PLUGIN_SCAN_BEHAVIOUR set to "crash" it
// aborts when its library is initialised, and with "hang" it never returns.
// Before it hangs it creates the file named by EVENFLOW_TEST_PLUGIN_SCAN_STARTED,
// if that is set, so a test can wait for the hang to have begun.
void misbehave_when_scanned()
{
    if constexpr (plugin_kind == Kind::crash) {
        const std::optional<std::string> behaviour =
            environment_value("EVENFLOW_TEST_PLUGIN_SCAN_BEHAVIOUR");
        if (!behaviour) {
            return;
        }
        if (*behaviour == "crash") {
            std::abort();
        }
        if (*behaviour == "hang") {
            if (const auto started = environment_value("EVENFLOW_TEST_PLUGIN_SCAN_STARTED")) {
                std::ofstream{*started} << "hanging";
            }
            for (;;) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        }
    }
}

// ---- presets (BRW-9) --------------------------------------------------------

// With the environment variable EVENFLOW_TEST_PLUGIN_PRESETS the plugin offers one preset within
// itself, "Inside", and those that end in .testpreset in the folder that it names. The crash
// plugin crashes as it is asked for them.
using Receiver = clap_preset_discovery_metadata_receiver_t;

bool preset_metadata(const clap_preset_discovery_provider_t*, [[maybe_unused]] std::uint32_t kind,
                     const char*, [[maybe_unused]] const Receiver* receiver)
{
    if constexpr (plugin_kind == Kind::crash) {
        std::abort();
    } else {
        const bool inside = kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN;
        if (receiver->begin_preset(receiver, inside ? "Inside" : "", inside ? "-6.5" : nullptr)
            && inside) {
            const clap_universal_plugin_id_t id{"clap", descriptor.id};
            receiver->add_plugin_id(receiver, &id);
            receiver->add_creator(receiver, "Somebody");
            receiver->add_feature(receiver, "warm");
        }
        return true;
    }
}

const clap_preset_discovery_provider_descriptor_t provider_descriptor = {
    CLAP_VERSION, "org.evenflow.test.presets", "Test presets", "Evenflow"};

const clap_preset_discovery_provider_t* create_provider(
    const clap_preset_discovery_factory_t*, const clap_preset_discovery_indexer_t* indexer,
    const char*)
{
    static clap_preset_discovery_provider_t provider;
    provider = {&provider_descriptor,
                const_cast<clap_preset_discovery_indexer_t*>(indexer),
                [](const clap_preset_discovery_provider_t* self) {
                    const auto* const with =
                        static_cast<const clap_preset_discovery_indexer_t*>(self->provider_data);
                    const std::string folder = environment(presets_env);
                    const clap_preset_discovery_filetype_t type{"Test", nullptr, "testpreset"};
                    const clap_preset_discovery_location_t inside{
                        CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT, "Inside",
                        CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr};
                    const clap_preset_discovery_location_t files{
                        CLAP_PRESET_DISCOVERY_IS_USER_CONTENT, "Files",
                        CLAP_PRESET_DISCOVERY_LOCATION_FILE, folder.c_str()};
                    return with->declare_filetype(with, &type)
                           && with->declare_location(with, &inside)
                           && with->declare_location(with, &files);
                },
                [](const clap_preset_discovery_provider_t*) {},
                preset_metadata,
                [](const clap_preset_discovery_provider_t*, const char*) -> const void* {
                    return nullptr;
                }};
    return &provider;
}

const clap_preset_discovery_factory_t preset_factory = {
    [](const clap_preset_discovery_factory_t*) { return std::uint32_t{1}; },
    [](const clap_preset_discovery_factory_t*, std::uint32_t) { return &provider_descriptor; },
    create_provider};

bool entry_init(const char*)
{
    misbehave_when_scanned();
    return true;
}
void entry_deinit() {}
const void* entry_get_factory(const char* factory_id)
{
    if (std::strcmp(factory_id, CLAP_PRESET_DISCOVERY_FACTORY_ID) == 0
        && !environment(presets_env).empty()) {
        return &preset_factory;
    }
    return std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_ID) == 0 ? &factory : nullptr;
}

}  // namespace
}  // namespace evenflow::test_plugins

extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry = {
    CLAP_VERSION, evenflow::test_plugins::entry_init, evenflow::test_plugins::entry_deinit,
    evenflow::test_plugins::entry_get_factory};
