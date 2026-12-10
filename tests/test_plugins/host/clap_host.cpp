// SPDX-License-Identifier: AGPL-3.0-or-later

#include "host/clap_host.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace evenflow::test_plugins {

namespace {

clap_event_header_t header(std::uint32_t time, std::uint16_t type, std::uint32_t size)
{
    clap_event_header_t result{};
    result.size = size;
    result.time = time;
    result.space_id = CLAP_CORE_EVENT_SPACE_ID;
    result.type = type;
    result.flags = 0;
    return result;
}

clap_event_note_t note_event(std::uint16_t type, std::uint32_t time, std::int32_t note_id,
                             std::int16_t key, double velocity, std::int16_t channel,
                             std::int16_t port)
{
    clap_event_note_t event{};
    event.header = header(time, type, sizeof event);
    event.note_id = note_id;
    event.port_index = port;
    event.channel = channel;
    event.key = key;
    event.velocity = velocity;
    return event;
}

const clap_event_header_t* header_of(const ClapEvent& event)
{
    return std::visit([](const auto& alternative) { return &alternative.header; }, event);
}

struct InputEvents
{
    const std::vector<ClapEvent>* events;

    static std::uint32_t size(const clap_input_events_t* list)
    {
        const auto* self = static_cast<const InputEvents*>(list->ctx);
        return static_cast<std::uint32_t>(self->events->size());
    }
    static const clap_event_header_t* get(const clap_input_events_t* list, std::uint32_t index)
    {
        const auto* self = static_cast<const InputEvents*>(list->ctx);
        return header_of((*self->events)[index]);
    }
};

bool discard_output_event(const clap_output_events_t*, const clap_event_header_t*)
{
    return true;
}

const void* no_extension(const clap_host_t*, const char*)
{
    return nullptr;
}
void ignore_request(const clap_host_t*) {}

}  // namespace

ClapEvent clap_note_on(std::uint32_t time, std::int32_t note_id, std::int16_t key, double velocity,
                       std::int16_t channel, std::int16_t port)
{
    return note_event(CLAP_EVENT_NOTE_ON, time, note_id, key, velocity, channel, port);
}

ClapEvent clap_note_off(std::uint32_t time, std::int32_t note_id, std::int16_t key,
                        double velocity, std::int16_t channel, std::int16_t port)
{
    return note_event(CLAP_EVENT_NOTE_OFF, time, note_id, key, velocity, channel, port);
}

ClapEvent clap_note_choke(std::uint32_t time, std::int32_t note_id, std::int16_t key,
                          std::int16_t channel, std::int16_t port)
{
    return note_event(CLAP_EVENT_NOTE_CHOKE, time, note_id, key, 0.0, channel, port);
}

ClapEvent clap_note_expression(std::uint32_t time, std::int32_t expression_id,
                               std::int32_t note_id, std::int16_t key, double value,
                               std::int16_t channel, std::int16_t port)
{
    clap_event_note_expression_t event{};
    event.header = header(time, CLAP_EVENT_NOTE_EXPRESSION, sizeof event);
    event.expression_id = expression_id;
    event.note_id = note_id;
    event.port_index = port;
    event.channel = channel;
    event.key = key;
    event.value = value;
    return event;
}

ClapEvent clap_param_value(std::uint32_t time, clap_id param, double value, std::int32_t note_id,
                           std::int16_t key, std::int16_t channel, std::int16_t port)
{
    clap_event_param_value_t event{};
    event.header = header(time, CLAP_EVENT_PARAM_VALUE, sizeof event);
    event.param_id = param;
    event.cookie = nullptr;
    event.note_id = note_id;
    event.port_index = port;
    event.channel = channel;
    event.key = key;
    event.value = value;
    return event;
}

ClapEvent clap_param_mod(std::uint32_t time, clap_id param, double amount, std::int32_t note_id,
                         std::int16_t key, std::int16_t channel, std::int16_t port)
{
    clap_event_param_mod_t event{};
    event.header = header(time, CLAP_EVENT_PARAM_MOD, sizeof event);
    event.param_id = param;
    event.cookie = nullptr;
    event.note_id = note_id;
    event.port_index = port;
    event.channel = channel;
    event.key = key;
    event.amount = amount;
    return event;
}

ClapEvent clap_midi(std::uint32_t time, std::uint8_t status, std::uint8_t data1,
                    std::uint8_t data2, std::uint16_t port)
{
    clap_event_midi_t event{};
    event.header = header(time, CLAP_EVENT_MIDI, sizeof event);
    event.port_index = port;
    event.data[0] = status;
    event.data[1] = data1;
    event.data[2] = data2;
    return event;
}

struct ClapPlugin::Library
{
    explicit Library(const std::filesystem::path& binary)
    {
        const std::string path = binary.string();
#ifdef _WIN32
        handle = static_cast<void*>(LoadLibraryA(path.c_str()));
#else
        handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
        if (handle == nullptr) {
            throw std::runtime_error("cannot load " + path);
        }
#ifdef _WIN32
        void* symbol = reinterpret_cast<void*>(
            GetProcAddress(static_cast<HMODULE>(handle), "clap_entry"));
#else
        void* symbol = dlsym(handle, "clap_entry");
#endif
        entry = static_cast<const clap_plugin_entry_t*>(symbol);
        if (entry == nullptr || !clap_version_is_compatible(entry->clap_version) ||
            !entry->init(path.c_str())) {
            close();
            throw std::runtime_error(path + " has no usable clap_entry");
        }
    }

    ~Library()
    {
        entry->deinit();
        close();
    }

