// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The VCV Rack test harness (TEST-3): Evenflow's own JACK client and a
// headless VCV Rack, run on a private PipeWire daemon of their own, so that
// nothing touches the user's audio session, their audio hardware or their Rack
// folder. Linux only; every piece throws Unavailable where what it needs is
// missing, and the tests skip on that.
//
// What isolates the run:
//  - PrivatePipeWire starts a PipeWire daemon with a runtime folder of its own
//    and a configuration with a dummy driver and nothing else: no ALSA, no
//    session manager, no device. Everything the test starts is pointed at it by
//    its environment, and the test process is too, while the daemon lives.
//    Before any client of ours starts, the graph it reaches is checked to be
//    empty of ports, and any client of ours is checked against hardware ports,
//    so a connection to the user's session aborts the run.
//  - RackProcess gives Rack a fresh temporary user folder, a temporary HOME and
//    an ALSA configuration without devices, and refuses any other user folder.
//
// The fixed patches are in tests/vcv/. dc_loopback.json loops Rack's audio
// inputs through Fundamental's 8vert (level 1 on channel 3, 0.5 on channel 4),
// so a voltage sent to Rack's audio channel 3 or 4 comes back on the same
// channel of Rack's audio output, scaled, only if Rack ran it. The scenarios'
// patches are described in vcv_scenarios_test.cpp.

#include "../support/private_pipewire.hpp"
#include "../support/processes.hpp"

#include <evenflow/app/jack_client.hpp>
#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/engine.hpp>

#include <jack/jack.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::test::vcv {

using support::ChildProcess;
using support::HarnessError;
using support::TempFolder;
using support::Unavailable;
using support::wait_until;
using support::Pace;

// A look at the JACK graph from a plain client of its own.
class GraphProbe {
public:
    // Throws Unavailable if no server can be reached.
    GraphProbe();
    ~GraphProbe();
    GraphProbe(const GraphProbe&) = delete;
    GraphProbe& operator=(const GraphProbe&) = delete;

    [[nodiscard]] jack_client_t* client() const noexcept { return client_; }
    // Every port in the graph, except the probe's own.
    [[nodiscard]] std::set<std::string> ports() const;
    // Ports of hardware (JackPortIsPhysical).
    [[nodiscard]] std::set<std::string> physical_ports() const;
    // The names of the ports `port` is connected to.
    [[nodiscard]] std::set<std::string> connections(const std::string& port) const;
    // The client names of every port in the graph, except the probe's.
    [[nodiscard]] std::set<std::string> clients() const;

private:
    jack_client_t* client_ = nullptr;
};

// A private PipeWire daemon for the suite, and the environment that points
// clients at it.
class PrivatePipeWire {
public:
    // Throws Unavailable if pipewire, pw-jack or PipeWire's libjack is not
    // there, HarnessError if the graph is not empty or has hardware ports.
    explicit PrivatePipeWire(Pace pace = Pace::real_time);
    ~PrivatePipeWire();
    PrivatePipeWire(const PrivatePipeWire&) = delete;
    PrivatePipeWire& operator=(const PrivatePipeWire&) = delete;

    // The environment variables that make a client use this daemon.
    [[nodiscard]] const std::vector<std::string>& client_environment() const noexcept
    {
        return daemon_->client_environment();
    }
    [[nodiscard]] const std::filesystem::path& runtime_folder() const noexcept
    {
        return daemon_->runtime_folder();
    }
    [[nodiscard]] GraphProbe& probe() noexcept { return *probe_; }
    [[nodiscard]] const std::filesystem::path& pw_jack() const noexcept { return daemon_->pw_jack(); }

    // Throws HarnessError if any port of hardware is in the graph.
    void require_no_hardware() const;

private:
    std::vector<std::pair<std::string, std::optional<std::string>>> saved_environment_;
    std::unique_ptr<support::PipeWireDaemon> daemon_;
    std::unique_ptr<GraphProbe> probe_;
};

// Where Rack is: EVENFLOW_RACK_DIR in the environment, then the folder given
// to CMake (EVENFLOW_VCV_RACK_DIR), then ~/bin/Rack2Free. Throws Unavailable.
[[nodiscard]] std::filesystem::path find_rack_folder();

