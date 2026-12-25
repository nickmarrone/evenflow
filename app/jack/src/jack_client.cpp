// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/jack_client.hpp>

#include <jack/jack.h>
#include <jack/midiport.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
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
    // Not marked with EVENFLOW_REALTIME, as it calls libjack; the engine's callback is.
    static int process(jack_nframes_t frames, void* arg) noexcept;
    // JACK reports an xrun (RT-4).
    static int xrun(void* arg) noexcept;
    // Whether periods went by without this client, going by JACK's own clock: PipeWire says
    // nothing of the first ones that a client misses.
    void find_missed(jack_nframes_t frames) noexcept;

    static void read_midi(void* port, std::uint32_t offset, std::uint32_t frames,
                          engine::MidiBuffer& buffer) noexcept;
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
    std::vector<jack_port_t*> midi_output_ports;
    std::vector<void*> midi_out; // the ports' buffers in the period being processed
    std::vector<engine::MidiBuffer> midi_outputs;
    std::vector<engine::MidiBuffer*> midi_output_pointers;
    // The same for the MIDI input ports, whose buffers the callback reads.
    std::vector<jack_port_t*> midi_input_ports;
    std::vector<engine::MidiBuffer> midi_inputs;
    std::vector<const engine::MidiBuffer*> midi_input_pointers;
    // Where the next period starts on JACK's clock, once one was processed, and the xruns
    // that were known then.
    std::optional<jack_nframes_t> next_period;
    std::uint64_t known_xruns = 0;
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
    register_ports(options.midi_output_names, JackPortIsOutput, midi_output_ports,
                   JACK_DEFAULT_MIDI_TYPE);
    register_ports(options.midi_input_names, JackPortIsInput, midi_input_ports,
                   JACK_DEFAULT_MIDI_TYPE);
    inputs.resize(input_ports.size());
    outputs.resize(output_ports.size());
    midi_out.resize(midi_output_ports.size());
    midi_outputs.assign(midi_output_ports.size(), engine::MidiBuffer());
    for (engine::MidiBuffer& buffer : midi_outputs) {
        midi_output_pointers.push_back(&buffer);
    }
    midi_inputs.assign(midi_input_ports.size(), engine::MidiBuffer());
    for (const engine::MidiBuffer& buffer : midi_inputs) {
        midi_input_pointers.push_back(&buffer);
    }

    format = engine::AudioFormat{
        .sample_rate = static_cast<double>(jack_get_sample_rate(client.get())),
        .max_block_frames = jack_get_buffer_size(client.get()),
        .input_channels = static_cast<std::uint32_t>(input_ports.size()),
        .output_channels = static_cast<std::uint32_t>(output_ports.size()),
        .midi_output_ports = static_cast<std::uint32_t>(midi_output_ports.size()),
        .midi_input_ports = static_cast<std::uint32_t>(midi_input_ports.size()),
        .realtime = true,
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
    // A workaround, to be removed once PipeWire has the fault fixed and the versions without
    // the fix are no longer about: its libjack (seen in 1.6.2 and in master of 2026-12-22) can
    // hang for good in jack_deactivate() if another client that is linked to this one leaves
    // at that moment. Without links that cannot happen, and each of these calls waits until
    // what the server sent before has been dealt with. It takes about 0.1 ms a port, and only
    // here.
    for (const auto* const ports :
         {&input_ports, &output_ports, &midi_input_ports, &midi_output_ports}) {
        for (jack_port_t* const port : *ports) {
            jack_port_disconnect(client.get(), port);
        }
    }
    // Returns once the process callback has finished and will not run again.
    jack_deactivate(client.get());
    client.reset();
    callback.release();
}

