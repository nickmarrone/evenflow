// SPDX-License-Identifier: AGPL-3.0-or-later

#include "audio_controller.hpp"

#include "juce_text.hpp"
#include "settings_folder.hpp"
#include "juce_audio_backend.hpp"

#include <evenflow/app/jack_backend.hpp>

#include <stdexcept>
#include <utility>

namespace evenflow::app {

namespace {

// Two subjects, so a device that opens does not hide trouble with the settings
// file, nor the reverse.
constexpr engine::Problem device_problem{engine::ProblemKind::audio_device, 0, 0};
constexpr engine::Problem settings_problem{engine::ProblemKind::audio_device, 1, 0};

std::vector<BackendCandidate> candidates(const std::string& client_name,
                                         engine::PerformanceMonitor* monitor)
{
    std::vector<BackendCandidate> list;
    list.push_back(jack_candidate(client_name, monitor));
    list.push_back(alsa_candidate(monitor));
    return list;
}

} // namespace

AudioController::AudioController(engine::Engine& engine, StatusModel& status,
                                 std::string client_name)
    : engine_(engine),
      status_(status),
      settings_file_(settings_folder().getChildFile("audio.conf")),
      session_(engine, engine.transport(), candidates(client_name, &engine.performance()))
{
}

AudioController::~AudioController()
{
    stop();
}

void AudioController::start()
{
    std::string error;
    if (auto loaded = load_audio_settings(path_of(settings_file_), &error)) {
        settings_ = std::move(*loaded);
    } else if (!error.empty()) {
        // A broken file is not thrown away: it stays until the user applies new settings.
        status_.report(settings_problem, "Using default audio settings: " + error);
    }
    apply_engine_settings(settings_);
    note(session_.start(settings_));
    follow_round_trip();
}

void AudioController::apply_engine_settings(const AudioSettings& settings)
{
    // Settings that break a rule are not opened either, so the engine keeps
    // the outputs it has.
    if (!settings.problem()) {
        engine_.connect({.main = settings.main_outputs(),
                         .cue = settings.cue_outputs(),
                         .cv_outputs = settings.cv_outputs(),
                         .hardware_outputs = settings.hardware_outputs(),
                         .hardware_inputs = timed_inputs(settings),
                         .cv_inputs = settings.cv_inputs(),
                         .clock = settings.clock_source(),
                         .midi_outputs =
                             engine_midi_outputs(settings.midi_outputs, midi_port_settings_),
                         .midi_inputs = engine_midi_inputs(settings.midi_inputs, midi_port_settings_),
                         .triggers = triggers_,
                         .outboards = engine_.connections().outboards}); // see follow_round_trip()
        engine_.metronome().set_output(settings.metronome_channel());
        // Before the device starts or restarts, so prepare() starts them.
        engine_.set_render_threads(settings.render_threads);
    }
}

void AudioController::set_midi_port_settings(const MidiPortSettings& settings)
{
    midi_port_settings_ = settings;
    apply_engine_settings(settings_);
}

void AudioController::set_control_triggers(std::vector<engine::ControlTrigger> triggers)
{
    triggers_ = std::move(triggers);
    apply_engine_settings(settings_);
}

void AudioController::stop() noexcept
{
    stopTimer();
    session_.close();
}

void AudioController::note(const SessionOutcome& outcome)
{
    if (outcome.open) {
        status_line_ = juce::String("Playing through ") + outcome.description;
        runs_on_ = juce::String(outcome.description);
    } else {
        status_line_ = juce::String(outcome.trouble.value_or("No audio"));
        runs_on_ = "No audio";
    }
    if (outcome.trouble) {
        juce::Logger::writeToLog(juce::String(*outcome.trouble));
        status_.report(device_problem, *outcome.trouble);
    } else {
        status_.resolve(device_problem.kind, device_problem.subject);
    }
    if (on_status_changed) {
        on_status_changed();
    }
}

void AudioController::apply(const AudioSettings& chosen)
{
    // Measured since the page took its copy.
    AudioSettings settings = chosen;
    settings.latency_corrections = settings_.latency_corrections;
    settings.pitch_tables = settings_.pitch_tables;
    // The threads start when the audio opens again (RT-3). If it stays as it
    // was, so does their number.
    if (!settings.problem()) {
        engine_.set_render_threads(settings.render_threads);
    }
    const auto outcome = session_.reconfigure(settings);
    note(outcome);
    if (outcome.open && !outcome.reverted) {
        const bool cue_is_new = settings.cue_outputs() && !settings_.cue_outputs();
        settings_ = settings;
        apply_engine_settings(settings_);
        if (cue_is_new && on_cue_output) {
            on_cue_output();
        }
        follow_round_trip();
        save_settings();
    } else {
        engine_.set_render_threads(settings_.render_threads);
    }
    if (page_ != nullptr) {
        page_->set_applied(settings_);
        page_->set_note(outcome.trouble ? juce::String(*outcome.trouble)
                                        : juce::String("Applied"));
    }
}

std::vector<engine::HardwareInput>
AudioController::timed_inputs(const AudioSettings& settings) const
{
    std::vector<engine::HardwareInput> inputs = settings.hardware_inputs();
    for (engine::HardwareInput& each : inputs) {
        each.trip_frames = static_cast<std::int64_t>(
            each.right ? round_trip_frames({each.left, *each.right})
                       : round_trip_frames({each.left}));
    }
    return inputs;
}

void AudioController::follow_round_trip()
{
    if (!settings_.problem()) {
        // Nothing happens unless it is another, and a test level stays held.
        engine::DeviceConnections now = engine_.connections();
        now.hardware_inputs = timed_inputs(settings_);
        if (const auto trip = session_.round_trip()) {
            now.outboards = settings_.outboards_at(
                trip->sample_rate, [this](std::size_t input) -> std::int64_t {
                    const auto of_it = session_.round_trip(input);
                    return of_it ? of_it->total_frames() : 0;
                });
        }
        engine_.connect(std::move(now));
    }
    if (!isTimerRunning()) {
        startTimer(500);
    }
}

void AudioController::stop_following_clock()
{
    if (settings_.cv_clock) {
        settings_.cv_clock.reset();
        save_settings();
        apply_engine_settings(settings_);
    }
}

void AudioController::save_settings()
{
    std::string error;
    if (save_audio_settings(path_of(settings_file_), settings_, &error)) {
        status_.resolve(settings_problem.kind, settings_problem.subject);
    } else {
        status_.report(settings_problem, "Could not save the audio settings: " + error);
    }
}

void AudioController::hold_cv(const std::string& output, std::optional<double> volts)
{
    try {
        engine_.hold_cv_test_level(output, volts);
    } catch (const std::invalid_argument&) {
        // Not one of the engine's CV outputs (any more): nothing to hold.
    }
}

void AudioController::calibrated(const std::string& output,
                                 const engine::CvCalibration& calibration)
{
    if (settings_.set_cv_calibration(output, calibration)) {
        apply_engine_settings(settings_);
        save_settings();
    }
}

std::uint64_t AudioController::round_trip_frames(const std::vector<std::uint32_t>& inputs) const
{
    std::int64_t latest = 0;
    for (const std::uint32_t input : inputs) {
        if (const auto trip = session_.round_trip(input)) {
            latest = std::max(latest, trip->total_frames());
        }
    }
    return static_cast<std::uint64_t>(latest);
}

void AudioController::keep_pitch_tables(
    const std::vector<std::pair<std::string, engine::PitchTable>>& tables)
{
    for (const auto& [output, table] : tables) {
        settings_.set_pitch_table(output, table);
    }
    apply_engine_settings(settings_);
    save_settings();
}

std::string AudioController::change_pitch_table(const std::string& output,
                                                const std::string& table,
                                                const std::optional<std::string>& name)
{
    std::string trouble = name ? settings_.rename_pitch_table(output, table, *name)
                               : settings_.remove_pitch_table(output, table);
    if (trouble.empty()) {
        apply_engine_settings(settings_);
        save_settings();
    }
    return trouble;
}

std::uint64_t AudioController::output_latency_frames() const
{
    const AudioBackend* const backend = session_.backend();
    return backend != nullptr ? backend->output_latency_frames() : 0;
}

void AudioController::corrected(double ms)
{
    const auto trip = session_.round_trip();
    if (trip && settings_.set_latency_correction(trip->sample_rate, trip->buffer_frames, ms)) {
        session_.set_latency_corrections(settings_.latency_corrections);
        follow_round_trip();
        save_settings();
    }
}

std::unique_ptr<AudioSettingsPage> AudioController::make_settings_page()
{
    auto page = std::make_unique<AudioSettingsPage>(
        list_alsa_devices(), settings_,
        [this](const AudioSettings& settings) { apply(settings); });
    page->on_hold_cv = [this](const std::string& output, std::optional<double> volts) {
        hold_cv(output, volts);
    };
    page->on_ask_latency = [this] {
        return session_.output_latency(engine_.compensated_latency());
    };
    page->on_ask_round_trip = [this] { return session_.round_trip(); };
    page->on_corrected = [this](double ms) { corrected(ms); };
    page->on_measure_round_trip = [this] {
        return std::make_unique<RoundTripFlow>(
            engine_, [this](std::uint32_t input) { return session_.round_trip(input); });
    };
    page->on_calibrated = [this](const std::string& output,
                                 const engine::CvCalibration& calibration) {
        calibrated(output, calibration);
    };
    page->on_read_input = [this](std::uint32_t channel) {
        return engine_.input_meters().steady(channel);
    };
    page->on_read_level = [this](std::uint32_t channel) {
        engine::InputMeters& meters = engine_.input_meters();
        return AudioSettingsPage::InputLevel{
            .peak = meters.take_peak(channel, engine::InputMeters::Reader::settings),
            .clipped = meters.clipped(channel)};
    };
    page->on_clear_clip = [this](std::uint32_t channel) {
        engine_.input_meters().clear_clip(channel);
    };
    page->on_input_calibrated = [this](const std::string& input,
                                       const engine::CvCalibration& calibration) {
        if (settings_.set_cv_input_calibration(input, calibration)) {
            apply_engine_settings(settings_);
            save_settings();
        }
    };
    page_ = page.get();
    return page;
}

juce::String AudioController::status_line() const
{
    return status_line_;
}

juce::String AudioController::runs_on() const
{
    return runs_on_;
}

} // namespace evenflow::app