// The folder Rack would use for a user who gave none (XDG_DATA_HOME/Rack2 or
// ~/.local/share/Rack2), and a stand-in for its state that changes if anything
// in it is added, removed, resized or touched: a hash of a listing with
// modification times. "absent" if there is no such folder.
[[nodiscard]] std::filesystem::path users_rack_folder();
[[nodiscard]] std::string fingerprint_of(const std::filesystem::path& folder);

// Throws HarnessError unless `folder` is a folder this harness made for Rack
// (a TempFolder under the temporary folder, named for Rack) and is none of the
// user's own Rack folders.
void require_fresh_rack_folder(const std::filesystem::path& folder);

// A headless Rack with a fixed patch, on the private daemon.
class RackProcess {
public:
    RackProcess(const PrivatePipeWire& daemon, const std::filesystem::path& rack_folder,
                const std::filesystem::path& patch);
    ~RackProcess();
    RackProcess(const RackProcess&) = delete;
    RackProcess& operator=(const RackProcess&) = delete;

    [[nodiscard]] ChildProcess& process() noexcept { return *process_; }
    [[nodiscard]] const std::filesystem::path& user_folder() const noexcept { return user_; }
    // Closes Rack's standard input, which a headless Rack takes as the end, and
    // waits for it to exit by itself (true), else kills it by the id held
    // (false).
    [[nodiscard]] bool stop(std::chrono::milliseconds timeout = std::chrono::seconds(10));
    // The end of Rack's own log, for failure messages.
    [[nodiscard]] std::string log_tail() const;

private:
    std::unique_ptr<TempFolder> folder_;
    std::filesystem::path user_;
    std::unique_ptr<ChildProcess> process_;
};

// The app side: Evenflow's engine behind its own JACK client, with output and
// input channels "Out 1", "In 1" and so on, and what comes back on the inputs.
// The engine starts with no Project; the test hands it one.
class AppSide {
public:
    static constexpr const char* client_name = "evenflow-vcv";

    // A channel's new level, from frame `frame` on, counted from the first
    // block the client processed.
    struct Change {
        std::uint64_t frame = 0;
        double volts = 0.0;
    };
    // Which channels (counted from 0) keep a list of their changes. A list has
    // room for `max_changes`, and ends there.
    struct Watched {
        std::vector<std::uint32_t> inputs;
        std::vector<std::uint32_t> outputs;
    };
    static constexpr std::size_t max_changes = 50'000;

    explicit AppSide(std::uint32_t channels, Watched watched = {});
    ~AppSide();
    AppSide(const AppSide&) = delete;
    AppSide& operator=(const AppSide&) = delete;

    [[nodiscard]] engine::Engine& engine() noexcept { return engine_; }
    [[nodiscard]] const std::string& name() const { return client_->name(); }
    [[nodiscard]] std::uint32_t channels() const noexcept { return channels_; }
    [[nodiscard]] double sample_rate() const { return client_->format().sample_rate; }

    // The latest sample on input channel `channel` (counted from 0), in volts at
    // the default span.
    [[nodiscard]] double read_volts(std::uint32_t channel) const;
    // Polls `channel` until it reads `volts` within `tolerance` volts (true) or
    // `timeout` has passed (false).
    [[nodiscard]] bool wait_for_volts(std::uint32_t channel, double volts, double tolerance,
                                      std::chrono::milliseconds timeout) const;
    // How many frames the client has processed.
    [[nodiscard]] std::uint64_t frames() const noexcept;
    // Waits until the client has processed `count` more frames, or `timeout`
    // has passed (false).
    [[nodiscard]] bool wait_frames(std::uint64_t count, std::chrono::milliseconds timeout) const;

    // Keeps the next `count` frames of every input, from the next block on.
    // Once only.
    void record(std::size_t count);
    // Waits for the last of them (true), or until `timeout` has passed (false).
    [[nodiscard]] bool wait_recorded(std::chrono::milliseconds timeout) const;
    // What input channel `channel` carried, as samples; for after
    // wait_recorded().
    [[nodiscard]] const std::vector<float>& recorded(std::uint32_t channel) const;

    // The changes so far of a watched channel.
    [[nodiscard]] std::vector<Change> input_changes(std::uint32_t channel) const;
    [[nodiscard]] std::vector<Change> output_changes(std::uint32_t channel) const;

private:
    class Tap;
    std::uint32_t channels_;
    engine::Engine engine_;
    std::unique_ptr<Tap> tap_;
    std::unique_ptr<app::JackClient> client_;
};

} // namespace evenflow::test::vcv