    void close()
    {
#ifdef _WIN32
        FreeLibrary(static_cast<HMODULE>(handle));
#else
        dlclose(handle);
#endif
    }

    void* handle = nullptr;
    const clap_plugin_entry_t* entry = nullptr;
};

ClapPlugin::ClapPlugin(const std::filesystem::path& binary, std::string_view plugin_id)
    : library_(std::make_unique<Library>(binary))
{
    host_.clap_version = CLAP_VERSION;
    host_.name = "Evenflow test host";
    host_.vendor = "Evenflow";
    host_.url = "";
    host_.version = "0";
    host_.get_extension = no_extension;
    host_.request_restart = ignore_request;
    host_.request_process = ignore_request;
    host_.request_callback = ignore_request;

    const auto* factory = static_cast<const clap_plugin_factory_t*>(
        library_->entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    if (factory == nullptr || factory->get_plugin_count(factory) == 0) {
        throw std::runtime_error("no CLAP plugin factory in " + binary.string());
    }
    const clap_plugin_descriptor_t* chosen = nullptr;
    for (std::uint32_t i = 0; i < factory->get_plugin_count(factory); ++i) {
        const auto* candidate = factory->get_plugin_descriptor(factory, i);
        if (plugin_id.empty() || plugin_id == candidate->id) {
            chosen = candidate;
            break;
        }
    }
    if (chosen == nullptr) {
        throw std::runtime_error("no plugin " + std::string{plugin_id} + " in " + binary.string());
    }
    plugin_ = factory->create_plugin(factory, &host_, chosen->id);
    if (plugin_ == nullptr || !plugin_->init(plugin_)) {
        throw std::runtime_error(std::string{"cannot create "} + chosen->id);
    }
    params_ = static_cast<const clap_plugin_params_t*>(
        plugin_->get_extension(plugin_, CLAP_EXT_PARAMS));
    if (const auto* ports = static_cast<const clap_plugin_audio_ports_t*>(
            plugin_->get_extension(plugin_, CLAP_EXT_AUDIO_PORTS))) {
        audio_inputs_ = ports->count(plugin_, true);
    }
}

ClapPlugin::~ClapPlugin()
{
    if (plugin_ != nullptr) {
        stop();
        plugin_->destroy(plugin_);
    }
}

const clap_plugin_descriptor_t& ClapPlugin::descriptor() const
{
    return *plugin_->desc;
}

std::vector<clap_param_info_t> ClapPlugin::params() const
{
    std::vector<clap_param_info_t> result;
    if (params_ == nullptr) {
        return result;
    }
    for (std::uint32_t i = 0; i < params_->count(plugin_); ++i) {
        clap_param_info_t info{};
        if (params_->get_info(plugin_, i, &info)) {
            result.push_back(info);
        }
    }
    return result;
}

double ClapPlugin::param_value(clap_id param) const
{
    double value = 0.0;
    if (params_ == nullptr || !params_->get_value(plugin_, param, &value)) {
        throw std::runtime_error("no such parameter");
    }
    return value;
}

void ClapPlugin::start(double sample_rate, std::uint32_t max_frames)
{
    for (auto& channel : input_) {
        channel.assign(max_frames, 0.0f);
    }
    for (auto& channel : output_) {
        channel.assign(max_frames, 0.0f);
    }
    if (!plugin_->activate(plugin_, sample_rate, 1, max_frames) ||
        !plugin_->start_processing(plugin_)) {
        throw std::runtime_error("the plugin refused to start");
    }
    started_ = true;
}

void ClapPlugin::stop()
{
    if (started_) {
        plugin_->stop_processing(plugin_);
        plugin_->deactivate(plugin_);
        started_ = false;
    }
}

clap_process_status ClapPlugin::process(std::uint32_t frames, const std::vector<ClapEvent>& events)
{
    if (!started_ || frames > output_[0].size()) {
        throw std::runtime_error("process() needs start() and at most max_frames frames");
    }
    float* in_channels[2] = {input_[0].data(), input_[1].data()};
    float* out_channels[2] = {output_[0].data(), output_[1].data()};
    std::fill(output_[0].begin(), output_[0].end(), 0.0f);
    std::fill(output_[1].begin(), output_[1].end(), 0.0f);

    clap_audio_buffer_t in_buffer{};
    in_buffer.data32 = in_channels;
    in_buffer.channel_count = 2;
    clap_audio_buffer_t out_buffer{};
    out_buffer.data32 = out_channels;
    out_buffer.channel_count = 2;

    InputEvents input_events{&events};
    clap_input_events_t in_list{&input_events, InputEvents::size, InputEvents::get};
    clap_output_events_t out_list{nullptr, discard_output_event};

    clap_process_t data{};
    data.steady_time = -1;
    data.frames_count = frames;
    data.transport = nullptr;
    data.audio_inputs = audio_inputs_ > 0 ? &in_buffer : nullptr;
    data.audio_outputs = &out_buffer;
    data.audio_inputs_count = audio_inputs_;
    data.audio_outputs_count = 1;
    data.in_events = &in_list;
    data.out_events = &out_list;
    return plugin_->process(plugin_, &data);
}

void ClapPlugin::flush(const std::vector<ClapEvent>& events)
{
    InputEvents input_events{&events};
    clap_input_events_t in_list{&input_events, InputEvents::size, InputEvents::get};
    clap_output_events_t out_list{nullptr, discard_output_event};
    params_->flush(plugin_, &in_list, &out_list);
}

}  // namespace evenflow::test_plugins
