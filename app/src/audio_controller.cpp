// SPDX-License-Identifier: AGPL-3.0-or-later

#include "audio_controller.hpp"

#include "audio_settings_page.hpp"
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
    list.push_back(alsa_candidate());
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
}

void AudioController::apply_engine_settings(const AudioSettings& settings)
{
    // Settings that break a rule are not opened either, so the engine keeps
    // the outputs it has.
    if (!settings.problem()) {
        engine_.set_cv_outputs(settings.cv_outputs());
        engine_.set_midi_outputs(engine_midi_outputs(settings.midi_outputs, midi_port_settings_));
        engine_.set_midi_inputs(engine_midi_inputs(settings.midi_inputs, midi_port_settings_));
        // Before the device starts or restarts, so prepare() starts them.
        engine_.set_render_threads(settings.render_threads);
    }
}

void AudioController::set_midi_port_settings(const MidiPortSettings& settings)
{
    midi_port_settings_ = settings;
    apply_engine_settings(settings_);
}

void AudioController::stop() noexcept
{
    window_.reset();
    session_.close();
}

void AudioController::note(const SessionOutcome& outcome)
{
    if (outcome.open) {
        status_line_ = juce::String("Playing through ") + outcome.description;
    } else {
        status_line_ = juce::String(outcome.trouble.value_or("No audio"));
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

void AudioController::apply(const AudioSettings& settings)
{
    const auto outcome = session_.reconfigure(settings);
    note(outcome);
    if (outcome.open && !outcome.reverted) {
        settings_ = settings;
        apply_engine_settings(settings_);
        save_settings();
    }
    if (window_ != nullptr) {
        window_->page().set_applied(settings_);
        window_->page().set_note(outcome.trouble ? juce::String(*outcome.trouble)
                                                 : juce::String("Applied"));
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

void AudioController::show_settings(juce::KeyListener& keys)
{
    if (window_ == nullptr) {
        window_ = std::make_unique<ToolWindow<AudioSettingsPage>>(
            "Audio settings", keys, list_alsa_devices(), settings_,
            [this](const AudioSettings& settings) { apply(settings); });
        window_->on_closed = [this] { window_->page().stop_calibrating(); };
        window_->page().on_hold_cv = [this](const std::string& output,
                                            std::optional<double> volts) { hold_cv(output, volts); };
        window_->page().on_ask_latency = [this] {
            return session_.output_latency(engine_.compensated_latency());
        };
        window_->page().on_calibrated = [this](const std::string& output,
                                               const engine::CvCalibration& calibration) {
            calibrated(output, calibration);
        };
    }
    window_->bring_forward();
}

juce::String AudioController::status_line() const
{
    return status_line_;
}

} // namespace evenflow::app
