// SPDX-License-Identifier: AGPL-3.0-or-later

// The JACK client, checked from the outside with the JACK API. These tests
// need a running JACK server and skip without one (as in CI). Under PipeWire,
// run them with its libjack: `pw-jack ctest --preset debug -L jack`.

#include <evenflow/app/jack_backend.hpp>
#include <evenflow/app/jack_client.hpp>
#include <evenflow/engine/audio_callback.hpp>

#include <catch2/catch_test_macros.hpp>

#include <jack/jack.h>
#include <unistd.h>

#include <algorithm>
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

    jack_client_t* client_;
    jack_port_t* input_ = nullptr;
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
    {
        const JackClient client(callback, JackClientOptions{.client_name = name,
                                                            .input_names = {"In 1"},
                                                            .output_names = {"Main L", "Main R"}});
        CHECK(client.name() == name);

        // Prepared with the server's format and the channels asked for.
        REQUIRE(callback.prepared);
        CHECK(callback.prepared_format.sample_rate
              == static_cast<double>(jack_get_sample_rate(probe.client())));
        CHECK(callback.prepared_format.max_block_frames == jack_get_buffer_size(probe.client()));
        CHECK(callback.prepared_format.input_channels == 1);
        CHECK(callback.prepared_format.output_channels == 2);
        CHECK(client.format().output_channels == 2);

        // Its ports carry the channel names, with the right directions.
        const std::set<std::string> expected{name + ":In 1", name + ":Main L", name + ":Main R"};
        CHECK(probe.ports_of(name, expected) == expected);
        jack_port_t* main_left = jack_port_by_name(probe.client(), (name + ":Main L").c_str());
        jack_port_t* in_1 = jack_port_by_name(probe.client(), (name + ":In 1").c_str());
        REQUIRE(main_left != nullptr);
        REQUIRE(in_1 != nullptr);
        CHECK((jack_port_flags(main_left) & JackPortIsOutput) != 0);
        CHECK((jack_port_flags(in_1) & JackPortIsInput) != 0);
        CHECK(std::string(jack_port_type(main_left)) == JACK_DEFAULT_AUDIO_TYPE);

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
                                            name + ":In 2"};
    CHECK(probe.ports_of(name, expected) == expected);
}
