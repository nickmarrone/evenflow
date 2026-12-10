// SPDX-License-Identifier: AGPL-3.0-or-later

// The Evenflow application: a window, the Project, the engine, and the JACK
// client that connects the engine to the audio device (IO-1). Closing the
// window stops the JACK client, which releases the engine, before the app
// exits.

#include "grid_view.hpp"
#include "status_area.hpp"
#include "transport_bar.hpp"

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/jack_client.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/version.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <filesystem>
#include <memory>
#include <string>
#include <utility>

namespace evenflow::app {
namespace {

const juce::String application_name = "Evenflow";

// One line saying whether audio is running.
class StatusView final : public juce::Component {
public:
    explicit StatusView(juce::String status) : status_(std::move(status)) {}

    void paint(juce::Graphics& g) override
    {
        g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId));
        g.setColour(juce::Colours::lightgrey);
        g.setFont(juce::FontOptions(14.0f));
        g.drawFittedText(status_, getLocalBounds().reduced(8, 2),
                         juce::Justification::centredLeft, 1);
    }

private:
    juce::String status_;
};

// The window's content: the transport bar at the top (UI-1), the Grid in the
// middle, then a line saying whether audio runs, and the problems status
// area (UI-22) at the bottom.
class MainView final : public juce::Component {
public:
    static constexpr int status_area_height = 90;
    static constexpr int audio_status_height = 28;

    MainView(engine::Engine& engine, engine::Project& project, GridModel& grid,
             juce::String status)
        : transport_bar_(engine, project), grid_(grid), status_(std::move(status)),
          problems_(engine)
    {
        addAndMakeVisible(transport_bar_);
        addAndMakeVisible(grid_);
        addAndMakeVisible(status_);
        addAndMakeVisible(problems_);
    }

    void resized() override
    {
        auto area = getLocalBounds();
        transport_bar_.setBounds(area.removeFromTop(48));
        problems_.setBounds(area.removeFromBottom(status_area_height));
        status_.setBounds(area.removeFromBottom(audio_status_height));
        grid_.setBounds(area);
    }

private:
    TransportBar transport_bar_;
    GridView grid_;
    StatusView status_;
    StatusArea problems_;
};

class MainWindow final : public juce::DocumentWindow {
public:
    MainWindow(engine::Engine& engine, engine::Project& project, GridModel& grid,
               const juce::String& status)
        : DocumentWindow(application_name,
                         juce::Desktop::getInstance().getDefaultLookAndFeel().findColour(
                             juce::ResizableWindow::backgroundColourId),
                         DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar(true);
        setContentOwned(new MainView(engine, project, grid, status), false);
        setResizable(true, true);
        centreWithSize(1000, 600);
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
        open_project();
        const juce::String status = start_audio();
        window_ = std::make_unique<MainWindow>(engine_, *project_, *grid_, status);
    }

    void shutdown() override
    {
        // Stops the audio thread and releases the engine before anything else
        // goes away.
        jack_.reset();
        window_.reset();
        grid_.reset();
        // Nothing saves a Project yet (#28), so its folder goes with the app.
        project_folder_.deleteRecursively();
    }

    void systemRequestedQuit() override { quit(); }

private:
    // A new Project with one Audio Track. Until Projects can be saved and
    // opened (#28), its folder, which receives imported media (AUD-2), is a
    // new folder in the temporary directory.
    void open_project()
    {
        project_folder_ = juce::File::getSpecialLocation(juce::File::tempDirectory)
                              .getNonexistentChildFile("Evenflow Project", "", false);
        (void)project_folder_.createDirectory();
        const juce::String folder = project_folder_.getFullPathName();
        project_ = std::make_unique<engine::Project>(
            std::filesystem::path(reinterpret_cast<const char8_t*>(folder.toRawUTF8())));
        (void)project_->add_audio_track("Audio 1");
        engine_.update(*project_);
        grid_ = std::make_unique<GridModel>(*project_, engine_);
    }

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

    juce::File project_folder_;
    std::unique_ptr<engine::Project> project_;
    // Declared before the JACK client, so it outlives the client's callbacks.
    engine::Engine engine_;
    std::unique_ptr<GridModel> grid_;
    std::unique_ptr<JackClient> jack_;
    std::unique_ptr<MainWindow> window_;
};


} // namespace
} // namespace evenflow::app

// JUCE's macro expands to a main() that casts argv in a way clang flags.
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE("-Wcast-qual")
START_JUCE_APPLICATION(evenflow::app::Application)
JUCE_END_IGNORE_WARNINGS_GCC_LIKE
