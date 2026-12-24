// SPDX-License-Identifier: AGPL-3.0-or-later

// The JACK client, checked from the outside with the JACK API. These tests
// need a running JACK server and skip without one (as in CI). Under PipeWire,
// run them with its libjack: `pw-jack ctest --preset debug -L jack`.

#include <evenflow/app/jack_backend.hpp>
#include <evenflow/app/jack_client.hpp>
#include <evenflow/engine/audio_callback.hpp>

#include <catch2/catch_test_macros.hpp>

#include <jack/jack.h>
#include <jack/midiport.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <set>
#include <string>
#include <thread>

namespace {

using evenflow::app::JackClient;
using evenflow::app::JackClientOptions;
using evenflow::app::JackError;
using evenflow::engine::AudioBlock;
using evenflow::engine::AudioCallback;
using evenflow::engine::AudioFormat;

// Writes a constant to every output and counts what happens to it.
class ConstantCallback final : public AudioCallback {
public:
    explicit ConstantCallback(float value) : value_(value) {}

    void prepare(const AudioFormat& format) override
    {
        prepared_format = format;
        prepared = true;
    }

    void process(const AudioBlock& block) noexcept override
    {
        if (released.load()) {
            processed_after_release.store(true);
        }
        max_block_frames_seen.store(std::max(max_block_frames_seen.load(), block.frames));
        for (float* output : block.outputs) {
            std::fill_n(output, block.frames, value_);
        }
        blocks.fetch_add(1);
    }

    void release() noexcept override { released.store(true); }

    AudioFormat prepared_format{};
    bool prepared = false;
    std::atomic<bool> released{false};
    std::atomic<bool> processed_after_release{false};
    std::atomic<std::uint32_t> max_block_frames_seen{0};
    std::atomic<int> blocks{0};

private:
    float value_;
};

std::string unique_name(const std::string& prefix)
{
    return prefix + "-" + std::to_string(getpid());
}

// A second, plain JACK client that looks at the graph and listens to one port.
class Probe {
public:
    Probe() : client_(jack_client_open(unique_name("evenflow-probe").c_str(), JackNoStartServer,
                                       nullptr))
    {
    }
    ~Probe()
    {
        if (client_ != nullptr) {
            jack_client_close(client_);
        }
    }
    Probe(const Probe&) = delete;
    Probe& operator=(const Probe&) = delete;

    [[nodiscard]] bool server_reachable() const { return client_ != nullptr; }
    [[nodiscard]] jack_client_t* client() const { return client_; }

