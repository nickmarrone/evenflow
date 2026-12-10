// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/jack_client.hpp>

#include <jack/jack.h>

#include <algorithm>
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
                        std::vector<jack_port_t*>& ports);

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
    inputs.resize(input_ports.size());
    outputs.resize(output_ports.size());

    format = engine::AudioFormat{
        .sample_rate = static_cast<double>(jack_get_sample_rate(client.get())),
        .max_block_frames = jack_get_buffer_size(client.get()),
        .input_channels = static_cast<std::uint32_t>(input_ports.size()),
        .output_channels = static_cast<std::uint32_t>(output_ports.size()),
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
                                      std::vector<jack_port_t*>& ports)
{
    for (const auto& port_name : names) {
        jack_port_t* port =
            jack_port_register(client.get(), port_name.c_str(), JACK_DEFAULT_AUDIO_TYPE, flags, 0);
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
        self.callback.process(engine::AudioBlock{
            .inputs = self.inputs, .outputs = self.outputs, .frames = block_frames});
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
