// SPDX-License-Identifier: AGPL-3.0-or-later

// The Evenflow application: a window with the File menu, the Project, the
// engine, and the JACK client that connects the engine to the audio device
// (IO-1). Closing the window stops the JACK client, which releases the engine,
// before the app exits.

#include "audio_controller.hpp"
#include "grid_view.hpp"
#include "mixer_view.hpp"
#include "status_area.hpp"
#include "transport_bar.hpp"

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/version.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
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

    StatusArea& problems() { return problems_; }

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

// The commands of the File menu (PRJ-1, PRJ-11).
enum CommandId : juce::CommandID {
    open_command = 0x2001,
    save_command,
    save_as_command,
};

// The menu bar: File, with Open, Save, Save As and Quit.
class MenuBar final : public juce::MenuBarModel {
public:
    explicit MenuBar(juce::ApplicationCommandManager& commands) : commands_(commands)
    {
        setApplicationCommandManagerToWatch(&commands_);
    }

    juce::StringArray getMenuBarNames() override { return {"File"}; }

    juce::PopupMenu getMenuForIndex(int, const juce::String&) override
    {
        juce::PopupMenu menu;
        menu.addCommandItem(&commands_, open_command);
        menu.addSeparator();
        menu.addCommandItem(&commands_, save_command);
        menu.addCommandItem(&commands_, save_as_command);
        menu.addSeparator();
        menu.addCommandItem(&commands_, juce::StandardApplicationCommandIDs::quit);
        return menu;
    }

    void menuItemSelected(int, int) override {}

private:
    juce::ApplicationCommandManager& commands_;
};

class MainWindow final : public juce::DocumentWindow {
public:
    MainWindow(engine::Engine& engine, ProjectSession& session, AudioController& audio,
               juce::ApplicationCommandManager& commands, juce::MenuBarModel& menu)
        : DocumentWindow(application_name,
                         juce::Desktop::getInstance().getDefaultLookAndFeel().findColour(
                             juce::ResizableWindow::backgroundColourId),
                         DocumentWindow::allButtons),
          engine_(engine), session_(session), audio_(audio)
    {
        setUsingNativeTitleBar(true);
        setMenuBar(&menu);
        addKeyListener(commands.getKeyMappings());
        show_project();
        setResizable(true, true);
        centreWithSize(1280, 760);
        setVisible(true);
    }

    ~MainWindow() override { setMenuBar(nullptr); }

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;
    MainWindow(MainWindow&&) = delete;
    MainWindow& operator=(MainWindow&&) = delete;

    // Drops the view, which refers to the session's Project and models, before
    // they are replaced.
    void hide_project() { clearContentComponent(); }

    // Builds the view over the session's Project.
    void show_project()
    {
        // The old view goes first: it unhooks itself from the audio status.
        clearContentComponent();
        autosave_error_.reset(); // the new view has no problems yet
        setContentOwned(new MainView(engine_, session_.project(), session_.grid(),
                                     session_.mixer(), audio_),
                        false);
        show_title();
    }

    // Says in the status area why the last autosave failed, or no longer, if
    // `error` is empty (UI-22).
    void show_autosave_error(const std::optional<std::string>& error)
    {
        if (error == autosave_error_) {
            return;
        }
        autosave_error_ = error;
        auto* view = dynamic_cast<MainView*>(getContentComponent());
        if (view == nullptr) {
            return;
        }
        if (error) {
            view->problems().report({engine::ProblemKind::autosave, 0, 0},
                                    "Could not autosave the Project: " + *error);
        } else {
            view->problems().resolve(engine::ProblemKind::autosave);
        }
    }

    void show_title()
    {
        setName(juce::String::fromUTF8(session_.title().c_str()) + " - " + application_name);
    }

    void closeButtonPressed() override
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }

private:
    engine::Engine& engine_;
    ProjectSession& session_;
    AudioController& audio_;
    std::optional<std::string> autosave_error_;
};

std::filesystem::path path_of(const juce::File& file)
{
    return {reinterpret_cast<const char8_t*>(file.getFullPathName().toRawUTF8())};
}

juce::File file_of(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return juce::File(juce::String::fromUTF8(reinterpret_cast<const char*>(text.c_str())));
}

class Application final : public juce::JUCEApplication, private juce::Timer {
public:
    const juce::String getApplicationName() override { return application_name; }
    const juce::String getApplicationVersion() override
    {
        return juce::String(std::string(engine::version()));
    }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise(const juce::String&) override
    {
        // Until its first Save As, the new Project keeps the media it imports
        // (AUD-2) in a new folder in the temporary directory.
        scratch_folder_ = juce::File::getSpecialLocation(juce::File::tempDirectory)
                              .getNonexistentChildFile("Evenflow Project", "", false);
        (void)scratch_folder_.createDirectory();
        session_ = std::make_unique<ProjectSession>(engine_, path_of(scratch_folder_));
        audio_.start();
        commands_.registerAllCommandsForTarget(this);
        menu_ = std::make_unique<MenuBar>(commands_);
        window_ = std::make_unique<MainWindow>(engine_, *session_, audio_, commands_, *menu_);
        startTimer(1000); // autosave checks its interval (PRJ-20)
    }

    void shutdown() override
    {
        // Stops the audio thread and releases the engine before anything else
        // goes away.
        stopTimer();
        chooser_.reset();
        window_.reset();
        menu_.reset();
        audio_.stop();
        session_.reset();
        // Media imported into a Project never saved goes with the app; nothing
        // asks to save first yet.
        scratch_folder_.deleteRecursively();
    }

    void systemRequestedQuit() override { quit(); }

    // ---- The File menu (ApplicationCommandTarget) ---------------------------

