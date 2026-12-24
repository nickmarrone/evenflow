// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/performance_monitor.hpp>

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace evenflow::app {

// Why a JackClient could not be opened.
class JackError : public std::runtime_error {
public:
    enum class Reason {
        no_server,  // no JACK server is reachable (Evenflow never starts one)
        client,     // the server refused the client
        ports,      // a port could not be registered, e.g. a duplicate name
        activation, // the server would not start processing the client
    };

    JackError(Reason reason, const std::string& message);

    [[nodiscard]] Reason reason() const noexcept { return reason_; }

private:
    Reason reason_;
};

struct JackClientOptions {
    // The name the client asks for in the JACK graph. If another client
    // already has it, JACK picks a unique variant: see JackClient::name().
    std::string client_name = "Evenflow";
    // One audio port per channel, named after it (IO-4, IO-6).
    std::vector<std::string> input_names = {};
    std::vector<std::string> output_names = {"Main L", "Main R"};
    // One JACK MIDI output port for each name (TRK-12, SYNC-6): the engine's
    // MIDI buffers become the port's events, each at its frame in the period.
    std::vector<std::string> midi_output_names = {};
    // One JACK MIDI input port for each name (TRK-10, SYNC-6): what arrives on
    // it reaches the engine one buffer later, at its frame.
    std::vector<std::string> midi_input_names = {};
    // Where to count the xruns JACK reports (RT-4); the callback's own
    // overruns are counted by the engine. Must outlive the client.
    engine::PerformanceMonitor* monitor = nullptr;
};

// Evenflow's client in the JACK graph (IO-1, IO-6): one audio port per named
// channel, and an AudioCallback driven from JACK's real-time thread. Talks to
// libjack directly rather than through JUCE (ADR 0011), and never uses JUCE.
//
// Not copyable or movable; the callback must outlive it.
class JackClient {
public:
    // Connects to a running JACK server (never starts one), registers the
    // ports, prepares `callback` with the server's sample rate and buffer size,
    // and starts processing. Throws JackError on failure, leaving the callback
    // unprepared.
    JackClient(engine::AudioCallback& callback, const JackClientOptions& options);

    // Stops processing (waiting for a block in progress to finish), leaves the
    // graph, then releases the callback. No process() call follows.
    ~JackClient();

    JackClient(const JackClient&) = delete;
    JackClient& operator=(const JackClient&) = delete;
    JackClient(JackClient&&) = delete;
    JackClient& operator=(JackClient&&) = delete;

    // The client's name in the JACK graph; its ports are "<name>:<channel>".
    [[nodiscard]] const std::string& name() const noexcept;

    // The format the callback was prepared with.
    [[nodiscard]] const engine::AudioFormat& format() const noexcept;

    // How long after it was written a frame is heard, in frames, as JACK knows
    // it from what the audio outputs are connected to (LAT-3): the longest of
    // them, 0 while none is connected. Not for the audio thread.
    [[nodiscard]] std::uint32_t output_latency_frames() const noexcept;
    // How old what comes in on the input port is by the time the callback gets it, by the
    // longest of what is connected to it (LAT-6). 0 for a port there is not.
    [[nodiscard]] std::uint32_t input_latency_frames(std::size_t port) const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace evenflow::app
