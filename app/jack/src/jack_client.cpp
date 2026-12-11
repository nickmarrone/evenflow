// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/jack_client.hpp>

#include <jack/jack.h>
#include <jack/midiport.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <utility>

namespace evenflow::app {

JackError::JackError(Reason reason, const std::string& message)
    : std::runtime_error(message), reason_(reason)
{
}

namespace {

struct CloseClient {
    void operator()(jack_client_t* client) const noexcept { jack_client_close(client); }
};

// Closing the client leaves the graph and takes its ports with it.
using ClientHandle = std::unique_ptr<jack_client_t, CloseClient>;

} // namespace

struct JackClient::Impl {
    Impl(engine::AudioCallback& callback_, const JackClientOptions& options);
    ~Impl();
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

    // JACK's process callback, on its real-time thread (RT-1).
    // TODO(#88): mark with EVENFLOW_REALTIME.
    static int process(jack_nframes_t frames, void* arg) noexcept;
    // JACK reports an xrun (RT-4).
    static int xrun(void* arg) noexcept;

    void register_ports(const std::vector<std::string>& names, unsigned long flags,
                        std::vector<jack_port_t*>& ports, const char* type = JACK_DEFAULT_AUDIO_TYPE);

    engine::AudioCallback& callback;
    engine::PerformanceMonitor* monitor = nullptr;
    // Declared first among the JACK state so that a constructor that throws
    // after opening the client still closes it.
    ClientHandle client;
    std::string name;
    engine::AudioFormat format;
    std::vector<jack_port_t*> input_ports;
    std::vector<jack_port_t*> output_ports;
    // Channel pointers handed to the callback, allocated once here so the
    // process callback only fills them in.
    std::vector<const float*> inputs;
    std::vector<float*> outputs;
    // The MIDI output ports and, for each, the buffer the callback fills; the
    // pointers are what the callback is handed. All allocated here.
    std::vector<jack_port_t*> midi_ports;
    std::vector<void*> midi_out; // the ports' buffers in the period being processed
    std::vector<engine::MidiBuffer> midi_buffers;
    std::vector<engine::MidiBuffer*> midi_pointers;
    bool active = false;
};

JackClient::Impl::Impl(engine::AudioCallback& callback_, const JackClientOptions& options)
    : callback(callback_), monitor(options.monitor)
{
    jack_status_t status{};
    // Never start a server: under PipeWire one is always there, and without
    // one the app falls back to another device.
    client.reset(jack_client_open(options.client_name.c_str(), JackNoStartServer, &status));
    if (client == nullptr) {
        if ((status & JackServerFailed) != 0) {
            throw JackError(JackError::Reason::no_server, "No JACK server is running");
        }
        throw JackError(JackError::Reason::client,
                        "The JACK server refused the client (status "
                            + std::to_string(static_cast<int>(status)) + ")");
    }
    name = jack_get_client_name(client.get());

    register_ports(options.input_names, JackPortIsInput, input_ports);
    register_ports(options.output_names, JackPortIsOutput, output_ports);
    register_ports(options.midi_output_names, JackPortIsOutput, midi_ports,
                   JACK_DEFAULT_MIDI_TYPE);
    inputs.resize(input_ports.size());
    outputs.resize(output_ports.size());
    midi_out.resize(midi_ports.size());
    midi_buffers.assign(midi_ports.size(), engine::MidiBuffer());
    for (engine::MidiBuffer& buffer : midi_buffers) {
        midi_pointers.push_back(&buffer);
    }

    format = engine::AudioFormat{
        .sample_rate = static_cast<double>(jack_get_sample_rate(client.get())),
        .max_block_frames = jack_get_buffer_size(client.get()),
        .input_channels = static_cast<std::uint32_t>(input_ports.size()),
        .output_channels = static_cast<std::uint32_t>(output_ports.size()),
        .midi_output_ports = static_cast<std::uint32_t>(midi_ports.size()),
    };

    if (jack_set_process_callback(client.get(), &Impl::process, this) != 0) {
        throw JackError(JackError::Reason::client, "Could not set the JACK process callback");
    }
    if (jack_set_xrun_callback(client.get(), &Impl::xrun, this) != 0) {
        throw JackError(JackError::Reason::client, "Could not set the JACK xrun callback");
    }
    callback.prepare(format);
    if (jack_activate(client.get()) != 0) {
        callback.release();
        throw JackError(JackError::Reason::activation, "The JACK server would not activate the client");
    }
    active = true;
}

void JackClient::Impl::register_ports(const std::vector<std::string>& names, unsigned long flags,
                                      std::vector<jack_port_t*>& ports, const char* type)
{
    for (const auto& port_name : names) {
        jack_port_t* port = jack_port_register(client.get(), port_name.c_str(), type, flags, 0);
        if (port == nullptr) {
            throw JackError(JackError::Reason::ports,
                            "Could not register the JACK port \"" + port_name + "\"");
        }
        ports.push_back(port);
    }
}

JackClient::Impl::~Impl()
{
    if (!active) {
        return;
    }
    // Returns once the process callback has finished and will not run again.
    jack_deactivate(client.get());
    client.reset();
    callback.release();
}

int JackClient::Impl::process(jack_nframes_t frames, void* arg) noexcept
{
    auto& self = *static_cast<Impl*>(arg);

    // JACK may run longer periods than it announced at start (its buffer size
    // can change while running), so hand the engine at most the frames it was
    // prepared for at a time.
    const std::uint32_t block_capacity = std::max<std::uint32_t>(self.format.max_block_frames, 1);
    // The MIDI ports' buffers in this period, empty until the engine's events
    // are written into them below (SYNC-6).
    std::vector<void*>& midi_out = self.midi_out;
    for (std::size_t m = 0; m < self.midi_ports.size(); ++m) {
        midi_out[m] = jack_port_get_buffer(self.midi_ports[m], frames);
        jack_midi_clear_buffer(midi_out[m]);
    }
    for (std::uint32_t offset = 0; offset < frames;) {
        const std::uint32_t block_frames = std::min(block_capacity, frames - offset);
        for (std::size_t i = 0; i < self.input_ports.size(); ++i) {
            self.inputs[i] =
                static_cast<const float*>(jack_port_get_buffer(self.input_ports[i], frames)) + offset;
        }
        for (std::size_t o = 0; o < self.output_ports.size(); ++o) {
            self.outputs[o] =
                static_cast<float*>(jack_port_get_buffer(self.output_ports[o], frames)) + offset;
        }
        self.callback.process(engine::AudioBlock{.inputs = self.inputs,
                                                 .outputs = self.outputs,
                                                 .frames = block_frames,
                                                 .midi_outputs = self.midi_pointers});
        // Each event leaves at its frame of the period: the sub-block's offset
        // plus its frame in the block. JACK wants them in time order, which
        // sub-blocks and the buffers keep.
        for (std::size_t m = 0; m < self.midi_ports.size(); ++m) {
            for (const engine::MidiEvent& event : self.midi_buffers[m].events()) {
                const auto bytes = std::array<jack_midi_data_t, 3>{
                    event.message.status, event.message.data1, event.message.data2};
                jack_midi_event_write(midi_out[m], offset + event.frame, bytes.data(),
                                      event.message.size());
            }
        }
        offset += block_frames;
    }
    return 0;
}

int JackClient::Impl::xrun(void* arg) noexcept
{
    auto& self = *static_cast<Impl*>(arg);
    if (self.monitor != nullptr) {
        self.monitor->report_xrun();
    }
    return 0;
}

JackClient::JackClient(engine::AudioCallback& callback, const JackClientOptions& options)
    : impl_(std::make_unique<Impl>(callback, options))
{
}

JackClient::~JackClient() = default;

const std::string& JackClient::name() const noexcept
{
    return impl_->name;
}

const engine::AudioFormat& JackClient::format() const noexcept
{
    return impl_->format;
}

} // namespace evenflow::app