    void getAllCommands(juce::Array<juce::CommandID>& commands) override
    {
        JUCEApplication::getAllCommands(commands);
        commands.addArray({open_command, save_command, save_as_command});
    }

    void getCommandInfo(juce::CommandID id, juce::ApplicationCommandInfo& info) override
    {
        const auto command = juce::ModifierKeys::commandModifier;
        switch (id) {
        case open_command:
            info.setInfo("Open...", "Opens a Project folder", "File", 0);
            info.addDefaultKeypress('o', command);
            break;
        case save_command:
            info.setInfo("Save", "Saves the Project into its folder", "File", 0);
            info.addDefaultKeypress('s', command);
            break;
        case save_as_command:
            info.setInfo("Save As...", "Saves the Project into a new folder", "File", 0);
            info.addDefaultKeypress('s', command | juce::ModifierKeys::shiftModifier);
            break;
        default:
            JUCEApplication::getCommandInfo(id, info);
            break;
        }
    }

    bool perform(const InvocationInfo& info) override
    {
        switch (info.commandID) {
        case open_command:
            choose_project_to_open();
            return true;
        case save_command:
            save();
            return true;
        case save_as_command:
            choose_folder_to_save_as();
            return true;
        default:
            return JUCEApplication::perform(info);
        }
    }

private:
    static void show_error(const juce::String& title, const std::exception& error)
    {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, title,
                                               juce::String::fromUTF8(error.what()));
    }

    // Where the choosers start: beside the open Project, or in Documents.
    juce::File start_folder() const
    {
        if (session_->untitled()) {
            return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
        }
        return file_of(session_->project().folder()).getParentDirectory();
    }

    void choose_project_to_open()
    {
        chooser_ = std::make_unique<juce::FileChooser>("Open a Project folder", start_folder(),
                                                       "project.json");
        chooser_->launchAsync(juce::FileBrowserComponent::openMode |
                                  juce::FileBrowserComponent::canSelectFiles |
                                  juce::FileBrowserComponent::canSelectDirectories,
                              [this](const juce::FileChooser& chooser) {
                                  const juce::File chosen = chooser.getResult();
                                  if (chosen != juce::File{}) {
                                      // The folder, or its project.json.
                                      open(chosen.isDirectory() ? chosen
                                                                : chosen.getParentDirectory());
                                  }
                              });
    }

    // Once a second: snapshots on this thread, writes on a background one.
    void timerCallback() override
    {
        session_->poll_autosave();
        window_->show_autosave_error(session_->autosaver().last_error());
    }

    // A Project with a recovery copy newer than its saved document asks first
    // (PRJ-21): restore the copy, open the saved version, or both.
    void open(const juce::File& folder)
    {
        if (!ProjectSession::has_recovery(path_of(folder))) {
            open_with(folder, false);
            return;
        }
        const auto options =
            juce::MessageBoxOptions()
                .withIconType(juce::MessageBoxIconType::QuestionIcon)
                .withTitle("Recover unsaved changes?")
                .withMessage("Evenflow found a recovery copy of this Project that is newer "
                             "than the last save. Restore it, open the saved version, or open "
                             "the saved version and show the recovery folder?")
                .withButton("Restore", 1)
                .withButton("Open saved", 2)
                .withButton("Show both", 3)
                .withButton("Cancel", 0);
        juce::AlertWindow::showAsync(options, [this, folder](int choice) {
            if (choice == 1) {
                open_with(folder, true);
            } else if (choice == 2 || choice == 3) {
                open_with(folder, false);
                if (choice == 3) {
                    // The copy is a Project document: shown beside the saved one.
                    folder.getChildFile("autosave").revealToUser();
                }
            }
        });
    }

    void open_with(const juce::File& folder, bool recovered)
    {
        window_->hide_project();
        try {
            if (recovered) {
                session_->open_recovered(path_of(folder));
            } else {
                session_->open(path_of(folder));
            }
        } catch (const std::exception& error) {
            show_error("Could not open the Project", error);
        }
        // The opened Project, or, if it could not be opened, the one before.
        window_->show_project();
    }

    void save()
    {
        if (session_->untitled()) {
            choose_folder_to_save_as();
            return;
        }
        try {
            session_->save();
        } catch (const std::exception& error) {
            show_error("Could not save the Project", error);
        }
    }

    void choose_folder_to_save_as()
    {
        chooser_ = std::make_unique<juce::FileChooser>(
            "Save the Project as a new folder", start_folder().getChildFile("New Project"));
        chooser_->launchAsync(juce::FileBrowserComponent::saveMode |
                                  juce::FileBrowserComponent::canSelectFiles,
                              [this](const juce::FileChooser& chooser) {
                                  const juce::File chosen = chooser.getResult();
                                  if (chosen == juce::File{}) {
                                      return;
                                  }
                                  try {
                                      session_->save_as(path_of(chosen));
                                      window_->show_title();
                                  } catch (const std::exception& error) {
                                      show_error("Could not save the Project", error);
                                  }
                              });
    }

    juce::File scratch_folder_;
    // Declared before the audio, so it outlives the audio thread's callbacks.
    engine::Engine engine_;
    std::unique_ptr<ProjectSession> session_;
    AudioController audio_{engine_, application_name.toStdString()};
    juce::ApplicationCommandManager commands_;
    std::unique_ptr<MenuBar> menu_;
    std::unique_ptr<MainWindow> window_;
    std::unique_ptr<juce::FileChooser> chooser_;
};


} // namespace
} // namespace evenflow::app

// JUCE's macro expands to a main() that casts argv in a way clang flags.
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE("-Wcast-qual")
START_JUCE_APPLICATION(evenflow::app::Application)
JUCE_END_IGNORE_WARNINGS_GCC_LIKE
