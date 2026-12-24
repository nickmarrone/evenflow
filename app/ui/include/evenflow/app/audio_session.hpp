// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/audio_settings.hpp>
#include <evenflow/app/output_latency.hpp>
#include <evenflow/app/round_trip.hpp>
#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/transport.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace evenflow::app {

// An open audio device (or JACK client) driving an AudioCallback. Destroying it
// stops the audio thread and releases the callback. The concrete kinds are the
// JACK client and the ALSA fallback; this interface keeps the choosing and
// reconfiguring logic free of both (and of JUCE).
class AudioBackend {
public:
    AudioBackend() = default;
    AudioBackend(const AudioBackend&) = delete;
    AudioBackend& operator=(const AudioBackend&) = delete;
    AudioBackend(AudioBackend&&) = delete;
    AudioBackend& operator=(AudioBackend&&) = delete;
    virtual ~AudioBackend() = default;

    // What the user is told: "JACK client "Evenflow" at 48000 Hz, 256 frames".
    [[nodiscard]] virtual std::string description() const = 0;
    // The format the callback was prepared with.
    [[nodiscard]] virtual const engine::AudioFormat& format() const noexcept = 0;
    // How long after the callback wrote it the device plays a frame, in frames,
    // as far as the device tells (LAT-3). It can change while the audio runs,
    // as JACK's does with what is connected.
    [[nodiscard]] virtual std::uint32_t output_latency_frames() const = 0;
    // How long after a frame arrived at the input channel the callback gets it, likewise
    // (LAT-6). 0 for a channel there is not.
    [[nodiscard]] virtual std::uint32_t input_latency_frames(std::size_t channel) const = 0;
};

// One way to reach audio. `open` prepares and starts the callback, and throws
// (any std::exception, its what() says why) if it cannot, leaving the callback
// unprepared.
struct BackendCandidate {
    std::string name; // "JACK", "ALSA"
    std::function<std::unique_ptr<AudioBackend>(engine::AudioCallback&, const AudioSettings&)>
        open;
};

struct BackendOpenResult {
    std::unique_ptr<AudioBackend> backend; // null if every candidate failed
    std::string backend_name;              // the candidate that opened
    // One line per candidate that failed before the one that opened (or all of
    // them), such as "JACK: no JACK server is running".
    std::vector<std::string> failures;
};

// Tries the candidates in order and keeps the first that opens: JACK, then
// ALSA when no JACK server is reachable (IO-1).
[[nodiscard]] BackendOpenResult open_first_available(std::span<const BackendCandidate> candidates,
                                                     engine::AudioCallback& callback,
                                                     const AudioSettings& settings);

// What opening or reconfiguring the audio ended in.
struct SessionOutcome {
    bool open = false;
    std::string backend_name;
    std::string description; // of the open backend, if any
    // Set when something went wrong, in words for the status bar (UI-22):
    // nothing could be opened, or the new settings failed and the old ones were
    // restored.
    std::optional<std::string> trouble;
    // The new settings failed and the previous ones are in use again.
    bool reverted = false;
};

// The audio the app runs on: chooses a backend, and changes the settings while
// the app is playing (IO-5). UI thread only. The callback and transport must
// outlive it.
class AudioSession {
public:
    AudioSession(engine::AudioCallback& callback, engine::Transport& transport,
                 std::vector<BackendCandidate> candidates);
    ~AudioSession();

    AudioSession(const AudioSession&) = delete;
    AudioSession& operator=(const AudioSession&) = delete;
    AudioSession(AudioSession&&) = delete;
    AudioSession& operator=(AudioSession&&) = delete;

    // Closes whatever is open and opens audio with these settings.
    SessionOutcome start(const AudioSettings& settings);

    // Changes the device, rate, buffer size or channels (IO-5): if the
    // transport is playing, stops it where it is and waits for the audio
    // thread to take that; closes the backend; opens it with the new settings
    // (so the engine is prepared again with the new rate and size). The engine
    // and its Project are untouched and the transport stays stopped. If the new
    // settings do not open, the previous ones are opened again.
    SessionOutcome reconfigure(const AudioSettings& settings);

    // Stops the audio and releases the callback.
    void close() noexcept;

    [[nodiscard]] bool is_open() const noexcept { return backend_ != nullptr; }
    // The settings in use; meaningful while is_open().
    [[nodiscard]] const AudioSettings& settings() const noexcept { return settings_; }
    [[nodiscard]] const AudioBackend* backend() const noexcept { return backend_.get(); }
    // The device's latency and the engine's, `compensation_frames` of
    // Engine::compensated_latency() (LAT-3), or nothing while no audio is open.
    [[nodiscard]] std::optional<OutputLatency>
    output_latency(std::size_t compensation_frames) const;
    // How long a sound takes from the outputs, straight into the input channel (LAT-6): what
    // the device tells of both, and what the user measured beside that for the rate and the
    // buffer size it runs at. Nothing while no audio is open.
    [[nodiscard]] std::optional<RoundTrip> round_trip(std::size_t input) const;
    // Of the input channels the device has, the one that is latest.
    [[nodiscard]] std::optional<RoundTrip> round_trip() const;
    // Takes these corrections over (AudioSettings::latency_corrections). The audio goes on.
    void set_latency_corrections(std::vector<LatencyCorrection> corrections);

private:
    SessionOutcome open_with(const AudioSettings& settings);
    void stop_transport_and_wait();

    engine::AudioCallback& callback_;
    engine::Transport& transport_;
    std::vector<BackendCandidate> candidates_;
    // How long reconfigure() waits for the audio thread to take a stop before
    // closing the device anyway.
    static constexpr std::chrono::milliseconds stop_timeout{250};
    std::unique_ptr<AudioBackend> backend_;
    std::string backend_name_;
    AudioSettings settings_;
};

} // namespace evenflow::app
