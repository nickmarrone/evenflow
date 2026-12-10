// SPDX-License-Identifier: AGPL-3.0-or-later

// The Evenflow application: a window, the engine, and the JACK client that
// connects the engine to the audio device (IO-1). Closing the window stops
// the JACK client, which releases the engine, before the app exits.

#include "audio_controller.hpp"
#include "status_area.hpp"
#include "transport_bar.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/version.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <string>
#include <utility>

namespace evenflow::app {
namespace {

const juce::String application_name = "Evenflow";

// Says whether audio is running.
class StatusView final : public juce::Component {
public:
    explicit StatusView(juce::String status) : status_(std::move(status))
    {
        addAndMakeVisible(settings_);
    }

    void set_status(juce::String status)
    {
        status_ = std::move(status);
        repaint();
    }

    juce::TextButton& settings_button() { return settings_; }

    void resized() override
    {
        settings_.setBounds(getLocalBounds().removeFromTop(40).removeFromRight(160).reduced(6));
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId));
        g.setColour(juce::Colours::white);
        g.setFont(juce::FontOptions(16.0f));
        g.drawFittedText(status_, getLocalBounds().reduced(20), juce::Justification::centred, 4);
    }

private:
    juce::String status_;
    juce::TextButton settings_{"Audio settings..."};
};

// The window's content: the transport bar at the top (UI-1), the audio status
// in the middle and the problems status area (UI-22) at the bottom.
class MainView final : public juce::Component {
public:
    static constexpr int status_area_height = 90;

    MainView(engine::Engine& engine, AudioController& audio)
        : audio_(audio), transport_bar_(engine.transport()), status_(audio.status_line()),
          problems_(engine)
    {
        addAndMakeVisible(transport_bar_);
        addAndMakeVisible(status_);
        addAndMakeVisible(problems_);
        status_.settings_button().onClick = [&audio] { audio.show_settings(); };
        audio.on_status_changed = [this] { status_.set_status(audio_.status_line()); };
        audio.set_status_area(&problems_);
    }

    ~MainView() override
    {
        audio_.on_status_changed = nullptr;
        audio_.set_status_area(nullptr);
    }

    void resized() override
    {
        auto area = getLocalBounds();
        transport_bar_.setBounds(area.removeFromTop(48));
        problems_.setBounds(area.removeFromBottom(status_area_height));
        status_.setBounds(area);
    }

private:
    AudioController& audio_;
    TransportBar transport_bar_;
    StatusView status_;
    StatusArea problems_;
};

class MainWindow final : public juce::DocumentWindow {
public:
    MainWindow(engine::Engine& engine, AudioController& audio)
        : DocumentWindow(application_name,
                         juce::Desktop::getInstance().getDefaultLookAndFeel().findColour(
                             juce::ResizableWindow::backgroundColourId),
                         DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar(true);
        setContentOwned(new MainView(engine, audio), false);
        setResizable(true, true);
        centreWithSize(800, 500);
        setVisible(true);
    }

    void closeButtonPressed() override
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }
};

class Application final : public juce::JUCEApplication {
public:
    const juce::String getApplicationName() override { return application_name; }
    const juce::String getApplicationVersion() override
    {
        return juce::String(std::string(engine::version()));
    }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise(const juce::String&) override
    {
        audio_.start();
        window_ = std::make_unique<MainWindow>(engine_, audio_);
    }

    void shutdown() override
    {
        // Stops the audio thread and releases the engine before anything else
        // goes away.
        window_.reset();
        audio_.stop();
    }

    void systemRequestedQuit() override { quit(); }

private:
    // Declared before the audio, so it outlives the audio thread's callbacks.
    engine::Engine engine_;
    AudioController audio_{engine_, application_name.toStdString()};
    std::unique_ptr<MainWindow> window_;
};

} // namespace
} // namespace evenflow::app

// JUCE's macro expands to a main() that casts argv in a way clang flags.
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE("-Wcast-qual")
START_JUCE_APPLICATION(evenflow::app::Application)
JUCE_END_IGNORE_WARNINGS_GCC_LIKE
