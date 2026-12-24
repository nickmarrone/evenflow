// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/audio_session.hpp>

#include <algorithm>
#include <exception>
#include <thread>
#include <utility>

namespace evenflow::app {

BackendOpenResult open_first_available(std::span<const BackendCandidate> candidates,
                                       engine::AudioCallback& callback,
                                       const AudioSettings& settings)
{
    BackendOpenResult result;
    for (const auto& candidate : candidates) {
        try {
            result.backend = candidate.open(callback, settings);
        } catch (const std::exception& error) {
            result.backend.reset();
            result.failures.push_back(candidate.name + ": " + error.what());
            continue;
        }
        if (result.backend) {
            result.backend_name = candidate.name;
            return result;
        }
        result.failures.push_back(candidate.name + ": nothing was opened");
    }
    return result;
}

namespace {

std::string join(const std::vector<std::string>& lines)
{
    std::string text;
    for (const auto& line : lines) {
        if (!text.empty()) {
            text += "; ";
        }
        text += line;
    }
    return text;
}

} // namespace

AudioSession::AudioSession(engine::AudioCallback& callback, engine::Transport& transport,
                           std::vector<BackendCandidate> candidates)
    : callback_(callback), transport_(transport), candidates_(std::move(candidates))
{
}

AudioSession::~AudioSession()
{
    close();
}

std::optional<OutputLatency> AudioSession::output_latency(std::size_t compensation_frames) const
{
    if (backend_ == nullptr) {
        return std::nullopt;
    }
    return OutputLatency{.sample_rate = backend_->format().sample_rate,
                         .device_frames = backend_->output_latency_frames(),
                         .compensation_frames = static_cast<std::uint32_t>(compensation_frames)};
}

std::optional<RoundTrip> AudioSession::round_trip(std::size_t input) const
{
    if (backend_ == nullptr) {
        return std::nullopt;
    }
    const engine::AudioFormat& format = backend_->format();
    return RoundTrip{.sample_rate = format.sample_rate,
                     .buffer_frames = format.max_block_frames,
                     .output_frames = backend_->output_latency_frames(),
                     .input_frames = backend_->input_latency_frames(input),
                     .correction =
                         settings_.latency_correction(format.sample_rate, format.max_block_frames)};
}

std::optional<RoundTrip> AudioSession::round_trip() const
{
    std::optional<RoundTrip> latest = round_trip(0);
    for (std::size_t n = 1; latest && n < backend_->format().input_channels; ++n) {
        latest->input_frames = std::max(latest->input_frames, backend_->input_latency_frames(n));
    }
    return latest;
}

void AudioSession::set_latency_corrections(std::vector<LatencyCorrection> corrections)
{
    settings_.latency_corrections = std::move(corrections);
}

void AudioSession::close() noexcept
{
    // The backend's destructor stops the audio thread, then releases the callback.
    backend_.reset();
    backend_name_.clear();
}

SessionOutcome AudioSession::open_with(const AudioSettings& settings)
{
    SessionOutcome outcome;
    if (const auto invalid = settings.problem()) {
        outcome.trouble = "The audio settings cannot be used: " + *invalid;
        return outcome;
    }
    auto result = open_first_available(candidates_, callback_, settings);
    if (!result.backend) {
        outcome.trouble = result.failures.empty()
                              ? "No audio back end is available"
                              : "No audio: " + join(result.failures);
        return outcome;
    }
    backend_ = std::move(result.backend);
    backend_name_ = std::move(result.backend_name);
    settings_ = settings;
    outcome.open = true;
    outcome.backend_name = backend_name_;
    outcome.description = backend_->description();
    if (!result.failures.empty()) {
        // Opened, but not on the first choice: worth saying, not an error
        // the user must act on, so it stays in `failures` only.
        outcome.description += " (" + join(result.failures) + ")";
    }
    return outcome;
}

SessionOutcome AudioSession::start(const AudioSettings& settings)
{
    close();
    return open_with(settings);
}

void AudioSession::stop_transport_and_wait()
{
    const auto runs = [this] {
        const engine::TransportState state = transport_.state();
        return state.playing || state.count_in > 0;
    };
    if (!runs()) {
        // Stopping a stopped transport would return it to the start (TR-2).
        return;
    }
    transport_.stop();
    const auto deadline = std::chrono::steady_clock::now() + stop_timeout;
    while (runs() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

SessionOutcome AudioSession::reconfigure(const AudioSettings& settings)
{
    if (const auto invalid = settings.problem()) {
        // Nothing is touched: the audio keeps playing as it was.
        SessionOutcome outcome;
        outcome.open = is_open();
        outcome.reverted = is_open();
        outcome.backend_name = backend_name_;
        outcome.description = backend_ ? backend_->description() : std::string();
        outcome.trouble = "The audio settings cannot be used: " + *invalid;
        return outcome;
    }

    const AudioSettings previous = settings_;
    const bool had_audio = is_open();
    stop_transport_and_wait();
    close();

    SessionOutcome outcome = open_with(settings);
    if (outcome.open || !had_audio) {
        return outcome;
    }
    // The new settings did not open: go back to the old ones.
    const std::string why = outcome.trouble.value_or("The new audio settings did not open");
    outcome = open_with(previous);
    outcome.reverted = outcome.open;
    outcome.trouble = outcome.open ? why + " (kept the previous settings)"
                                   : why + "; the previous settings did not open either";
    return outcome;
}

} // namespace evenflow::app
