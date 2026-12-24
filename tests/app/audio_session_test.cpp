// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/audio_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using evenflow::app::AudioBackend;
using evenflow::app::AudioSession;
using evenflow::app::AudioSettings;
using evenflow::app::BackendCandidate;
using evenflow::engine::AudioBlock;
using evenflow::engine::AudioCallback;
using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;

namespace {

AudioFormat format_of(const AudioSettings& settings)
{
    AudioFormat format;
    format.sample_rate = settings.sample_rate;
    format.max_block_frames = settings.buffer_frames;
    format.input_channels = static_cast<std::uint32_t>(settings.inputs.count());
    format.output_channels = static_cast<std::uint32_t>(settings.outputs.count());
    return format;
}

// A device with a thread of its own, as a real one has: the loopback device
// stepped in a loop. It stands in for ALSA, which CI cannot reach.
class ThreadedFakeDevice final : public AudioBackend {
public:
    ThreadedFakeDevice(AudioCallback& callback, const AudioSettings& settings)
        : format_(format_of(settings)), device_(callback, format_)
    {
        device_.start();
        thread_ = std::thread([this] {
            while (!stop_.load()) {
                device_.step(format_.max_block_frames);
                std::this_thread::sleep_for(1ms);
            }
        });
    }
    ~ThreadedFakeDevice() override
    {
        stop_.store(true);
        thread_.join();
        device_.stop();
    }
    [[nodiscard]] std::string description() const override { return "fake device"; }
    [[nodiscard]] const AudioFormat& format() const noexcept override { return format_; }
    [[nodiscard]] std::uint32_t output_latency_frames() const override
    {
        return 2 * format_.max_block_frames;
    }
    [[nodiscard]] std::uint32_t input_latency_frames(std::size_t channel) const override
    {
        return channel == 1 ? 100 : 10;
    }

private:
    AudioFormat format_;
    evenflow::engine::LoopbackDevice device_;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

// Passes everything to the engine and remembers how it was prepared.
class RecordingCallback final : public AudioCallback {
public:
    explicit RecordingCallback(Engine& engine) : engine_(engine) {}
    void prepare(const AudioFormat& format) override
    {
        engine_.prepare(format);
        formats.push_back(format);
        ++prepares;
    }
    void process(const AudioBlock& block) noexcept override { engine_.process(block); }
    void release() noexcept override
    {
        engine_.release();
        ++releases;
    }
    std::vector<AudioFormat> formats;
    int prepares = 0;
    int releases = 0;

private:
    Engine& engine_;
};

BackendCandidate failing(std::string name, std::string why)
{
    return {std::move(name),
            [why = std::move(why)](AudioCallback&, const AudioSettings&)
                -> std::unique_ptr<AudioBackend> { throw std::runtime_error(why); }};
}

BackendCandidate fake(std::string name)
{
    return {std::move(name), [](AudioCallback& callback, const AudioSettings& settings) {
                return std::make_unique<ThreadedFakeDevice>(callback, settings);
            }};
}

template <class Predicate>
bool wait_for(Predicate done)
{
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!done()) {
        if (std::chrono::steady_clock::now() > deadline) {
            return false;
        }
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

std::vector<BackendCandidate> candidates(BackendCandidate first, BackendCandidate second)
{
    std::vector<BackendCandidate> list;
    list.push_back(std::move(first));
    list.push_back(std::move(second));
    return list;
}

} // namespace

TEST_CASE("With no JACK server the first backend that opens is used", "[app][IO-1]")
{
    Engine engine;
    const auto list = candidates(failing("JACK", "no JACK server is running"), fake("ALSA"));

    const AudioSettings settings;
    const auto result = evenflow::app::open_first_available(list, engine, settings);
    REQUIRE(result.backend);
    CHECK(result.backend_name == "ALSA");
    REQUIRE(result.failures.size() == 1);
    CHECK(result.failures[0] == "JACK: no JACK server is running");
}

TEST_CASE("A reachable JACK server wins over ALSA", "[app][IO-1]")
{
    Engine engine;
    const auto list = candidates(fake("JACK"), failing("ALSA", "must not be tried"));
    const auto result = evenflow::app::open_first_available(list, engine, AudioSettings{});
    REQUIRE(result.backend);
    CHECK(result.backend_name == "JACK");
    CHECK(result.failures.empty());
}

TEST_CASE("When nothing opens, every reason is reported", "[app][IO-1]")
{
    Engine engine;
    const auto list = candidates(failing("JACK", "no server"), failing("ALSA", "device busy"));
    const auto result = evenflow::app::open_first_available(list, engine, AudioSettings{});
    CHECK_FALSE(result.backend);
    CHECK(result.failures == std::vector<std::string>{"JACK: no server", "ALSA: device busy"});

    AudioSession session(engine, engine.transport(), candidates(failing("JACK", "no server"),
                                                                failing("ALSA", "device busy")));
    const auto outcome = session.start(AudioSettings{});
    CHECK_FALSE(outcome.open);
    CHECK_FALSE(session.is_open());
    REQUIRE(outcome.trouble);
    CHECK(outcome.trouble->find("device busy") != std::string::npos);
}

TEST_CASE("The session plays through the fallback and prepares the engine", "[app][IO-1]")
{
    Engine engine;
    RecordingCallback callback(engine);
    AudioSession session(callback, engine.transport(),
                         candidates(failing("JACK", "no server"), fake("ALSA")));
    const auto outcome = session.start(AudioSettings{});
    REQUIRE(outcome.open);
    CHECK(outcome.backend_name == "ALSA");
    CHECK_FALSE(outcome.trouble);
    CHECK(callback.prepares == 1);

    engine.transport().play();
    CHECK(wait_for([&] { return engine.transport().state().tick > 0; }));
}

TEST_CASE("The session tells the latency of the device and the engine together", "[app][LAT-3]")
{
    Engine engine;
    AudioSession session(engine, engine.transport(),
                         candidates(failing("JACK", "no server"), fake("ALSA")));
    CHECK_FALSE(session.output_latency(0));

    AudioSettings settings;
    settings.sample_rate = 48000.0;
    settings.buffer_frames = 128;
    REQUIRE(session.start(settings).open);
    CHECK(session.output_latency(64)
          == evenflow::app::OutputLatency{
              .sample_rate = 48000.0, .device_frames = 256, .compensation_frames = 64});

    session.close();
    CHECK_FALSE(session.output_latency(64));
}

TEST_CASE("The session tells how late each input is, and corrects it", "[app][LAT-6]")
{
    Engine engine;
    AudioSession session(engine, engine.transport(),
                         candidates(failing("JACK", "no server"), fake("ALSA")));
    CHECK_FALSE(session.round_trip());

    AudioSettings settings;
    settings.sample_rate = 48000.0;
    settings.buffer_frames = 128;
    REQUIRE(settings.set_latency_correction(48000.0, 256, 1.0));
    REQUIRE(session.start(settings).open);
    const auto first = session.round_trip(0);
    REQUIRE(first);
    CHECK(first->output_frames == 256);
    CHECK(first->input_frames == 10);
    CHECK(first->total_frames() == 256 + 10 + 48);
    CHECK_FALSE(first->is_measured());
    CHECK(session.round_trip()->input_frames == 100); // the latest of them

    REQUIRE(settings.set_latency_correction(48000.0, 128, 2.0));
    session.set_latency_corrections(settings.latency_corrections);
    CHECK(session.round_trip(1)->corrected_input_frames() == 100 + 96);
    CHECK(session.round_trip(1)->is_measured());

    session.close();
    CHECK_FALSE(session.round_trip(0));
}

TEST_CASE("Changing the buffer size while playing stops the transport and keeps state",
          "[app][IO-5]")
{
    Engine engine;
    RecordingCallback callback(engine);
    AudioSession session(callback, engine.transport(),
                         candidates(failing("JACK", "no server"), fake("ALSA")));
    AudioSettings settings;
    settings.buffer_frames = 256;
    REQUIRE(session.start(settings).open);

    engine.transport().play();
    REQUIRE(wait_for([&] { return engine.transport().state().tick > 100; }));

    settings.buffer_frames = 64;
    settings.sample_rate = 44100.0;
    const auto outcome = session.reconfigure(settings);
    REQUIRE(outcome.open);
    CHECK_FALSE(outcome.trouble);
    CHECK_FALSE(outcome.reverted);

    // Released and prepared again, with the new rate and size (IO-5).
    CHECK(callback.releases == 1);
    REQUIRE(callback.formats.size() == 2);
    CHECK(callback.formats[1].max_block_frames == 64);
    CHECK(callback.formats[1].sample_rate == 44100.0);

    // The transport stopped, where it was, and the position survived.
    const auto after = engine.transport().state();
    CHECK_FALSE(after.playing);
    CHECK(after.tick > 100);
    std::this_thread::sleep_for(20ms);
    CHECK(engine.transport().state().tick == after.tick);

    // It plays on from there.
    engine.transport().play();
    CHECK(wait_for([&] { return engine.transport().state().tick > after.tick; }));
    CHECK(session.settings().buffer_frames == 64);
}

TEST_CASE("Reconfiguring while stopped does not move the position", "[app][IO-5]")
{
    Engine engine;
    AudioSession session(engine, engine.transport(), candidates(fake("JACK"), fake("ALSA")));
    REQUIRE(session.start(AudioSettings{}).open);
    engine.transport().play();
    REQUIRE(wait_for([&] { return engine.transport().state().tick > 100; }));
    engine.transport().stop();
    REQUIRE(wait_for([&] { return !engine.transport().state().playing; }));
    const auto before = engine.transport().state().tick;
    REQUIRE(before > 100);

    AudioSettings settings;
    settings.buffer_frames = 1024;
    REQUIRE(session.reconfigure(settings).open);
    CHECK(engine.transport().state().tick == before);
}

TEST_CASE("Settings that do not open leave the previous audio running", "[app][IO-5][UI-22]")
{
    Engine engine;
    std::atomic<int> opens{0};
    std::vector<BackendCandidate> list;
    list.push_back({"ALSA", [&opens](AudioCallback& callback, const AudioSettings& settings)
                                -> std::unique_ptr<AudioBackend> {
                        if (settings.buffer_frames == 32) {
                            throw std::runtime_error("buffer size 32 is not offered");
                        }
                        ++opens;
                        return std::make_unique<ThreadedFakeDevice>(callback, settings);
                    }});
    AudioSession session(engine, engine.transport(), std::move(list));
    REQUIRE(session.start(AudioSettings{}).open);

    AudioSettings bad;
    bad.buffer_frames = 32;
    const auto outcome = session.reconfigure(bad);
    CHECK(outcome.open);
    CHECK(outcome.reverted);
    REQUIRE(outcome.trouble);
    CHECK(outcome.trouble->find("buffer size 32") != std::string::npos);
    CHECK(opens == 2);
    CHECK(session.is_open());
    CHECK(session.settings().buffer_frames == AudioSettings{}.buffer_frames);

    // The engine still plays.
    engine.transport().play();
    CHECK(wait_for([&] { return engine.transport().state().tick > 0; }));
}

TEST_CASE("Invalid settings are refused before the audio is touched", "[app][IO-3][IO-5]")
{
    Engine engine;
    RecordingCallback callback(engine);
    AudioSession session(callback, engine.transport(), candidates(fake("JACK"), fake("ALSA")));
    REQUIRE(session.start(AudioSettings{}).open);

    AudioSettings bad;
    bad.sample_rate = 22050.0;
    const auto outcome = session.reconfigure(bad);
    CHECK(outcome.open);
    CHECK(outcome.reverted);
    REQUIRE(outcome.trouble);
    CHECK(callback.releases == 0);
}