// The messages of a MIDI input port's period that belong to the sub-block of
// `frames` frames at `offset`, at their frames in it. JACK gives a period the
// messages that arrived in the one before, each at the frame it arrived on
// there, which is the engine's one buffer of delay (SYNC-6). Of the system
// messages, only those of a clock source (SYNC-10) have a use.
void JackClient::Impl::read_midi(void* port, std::uint32_t offset, std::uint32_t frames,
                                 engine::MidiBuffer& buffer) noexcept
{
    buffer.clear();
    const std::uint32_t count = jack_midi_get_event_count(port);
    for (std::uint32_t n = 0; n < count; ++n) {
        jack_midi_event_t event;
        if (jack_midi_event_get(&event, port, n) != 0 || event.time < offset
            || event.time - offset >= frames) {
            continue;
        }
        if (event.size == 0 || event.size > 3 || event.buffer[0] < 0x80) {
            continue;
        }
        const engine::MidiMessage message{
            .status = event.buffer[0],
            .data1 = event.size > 1 ? event.buffer[1] : std::uint8_t{0},
            .data2 = event.size > 2 ? event.buffer[2] : std::uint8_t{0}};
        if (message.is_channel_message() || message.is_clock_message()) {
            buffer.push(event.time - offset, message);
        }
    }
}

void JackClient::Impl::find_missed(jack_nframes_t frames) noexcept
{
    if (monitor == nullptr) {
        return;
    }
    const jack_nframes_t start = jack_last_frame_time(client.get());
    // The clock goes round. A step back, or one of more than a minute, is another device's.
    const jack_nframes_t gap = next_period ? start - *next_period : 0;
    if (gap > 0 && static_cast<double>(gap) < 60.0 * format.sample_rate
        && monitor->xruns() == known_xruns) {
        monitor->report_xrun();
    }
    known_xruns = monitor->xruns();
    next_period = start + frames;
}

int JackClient::Impl::process(jack_nframes_t frames, void* arg) noexcept
{
    auto& self = *static_cast<Impl*>(arg);
    self.find_missed(frames);

    // JACK may run longer periods than it announced at start (its buffer size
    // can change while running), so hand the engine at most the frames it was
    // prepared for at a time.
    const std::uint32_t block_capacity = std::max<std::uint32_t>(self.format.max_block_frames, 1);
    // The MIDI ports' buffers in this period, empty until the engine's events
    // are written into them below (SYNC-6).
    std::vector<void*>& midi_out = self.midi_out;
    for (std::size_t m = 0; m < self.midi_output_ports.size(); ++m) {
        midi_out[m] = jack_port_get_buffer(self.midi_output_ports[m], frames);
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
        for (std::size_t m = 0; m < self.midi_input_ports.size(); ++m) {
            read_midi(jack_port_get_buffer(self.midi_input_ports[m], frames), offset, block_frames,
                      self.midi_inputs[m]);
        }
        self.callback.process(engine::AudioBlock{.inputs = self.inputs,
                                                 .outputs = self.outputs,
                                                 .frames = block_frames,
                                                 .midi_outputs = self.midi_output_pointers,
                                                 .midi_inputs = self.midi_input_pointers});
        // Each event leaves at its frame of the period: the sub-block's offset
        // plus its frame in the block. JACK wants them in time order, which
        // sub-blocks and the buffers keep.
        for (std::size_t m = 0; m < self.midi_output_ports.size(); ++m) {
            for (const engine::MidiEvent& event : self.midi_outputs[m].events()) {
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

std::uint32_t JackClient::input_latency_frames(std::size_t port) const noexcept
{
    if (port >= impl_->input_ports.size()) {
        return 0;
    }
    jack_latency_range_t range{};
    jack_port_get_latency_range(impl_->input_ports[port], JackCaptureLatency, &range);
    return range.max;
}

std::uint32_t JackClient::output_latency_frames() const noexcept
{
    std::uint32_t frames = 0;
    for (jack_port_t* port : impl_->output_ports) {
        jack_latency_range_t range{};
        jack_port_get_latency_range(port, JackPlaybackLatency, &range);
        frames = std::max<std::uint32_t>(frames, range.max);
    }
    return frames;
}

} // namespace evenflow::app