    // Names of every port whose name starts with "<client_name>:", once they
    // equal `expected` or two seconds have passed. (Under PipeWire, another
    // client's view of the graph catches up asynchronously.)
    [[nodiscard]] std::set<std::string> ports_of(const std::string& client_name,
                                                 const std::set<std::string>& expected) const
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        for (;;) {
            std::set<std::string> names;
            const char** ports =
                jack_get_ports(client_, ("^" + client_name + ":").c_str(), nullptr, 0);
            if (ports != nullptr) {
                for (const char** port = ports; *port != nullptr; ++port) {
                    names.insert(*port);
                }
                jack_free(static_cast<void*>(ports));
            }
            if (names == expected || std::chrono::steady_clock::now() > deadline) {
                return names;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    // Connects the MIDI port `source` to a MIDI input of the probe and returns
    // the (frame in the period, note) of every note-on heard in about half a
    // second, in the order they came.
    std::vector<std::pair<std::uint32_t, std::uint8_t>> listen_to_midi(const std::string& source)
    {
        midi_input_ =
            jack_port_register(client_, "midi in", JACK_DEFAULT_MIDI_TYPE, JackPortIsInput, 0);
        REQUIRE(midi_input_ != nullptr);
        REQUIRE(jack_set_process_callback(client_, &Probe::process_midi, this) == 0);
        REQUIRE(jack_activate(client_) == 0);
        REQUIRE(jack_connect(client_, source.c_str(), jack_port_name(midi_input_)) == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        jack_deactivate(client_);
        return heard_notes_;
    }

    // Connects a MIDI output of the probe to the port `destination` and sends,
    // for about half a second, every period: pitch 60 at frame 5, active sensing
    // and a clock at frame 6 and pitch 61 at the last frame.
    void send_midi_to(const std::string& destination)
    {
        midi_output_ =
            jack_port_register(client_, "midi out", JACK_DEFAULT_MIDI_TYPE, JackPortIsOutput, 0);
        REQUIRE(midi_output_ != nullptr);
        REQUIRE(jack_set_process_callback(client_, &Probe::send_midi, this) == 0);
        REQUIRE(jack_activate(client_) == 0);
        REQUIRE(jack_connect(client_, jack_port_name(midi_output_), destination.c_str()) == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        jack_deactivate(client_);
    }

    // Connects `source` to an input of the probe and returns the latest
    // sample heard there, waiting up to two seconds for a non-zero one.
    float listen_to(const std::string& source)
    {
        input_ = jack_port_register(client_, "in", JACK_DEFAULT_AUDIO_TYPE, JackPortIsInput, 0);
        REQUIRE(input_ != nullptr);
        REQUIRE(jack_set_process_callback(client_, &Probe::process, this) == 0);
        REQUIRE(jack_activate(client_) == 0);
        REQUIRE(jack_connect(client_, source.c_str(), jack_port_name(input_)) == 0);

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (heard_.load() == 0.0f && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        const float heard = heard_.load();
        jack_deactivate(client_);
        return heard;
    }

private:
    static int process(jack_nframes_t frames, void* arg)
    {
        auto& self = *static_cast<Probe*>(arg);
        const auto* samples = static_cast<const float*>(jack_port_get_buffer(self.input_, frames));
        if (frames > 0) {
            self.heard_.store(samples[frames - 1]);
        }
        return 0;
    }

    static int process_midi(jack_nframes_t frames, void* arg)
    {
        auto& self = *static_cast<Probe*>(arg);
        void* buffer = jack_port_get_buffer(self.midi_input_, frames);
        const jack_nframes_t count = jack_midi_get_event_count(buffer);
        for (jack_nframes_t n = 0; n < count; ++n) {
            jack_midi_event_t event;
            if (jack_midi_event_get(&event, buffer, n) == 0 && event.size == 3
                && (event.buffer[0] & 0xF0U) == 0x90U && self.heard_notes_.size() < 1000) {
                self.heard_notes_.emplace_back(event.time, event.buffer[1]);
            } else if (event.size == 1 && self.heard_notes_.size() < 1000) {
                self.heard_notes_.emplace_back(event.time, event.buffer[0]);
            }
        }
        return 0;
    }

    static int send_midi(jack_nframes_t frames, void* arg)
    {
        auto& self = *static_cast<Probe*>(arg);
        void* buffer = jack_port_get_buffer(self.midi_output_, frames);
        jack_midi_clear_buffer(buffer);
        if (frames > 8) {
            const std::array<jack_midi_data_t, 3> first{0x90, 60, 100};
            const std::array<jack_midi_data_t, 1> sensing{0xFE};
            const std::array<jack_midi_data_t, 1> clock{0xF8};
            const std::array<jack_midi_data_t, 3> last{0x90, 61, 100};
            jack_midi_event_write(buffer, 5, first.data(), first.size());
            jack_midi_event_write(buffer, 6, sensing.data(), sensing.size());
            jack_midi_event_write(buffer, 6, clock.data(), clock.size());
            jack_midi_event_write(buffer, frames - 1, last.data(), last.size());
        }
        return 0;
    }

    jack_client_t* client_;
    jack_port_t* midi_output_ = nullptr;
    jack_port_t* input_ = nullptr;
    jack_port_t* midi_input_ = nullptr;
    std::vector<std::pair<std::uint32_t, std::uint8_t>> heard_notes_{};
    std::atomic<float> heard_{0.0f};
};

} // namespace

TEST_CASE("The JACK client appears in the graph with named ports", "[app][jack][IO-1][IO-6]")
{
    Probe probe;
    if (!probe.server_reachable()) {
        SKIP("No JACK server is reachable");
    }

    const std::string name = unique_name("evenflow-test");
    ConstantCallback callback(0.25f);
    // PipeWire may change it at any moment, for another program.
    const std::uint32_t frames_before = jack_get_buffer_size(probe.client());
    {
        const JackClient client(callback, JackClientOptions{.client_name = name,
                                                            .input_names = {"In 1"},
                                                            .output_names = {"Main L", "Main R"},
                                                            .midi_output_names = {"Notes"},
                                                            .midi_input_names = {"Keys"}});
        CHECK(client.name() == name);

        // Prepared with the server's format and the channels asked for.
        REQUIRE(callback.prepared);
        CHECK(callback.prepared_format.sample_rate
              == static_cast<double>(jack_get_sample_rate(probe.client())));
        const std::uint32_t frames_now = jack_get_buffer_size(probe.client());
        CHECK((callback.prepared_format.max_block_frames == frames_before
               || callback.prepared_format.max_block_frames == frames_now));
        CHECK(callback.prepared_format.input_channels == 1);
        CHECK(callback.prepared_format.output_channels == 2);
        CHECK(client.format().output_channels == 2);
        CHECK(callback.prepared_format.midi_output_ports == 1);
        CHECK(callback.prepared_format.midi_input_ports == 1);

        // Its ports carry the channel names, with the right directions.
        const std::set<std::string> expected{name + ":In 1", name + ":Main L", name + ":Main R",
                                             name + ":Notes", name + ":Keys"};
        CHECK(probe.ports_of(name, expected) == expected);
        jack_port_t* main_left = jack_port_by_name(probe.client(), (name + ":Main L").c_str());
        jack_port_t* in_1 = jack_port_by_name(probe.client(), (name + ":In 1").c_str());
        REQUIRE(main_left != nullptr);
        REQUIRE(in_1 != nullptr);
        CHECK((jack_port_flags(main_left) & JackPortIsOutput) != 0);
        CHECK((jack_port_flags(in_1) & JackPortIsInput) != 0);
        CHECK(std::string(jack_port_type(main_left)) == JACK_DEFAULT_AUDIO_TYPE);
        jack_port_t* notes = jack_port_by_name(probe.client(), (name + ":Notes").c_str());
        REQUIRE(notes != nullptr);
        CHECK((jack_port_flags(notes) & JackPortIsOutput) != 0);
        CHECK(std::string(jack_port_type(notes)) == JACK_DEFAULT_MIDI_TYPE);
        jack_port_t* keys = jack_port_by_name(probe.client(), (name + ":Keys").c_str());
        REQUIRE(keys != nullptr);
        CHECK((jack_port_flags(keys) & JackPortIsInput) != 0);
        CHECK(std::string(jack_port_type(keys)) == JACK_DEFAULT_MIDI_TYPE);

        // What the callback writes reaches another client through its port.
        CHECK(probe.listen_to(name + ":Main R") == 0.25f);
        CHECK(callback.blocks.load() > 0);
        CHECK(callback.max_block_frames_seen.load() <= callback.prepared_format.max_block_frames);
        CHECK_FALSE(callback.released.load());
    }

    // Closing it stops processing, removes its ports and releases the callback.
    CHECK(callback.released.load());
    CHECK_FALSE(callback.processed_after_release.load());
    CHECK(probe.ports_of(name, {}).empty());
}

namespace {

// A JACK client with an audio input that plays what it gets `frames` later,
// as a sound card does.
class SlowInput {
public:
    explicit SlowInput(jack_nframes_t frames)
        : frames_(frames),
          client_(jack_client_open(unique_name("evenflow-slow").c_str(), JackNoStartServer, nullptr))
    {
        REQUIRE(client_ != nullptr);
        port_ = jack_port_register(client_, "in", JACK_DEFAULT_AUDIO_TYPE,
                                   JackPortIsInput | JackPortIsTerminal, 0);
        REQUIRE(port_ != nullptr);
        REQUIRE(jack_set_process_callback(client_, [](jack_nframes_t, void*) { return 0; }, nullptr)
                == 0);
        REQUIRE(jack_set_latency_callback(client_, &SlowInput::tell, this) == 0);
        REQUIRE(jack_activate(client_) == 0);
    }
    ~SlowInput() { jack_client_close(client_); }
    SlowInput(const SlowInput&) = delete;
    SlowInput& operator=(const SlowInput&) = delete;
    SlowInput(SlowInput&&) = delete;
    SlowInput& operator=(SlowInput&&) = delete;

    void connect(const std::string& source)
    {
        REQUIRE(jack_connect(client_, source.c_str(), jack_port_name(port_)) == 0);
        jack_recompute_total_latencies(client_);
    }

private:
    static void tell(jack_latency_callback_mode_t mode, void* arg)
    {
        auto& self = *static_cast<SlowInput*>(arg);
        if (mode == JackPlaybackLatency) {
            jack_latency_range_t range{self.frames_, self.frames_};
            jack_port_set_latency_range(self.port_, mode, &range);
        }
    }

    jack_nframes_t frames_;
    jack_client_t* client_;
    jack_port_t* port_ = nullptr;
};

} // namespace

TEST_CASE("The JACK client tells the longest latency of what its outputs play into",
          "[app][jack][LAT-3]")
{
    if (!Probe().server_reachable()) {
        SKIP("No JACK server is reachable");
    }
    const std::string name = unique_name("evenflow-test");
    ConstantCallback callback(0.0f);
    const JackClient client(
        callback, JackClientOptions{.client_name = name, .output_names = {"Main L", "Main R"}});
    CHECK(client.output_latency_frames() == 0);

    SlowInput slow(3000);
    SlowInput slower(4321);
    slow.connect(name + ":Main L");
    slower.connect(name + ":Main R");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    // PipeWire may give other values, far higher ones too, before it settles.
    while (client.output_latency_frames() != 4321 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(client.output_latency_frames() == 4321);
}

namespace {

// A JACK client with an audio output whose sound came in `frames` ago, as a sound card's
// did.
class SlowOutput {
public:
    explicit SlowOutput(jack_nframes_t frames)
        : frames_(frames),
          client_(jack_client_open(unique_name("evenflow-slow").c_str(), JackNoStartServer, nullptr))
    {
        REQUIRE(client_ != nullptr);
        port_ = jack_port_register(client_, "out", JACK_DEFAULT_AUDIO_TYPE,
                                   JackPortIsOutput | JackPortIsTerminal, 0);
        REQUIRE(port_ != nullptr);
        REQUIRE(jack_set_process_callback(client_, [](jack_nframes_t, void*) { return 0; }, nullptr)
                == 0);
        REQUIRE(jack_set_latency_callback(client_, &SlowOutput::tell, this) == 0);
        REQUIRE(jack_activate(client_) == 0);
    }
    ~SlowOutput() { jack_client_close(client_); }
    SlowOutput(const SlowOutput&) = delete;
    SlowOutput& operator=(const SlowOutput&) = delete;
    SlowOutput(SlowOutput&&) = delete;
    SlowOutput& operator=(SlowOutput&&) = delete;

    void connect(const std::string& destination)
    {
        REQUIRE(jack_connect(client_, jack_port_name(port_), destination.c_str()) == 0);
        jack_recompute_total_latencies(client_);
    }

private:
    static void tell(jack_latency_callback_mode_t mode, void* arg)
    {
        auto& self = *static_cast<SlowOutput*>(arg);
        if (mode == JackCaptureLatency) {
            jack_latency_range_t range{self.frames_, self.frames_};
            jack_port_set_latency_range(self.port_, mode, &range);
        }
    }

    jack_nframes_t frames_;
    jack_client_t* client_;
    jack_port_t* port_ = nullptr;
};

} // namespace

TEST_CASE("The JACK client tells how late each of its inputs is", "[app][jack][LAT-6]")
{
    if (!Probe().server_reachable()) {
        SKIP("No JACK server is reachable");
    }
    const std::string name = unique_name("evenflow-test");
    ConstantCallback callback(0.0f);
    const JackClient client(
        callback, JackClientOptions{.client_name = name, .input_names = {"In 1", "In 2"}});
    CHECK(client.input_latency_frames(0) == 0);

    SlowOutput slow(1234);
    slow.connect(name + ":In 2");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (client.input_latency_frames(1) != 1234 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(client.input_latency_frames(1) == 1234);
    CHECK(client.input_latency_frames(0) == 0);
    CHECK(client.input_latency_frames(2) == 0);
}

namespace {

// Sends a note-on for pitch 60 on the first MIDI port, at frame 5 of every
// block, a clock at frame 6, and a note-on for pitch 61 at the block's last frame.
class NoteCallback final : public AudioCallback {
public:
    void prepare(const AudioFormat&) override {}

    void process(const AudioBlock& block) noexcept override
    {
        for (float* output : block.outputs) {
            std::fill_n(output, block.frames, 0.0f);
        }
        for (evenflow::engine::MidiBuffer* port : block.midi_outputs) {
            port->clear();
        }
        if (!block.midi_outputs.empty() && block.frames > 8) {
            block.midi_outputs[0]->push(5, evenflow::engine::MidiMessage::note_on(0, 60, 100));
            block.midi_outputs[0]->push(6, evenflow::engine::MidiMessage::clock());
            block.midi_outputs[0]->push(block.frames - 1,
                                        evenflow::engine::MidiMessage::note_on(0, 61, 100));
        }
    }
    void release() noexcept override {}
};

} // namespace

TEST_CASE("MIDI notes and clocks reach a JACK MIDI port at their frames",
          "[app][jack][SYNC-1][SYNC-6][TRK-12]")
{
    Probe probe;
    if (!probe.server_reachable()) {
        SKIP("No JACK server is reachable");
    }
    const std::string name = unique_name("evenflow-test");
    NoteCallback callback;
    const JackClient client(callback, JackClientOptions{.client_name = name,
                                                        .input_names = {},
                                                        .output_names = {"Main L", "Main R"},
                                                        .midi_output_names = {"Notes"}});
    const auto heard = probe.listen_to_midi(name + ":Notes");
    REQUIRE(heard.size() >= 3);
    // Each period carries all three, in order, at the frames asked for, and the
    // clock is one byte long.
    CHECK(heard[0] == std::pair<std::uint32_t, std::uint8_t>{5, 60});
    CHECK(heard[1] == std::pair<std::uint32_t, std::uint8_t>{6, 0xF8});
    CHECK(heard[2].second == 61);
    CHECK(heard[2].first == jack_get_buffer_size(probe.client()) - 1);
}

namespace {

// Notes down what comes in on the first MIDI input port.
class ListeningCallback final : public AudioCallback {
public:
    void prepare(const AudioFormat&) override {}
    void process(const AudioBlock& block) noexcept override
    {
        for (float* output : block.outputs) {
            std::fill_n(output, block.frames, 0.0f);
        }
        for (const evenflow::engine::MidiBuffer* port : block.midi_inputs) {
            for (const evenflow::engine::MidiEvent& event : port->events()) {
                if (count.load() < heard.size()) {
                    heard[count.load()] = event;
                    count.fetch_add(1);
                }
            }
        }
    }
    void release() noexcept override {}

    std::array<evenflow::engine::MidiEvent, 64> heard{};
    std::atomic<std::size_t> count{0};
};

} // namespace

TEST_CASE("MIDI from a JACK MIDI port reaches the engine at its frames",
          "[app][jack][SYNC-6][SYNC-10][TRK-10]")
{
    Probe probe;
    if (!probe.server_reachable()) {
        SKIP("No JACK server is reachable");
    }
    const std::string name = unique_name("evenflow-test");
    ListeningCallback callback;
    const JackClient client(callback, JackClientOptions{.client_name = name,
                                                        .input_names = {},
                                                        .output_names = {"Main L", "Main R"},
                                                        .midi_input_names = {"Keys"}});
    probe.send_midi_to(name + ":Keys");
    REQUIRE(callback.count.load() >= 3);
    // Each period brings the notes and the clock between them, in order, and not
    // the active sensing at the same frame.
    CHECK(callback.heard[0].frame == 5);
    CHECK(callback.heard[0].message == evenflow::engine::MidiMessage::note_on(0, 60, 100));
    CHECK(callback.heard[1].frame == 6);
    CHECK(callback.heard[1].message == evenflow::engine::MidiMessage::clock());
    CHECK(callback.heard[2].frame == jack_get_buffer_size(probe.client()) - 1);
    CHECK(callback.heard[2].message == evenflow::engine::MidiMessage::note_on(0, 61, 100));
}

TEST_CASE("Without a JACK server, opening the client fails with no_server", "[app][jack][IO-1]")
{
    {
        const Probe probe;
        if (probe.server_reachable()) {
            SKIP("A JACK server is running");
        }
    }

    ConstantCallback callback(0.0f);
    JackClientOptions options;
    options.client_name = unique_name("evenflow-test");
    try {
        const JackClient client(callback, options);
        FAIL("The client opened without a server");
    } catch (const JackError& error) {
        CHECK(error.reason() == JackError::Reason::no_server);
    }
    CHECK_FALSE(callback.prepared);
}

TEST_CASE("Duplicate port names are refused", "[app][jack][IO-6]")
{
    const Probe probe;
    if (!probe.server_reachable()) {
        SKIP("No JACK server is reachable");
    }

    ConstantCallback callback(0.0f);
    JackClientOptions options;
    options.client_name = unique_name("evenflow-test");
    options.output_names = {"Main L", "Main L"};
    try {
        const JackClient client(callback, options);
        FAIL("Two ports with one name were registered");
    } catch (const JackError& error) {
        CHECK(error.reason() == JackError::Reason::ports);
    }
    CHECK_FALSE(callback.prepared);
}

TEST_CASE("The JACK candidate names its ports after the user's channels", "[app][jack][IO-1][IO-4]")
{
    const Probe probe;
    ConstantCallback callback(0.0f);
    evenflow::app::AudioSettings settings;
    REQUIRE(settings.outputs.rename_channel(0, "Cue L"));
    REQUIRE(settings.outputs.rename_channel(1, "Cue R"));
    const std::string name = unique_name("evenflow-test");
    const auto candidate = evenflow::app::jack_candidate(name);
    CHECK(candidate.name == "JACK");

    if (!probe.server_reachable()) {
        // Without a server (as in CI) the candidate fails with a reason, so the
        // session moves on to ALSA, and the callback is left alone.
        CHECK_THROWS(candidate.open(callback, settings));
        CHECK_FALSE(callback.prepared);
        return;
    }
    const auto backend = candidate.open(callback, settings);
    REQUIRE(backend);
    CHECK(callback.prepared);
    const std::set<std::string> expected = {name + ":Cue L", name + ":Cue R", name + ":In 1",
                                            name + ":In 2", name + ":MIDI Out", name + ":MIDI In"};
    CHECK(probe.ports_of(name, expected) == expected);
}
