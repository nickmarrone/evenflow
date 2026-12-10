// SPDX-License-Identifier: AGPL-3.0-or-later

// The Evenflow application: a window, the Project, the engine, and the JACK
// client that connects the engine to the audio device (IO-1). Closing the
// window stops the JACK client, which releases the engine, before the app
// exits.

#include "audio_controller.hpp"
#include "grid_view.hpp"
#include "mixer_view.hpp"
#include "status_area.hpp"
#include "transport_bar.hpp"

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/mixer_model.hpp>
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
        settings_.setBounds(getLocalBounds().removeFromRight(160).reduced(2));
    }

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
    juce::TextButton settings_{"Audio settings..."};
};

// The window's content: the transport bar at the top (UI-1), the Grid in the
// middle with the mixer strips under its columns, then a line saying whether
// audio runs, and the problems status area (UI-22) at the bottom.
class MainView final : public juce::Component {
public:
    static constexpr int status_area_height = 90;
    static constexpr int audio_status_height = 28;

    MainView(engine::Engine& engine, engine::Project& project, GridModel& grid,
             MixerModel& mixer, AudioController& audio)
        : audio_(audio), transport_bar_(engine, project, grid), grid_(grid), mixer_(mixer),
          status_(audio.status_line()),
          problems_(engine)
    {
        addAndMakeVisible(transport_bar_);
        addAndMakeVisible(grid_);
        addAndMakeVisible(mixer_);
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
        status_.setBounds(area.removeFromBottom(audio_status_height));
        mixer_.setBounds(area.removeFromBottom(MixerView::preferred_height));
        grid_.setBounds(area);
    }

private:
    AudioController& audio_;
    TransportBar transport_bar_;
    GridView grid_;
    MixerView mixer_;
    StatusView status_;
    StatusArea problems_;
};

class MainWindow final : public juce::DocumentWindow {
public:
    MainWindow(engine::Engine& engine, engine::Project& project, GridModel& grid,
               MixerModel& mixer, AudioController& audio)
        : DocumentWindow(application_name,
                         juce::Desktop::getInstance().getDefaultLookAndFeel().findColour(
                             juce::ResizableWindow::backgroundColourId),
                         DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar(true);
        setContentOwned(new MainView(engine, project, grid, mixer, audio), false);
        setResizable(true, true);
        centreWithSize(1280, 760);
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
        audio_.start();
        window_ = std::make_unique<MainWindow>(engine_, *project_, *grid_, *mixer_, audio_);
    }

    void shutdown() override
    {
        // Stops the audio thread and releases the engine before anything else
        // goes away.
        window_.reset();
        audio_.stop();
        mixer_.reset();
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
        mixer_ = std::make_unique<MixerModel>(*project_, engine_);
    }

    juce::File project_folder_;
    std::unique_ptr<engine::Project> project_;
    // Declared before the audio, so it outlives the audio thread's callbacks.
    engine::Engine engine_;
    std::unique_ptr<GridModel> grid_;
    std::unique_ptr<MixerModel> mixer_;
    AudioController audio_{engine_, application_name.toStdString()};
    std::unique_ptr<MainWindow> window_;
};


} // namespace
} // namespace evenflow::app

// JUCE's macro expands to a main() that casts argv in a way clang flags.
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE("-Wcast-qual")
START_JUCE_APPLICATION(evenflow::app::Application)
JUCE_END_IGNORE_WARNINGS_GCC_LIKE
