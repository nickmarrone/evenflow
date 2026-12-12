// SPDX-License-Identifier: AGPL-3.0-or-later

#include "audio_controller.hpp"

#include "audio_settings_page.hpp"
#include "settings_folder.hpp"
#include "juce_audio_backend.hpp"

#include <evenflow/app/jack_backend.hpp>

#include <stdexcept>
#include <utility>

namespace evenflow::app {

namespace {

std::vector<BackendCandidate> candidates(const std::string& client_name,
                                         engine::PerformanceMonitor* monitor)
{
    std::vector<BackendCandidate> list;
    list.push_back(jack_candidate(client_name, monitor));
    list.push_back(alsa_candidate());
    return list;
}

} // namespace

// A window of its own, not a dialog: it does not block the main window or
// playback. Closing it only hides it.
class AudioController::SettingsWindow final : public juce::DocumentWindow {
public:
    SettingsWindow(const AudioSettings& current, AudioSettingsPage::ApplyHandler on_apply)
        : DocumentWindow("Audio settings",
                         juce::Desktop::getInstance().getDefaultLookAndFeel().findColour(
                             juce::ResizableWindow::backgroundColourId),
                         DocumentWindow::closeButton)
    {
        page_ = new AudioSettingsPage(list_alsa_devices(), current, std::move(on_apply));
        setContentOwned(page_, true);
        setUsingNativeTitleBar(true);
        setResizable(true, false);
        centreWithSize(getWidth(), getHeight());
        setVisible(true);
    }

    void closeButtonPressed() override
    {
        page_->stop_calibrating();
        setVisible(false);
    }

    AudioSettingsPage& page() { return *page_; }

private:
    AudioSettingsPage* page_ = nullptr;
};

AudioController::AudioController(engine::Engine& engine, std::string client_name)
    : engine_(engine),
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
    if (auto loaded = load_audio_settings(settings_file_.getFullPathName().toStdString(), &error)) {
        settings_ = std::move(*loaded);
    } else if (!error.empty()) {
        // A broken file is not thrown away: it stays until the user applies new settings.
        pending_trouble_ = "Using default audio settings: " + error;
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
        engine_.set_midi_outputs(settings.midi_outputs);
        // Before the device starts or restarts, so prepare() starts them.
        engine_.set_render_threads(settings.render_threads);
    }
}

void AudioController::stop() noexcept
{
    window_.reset();
    session_.close();
}

void AudioController::set_status_area(StatusArea* area)
{
    status_ = area;
    report_pending();
}

void AudioController::report_pending()
{
    if (status_ != nullptr && pending_trouble_) {
        status_->report({engine::ProblemKind::audio_device, 0, 0}, *pending_trouble_);
        pending_trouble_.reset();
    }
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
        pending_trouble_ = outcome.trouble;
    } else if (status_ != nullptr) {
        status_->resolve(engine::ProblemKind::audio_device);
    }
    report_pending();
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
    if (!save_audio_settings(settings_file_.getFullPathName().toStdString(), settings_, &error)) {
        pending_trouble_ = "Could not save the audio settings: " + error;
        report_pending();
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

void AudioController::show_settings()
{
    if (window_ == nullptr) {
        window_ = std::make_unique<SettingsWindow>(
            settings_, [this](const AudioSettings& settings) { apply(settings); });
        window_->page().on_hold_cv = [this](const std::string& output,
                                            std::optional<double> volts) { hold_cv(output, volts); };
        window_->page().on_calibrated = [this](const std::string& output,
                                               const engine::CvCalibration& calibration) {
            calibrated(output, calibration);
        };
    }
    window_->setVisible(true);
    window_->toFront(true);
}

juce::String AudioController::status_line() const
{
    return status_line_;
}

} // namespace evenflow::app
