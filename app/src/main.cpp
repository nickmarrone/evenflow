// SPDX-License-Identifier: AGPL-3.0-or-later

// The Evenflow application: a window, the engine, and the JACK client that
// connects the engine to the audio device (IO-1). Closing the window stops
// the JACK client, which releases the engine, before the app exits.

#include "status_area.hpp"
#include "transport_bar.hpp"

#include <evenflow/app/jack_client.hpp>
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
    explicit StatusView(juce::String status) : status_(std::move(status)) {}

    void paint(juce::Graphics& g) override
    {
        g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId));
        g.setColour(juce::Colours::white);
        g.setFont(juce::FontOptions(16.0f));
        g.drawFittedText(status_, getLocalBounds().reduced(20), juce::Justification::centred, 4);
    }

private:
    juce::String status_;
};

// The window's content: the transport bar at the top (UI-1), the audio status
// in the middle and the problems status area (UI-22) at the bottom.
class MainView final : public juce::Component {
public:
    static constexpr int status_area_height = 90;

    MainView(engine::Engine& engine, juce::String status)
        : transport_bar_(engine.transport()), status_(std::move(status)), problems_(engine)
    {
        addAndMakeVisible(transport_bar_);
        addAndMakeVisible(status_);
        addAndMakeVisible(problems_);
    }

    void resized() override
    {
        auto area = getLocalBounds();
        transport_bar_.setBounds(area.removeFromTop(48));
        problems_.setBounds(area.removeFromBottom(status_area_height));
        status_.setBounds(area);
    }

private:
    TransportBar transport_bar_;
    StatusView status_;
    StatusArea problems_;
};

class MainWindow final : public juce::DocumentWindow {
public:
    MainWindow(engine::Engine& engine, const juce::String& status)
        : DocumentWindow(application_name,
                         juce::Desktop::getInstance().getDefaultLookAndFeel().findColour(
                             juce::ResizableWindow::backgroundColourId),
                         DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar(true);
        setContentOwned(new MainView(engine, status), false);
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
        const juce::String status = start_audio();
        window_ = std::make_unique<MainWindow>(engine_, status);
    }

    void shutdown() override
    {
        // Stops the audio thread and releases the engine before anything else
        // goes away.
        jack_.reset();
        window_.reset();
    }

    void systemRequestedQuit() override { quit(); }

private:
    juce::String start_audio()
    {
        JackClientOptions options;
        options.client_name = application_name.toStdString();
        try {
            jack_ = std::make_unique<JackClient>(engine_, options);
        } catch (const JackError& error) {
            // The ALSA fallback (IO-1) comes later; until then, run silent.
            juce::Logger::writeToLog(juce::String("No audio: ") + error.what());
            return juce::String("No audio: ") + error.what();
        }
        const auto& format = jack_->format();
        return juce::String("Playing through JACK as \"") + jack_->name() + "\" at "
               + juce::String(format.sample_rate, 0) + " Hz, "
               + juce::String(format.max_block_frames) + " frames";
    }

    // Declared before the JACK client, so it outlives the client's callbacks.
    engine::Engine engine_;
    std::unique_ptr<JackClient> jack_;
    std::unique_ptr<MainWindow> window_;
};

} // namespace
} // namespace evenflow::app

// JUCE's macro expands to a main() that casts argv in a way clang flags.
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE("-Wcast-qual")
START_JUCE_APPLICATION(evenflow::app::Application)
JUCE_END_IGNORE_WARNINGS_GCC_LIKE
