// SPDX-License-Identifier: AGPL-3.0-or-later

#include "plugin_settings_page.hpp"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int row_height = 28;
constexpr int disabled_row_height = 50;
constexpr int gap = 6;
constexpr int button_width = 110;

juce::String text_of(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return juce::String::fromUTF8(reinterpret_cast<const char*>(text.c_str()));
}

std::filesystem::path path_of(const juce::File& file)
{
    return {reinterpret_cast<const char8_t*>(file.getFullPathName().toRawUTF8())};
}

// Space plays and stops from wherever the user last clicked, so a click on a
// button does not make the button take the space bar.
void never_take_focus(juce::Component& component)
{
    component.setWantsKeyboardFocus(false);
    component.setMouseClickGrabsKeyboardFocus(false);
}

} // namespace

// The folder rows and the disabled plugin rows, rebuilt whenever the model
// changes.
class PluginSettingsPage::Content final : public juce::Component {
public:
    explicit Content(PluginSettingsPage& page) : page_(page) { never_take_focus(*this); }

    void rebuild(int width)
    {
        width_ = width;
        removeAllChildren();
        owned_.clear();
        const auto& model = page_.model_;
        int y = 0;
        header("Folders scanned", y);
        const auto rows = model.folders();
        for (std::size_t row = 0; row < rows.size(); ++row) {
            folder_row(row, rows[row], y);
        }
        y += gap * 2;
        header("Plugins disabled because they crashed or hung the scan", y);
        if (model.disabled().empty()) {
            auto& none = make<juce::Label>(y, row_height, juce::String(),
                                           "None. A plugin file that crashes or hangs the scan "
                                           "twice is listed here.");
            none.setColour(juce::Label::textColourId, juce::Colours::grey);
        }
        for (std::size_t row = 0; row < model.disabled().size(); ++row) {
            disabled_row(row, model.disabled()[row], y);
        }
        y += gap * 2;
        sandbox_section(y);
        setSize(width_, y + gap);
    }

private:
    template <class T, class... Args>
    T& make(int y, int height, Args&&... args)
    {
        auto* item = new T(std::forward<Args>(args)...);
        owned_.add(item);
        addAndMakeVisible(item);
        item->setBounds(0, y, width_, height);
        if (auto* button = dynamic_cast<juce::Button*>(item)) {
            never_take_focus(*button);
        }
        return *item;
    }

    void header(const juce::String& title, int& y)
    {
        auto& label = make<juce::Label>(y, row_height, juce::String(), title);
        label.setFont(juce::FontOptions(16.0f, juce::Font::bold));
        y += row_height + gap;
    }

    void folder_row(std::size_t row, const PluginSettingsModel::FolderRow& folder, int& y)
    {
        auto& use = make<juce::ToggleButton>(
            y, row_height,
            text_of(folder.path) + (folder.exists ? "" : "   (not found on this computer)"));
        use.setBounds(0, y, width_ - button_width - gap, row_height);
        use.setToggleState(folder.enabled, juce::dontSendNotification);
        if (!folder.exists) {
            use.setColour(juce::ToggleButton::textColourId, juce::Colours::grey);
        }
        use.onClick = [this, row, &use] {
            const bool on = use.getToggleState();
            page_.act([this, row, on] { return page_.model_.set_folder_enabled(row, on); });
        };
        if (folder.standard) {
            auto& tag = make<juce::Label>(y, row_height, juce::String(), "standard folder");
            tag.setBounds(width_ - button_width, y, button_width, row_height);
            tag.setColour(juce::Label::textColourId, juce::Colours::grey);
        } else {
            auto& remove = make<juce::TextButton>(y, row_height, "Remove");
            remove.setBounds(width_ - button_width, y, button_width, row_height);
            remove.onClick = [this, row] {
                page_.act([this, row] { return page_.model_.remove_folder(row); });
            };
        }
        y += row_height + gap;
    }

    // How plugins are spread over Sandbox processes (PLG-10): the mode, and a
    // switch on each plugin found to run it alone.
    void sandbox_section(int& y)
    {
        const auto& model = page_.model_;
        header("Sandboxes", y);
        auto& help = make<juce::Label>(y, 3 * row_height, juce::String(),
                                       juce::String::fromUTF8(model.sandbox_help().c_str()));
        help.setFont(juce::FontOptions(12.0f));
        help.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        y += 3 * row_height + gap;

        auto& label = make<juce::Label>(y, row_height, juce::String(), "Run plugins in");
        label.setBounds(0, y, 120, row_height);
        auto& mode = make<juce::ComboBox>(y, row_height);
        mode.setBounds(130, y, 220, row_height);
        mode.addItem("One shared process", 1);
        mode.addItem("A process for each vendor", 2);
        mode.addItem("A process for each plugin", 3);
        mode.setSelectedId(mode_id(model.sandbox_mode()), juce::dontSendNotification);
        never_take_focus(mode);
        mode.onChange = [this, &mode] {
            const auto chosen = mode_of(mode.getSelectedId());
            page_.act([this, chosen] { return page_.model_.set_sandbox_mode(chosen); });
        };
        y += row_height + gap;

        const auto rows = model.sandbox_rows();
        if (rows.empty()) {
            auto& none = make<juce::Label>(y, row_height, juce::String(),
                                           "No plugins found yet. Run a scan to list them.");
            none.setColour(juce::Label::textColourId, juce::Colours::grey);
            y += row_height + gap;
        }
        for (std::size_t row = 0; row < rows.size(); ++row) {
            const auto& plugin = rows[row];
            juce::String text = juce::String::fromUTF8(plugin.name.c_str());
            text += plugin.key.format == engine::PluginFormat::clap ? "  (CLAP)" : "  (VST3)";
            if (!plugin.vendor.empty()) {
                text += "  by " + juce::String::fromUTF8(plugin.vendor.c_str());
            }
            if (!plugin.found) {
                text += "   (not found by the last scan)";
            }
            auto& alone = make<juce::ToggleButton>(y, row_height, text + "  -  run alone");
            alone.setToggleState(plugin.alone, juce::dontSendNotification);
            if (!plugin.found) {
                alone.setColour(juce::ToggleButton::textColourId, juce::Colours::grey);
            }
            alone.onClick = [this, row, &alone] {
                const bool on = alone.getToggleState();
                page_.act([this, row, on] { return page_.model_.set_run_alone(row, on); });
            };
            y += row_height + gap;
        }
    }

    static int mode_id(engine::SandboxMode mode)
    {
        return mode == engine::SandboxMode::shared ? 1
               : mode == engine::SandboxMode::by_vendor ? 2
                                                        : 3;
    }
    static engine::SandboxMode mode_of(int id)
    {
        return id == 2 ? engine::SandboxMode::by_vendor
               : id == 3 ? engine::SandboxMode::each_alone
                         : engine::SandboxMode::shared;
    }

    void disabled_row(std::size_t row, const PluginSettingsModel::DisabledRow& plugin, int& y)
    {
        const int text_width = width_ - button_width - gap;
        auto& file = make<juce::Label>(y, row_height, juce::String(), text_of(plugin.file));
        file.setBounds(0, y, text_width, row_height);
        file.setFont(juce::FontOptions(14.0f, juce::Font::bold));
        auto& why = make<juce::Label>(y, row_height, juce::String(), juce::String(plugin.reason));
        why.setBounds(0, y + row_height - 6, text_width, row_height - 4);
        why.setFont(juce::FontOptions(12.0f));
        why.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        auto& enable = make<juce::TextButton>(y, row_height, "Enable");
        enable.setBounds(width_ - button_width, y, button_width, row_height);
        enable.setEnabled(!page_.model_.scanning());
        enable.onClick = [this, row] {
            page_.act([this, row] { return page_.model_.enable(row); });
        };
        y += disabled_row_height + gap;
    }

    PluginSettingsPage& page_;
    juce::OwnedArray<juce::Component> owned_;
    int width_ = preferred_width;
};

PluginSettingsPage::PluginSettingsPage(PluginSettingsModel& model)
    : model_(model), content_(std::make_unique<Content>(*this))
{
    never_take_focus(*this);
    for (auto* button : {&add_, &rescan_, &clean_}) {
        addAndMakeVisible(*button);
        never_take_focus(*button);
    }
    help_.setText("Rescan looks again, and skips files that have not changed. Clean rescan "
                  "forgets what earlier scans found and scans every file again, including the "
                  "ones disabled below.",
                  juce::dontSendNotification);
    help_.setFont(juce::FontOptions(12.0f));
    help_.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    status_.setFont(juce::FontOptions(14.0f));
    note_.setColour(juce::Label::textColourId, juce::Colours::orange);
    for (auto* label : {&help_, &status_, &note_}) {
        addAndMakeVisible(*label);
    }
    addChildComponent(bar_);
    never_take_focus(view_);
    view_.setViewedComponent(content_.get(), false);
    view_.setScrollBarsShown(true, false);
    addAndMakeVisible(view_);

    add_.onClick = [this] { choose_folder(); };
    rescan_.onClick = [this] { act([this] { return model_.rescan(false); }); };
    clean_.onClick = [this] { act([this] { return model_.rescan(true); }); };

    if (!model_.load_trouble().empty()) {
        say("The saved plugin settings could not be read, so the defaults are used: "
            + model_.load_trouble());
    }
    setSize(preferred_width, preferred_height);
    refresh();
    startTimer(250);
}

PluginSettingsPage::~PluginSettingsPage()
{
    stopTimer();
    view_.setViewedComponent(nullptr, false);
}

void PluginSettingsPage::resized()
{
    auto area = getLocalBounds().reduced(12);
    auto top = area.removeFromTop(row_height);
    add_.setBounds(top.removeFromLeft(button_width + 20));
    top.removeFromLeft(gap * 2);
    rescan_.setBounds(top.removeFromLeft(button_width));
    top.removeFromLeft(gap);
    clean_.setBounds(top.removeFromLeft(button_width));
    area.removeFromTop(gap);
    help_.setBounds(area.removeFromTop(36));
    status_.setBounds(area.removeFromTop(row_height));
    bar_.setBounds(area.removeFromTop(8));
    area.removeFromTop(gap);
    note_.setBounds(area.removeFromBottom(row_height));
    view_.setBounds(area);
    content_->rebuild(std::max(200, view_.getMaximumVisibleWidth() - 4));
}

void PluginSettingsPage::refresh()
{
    content_->rebuild(std::max(200, view_.getMaximumVisibleWidth() - 4));
    update_status();
}

void PluginSettingsPage::update_status()
{
    const bool scanning = model_.scanning();
    juce::String text = juce::String(model_.scan_status());
    if (model_.needs_rescan() && !scanning) {
        text += (text.isEmpty() ? "" : "   ") + juce::String("Folders or plugins changed: rescan to apply.");
    }
    status_.setText(text, juce::dontSendNotification);
    bar_.setVisible(scanning);
    rescan_.setEnabled(!scanning);
    clean_.setEnabled(!scanning);
}

void PluginSettingsPage::timerCallback()
{
    try {
        const bool scanning = model_.scanning();
        if (scanning != was_scanning_) {
            was_scanning_ = scanning;
            refresh(); // the disabled list and the Enable buttons
        } else {
            update_status();
        }
    } catch (const std::exception&) {
        // Nothing to do: the next tick tries again.
    }
}

void PluginSettingsPage::say(const std::string& message)
{
    note_.setText(juce::String::fromUTF8(message.c_str()), juce::dontSendNotification);
}

template <class Action>
void PluginSettingsPage::act(Action&& action)
{
    std::string message;
    try {
        message = action();
    } catch (const std::exception& problem) {
        message = std::string("Something went wrong: ") + problem.what();
    } catch (...) {
        message = "Something went wrong.";
    }
    say(message);
    was_scanning_ = model_.scanning();
    // The row that was clicked is replaced, so not while its callback runs.
    juce::MessageManager::callAsync([safe = juce::Component::SafePointer<PluginSettingsPage>(this)] {
        if (safe != nullptr) {
            safe->refresh();
        }
    });
}

void PluginSettingsPage::choose_folder()
{
    chooser_ = std::make_unique<juce::FileChooser>(
        "Add a plugin folder", juce::File::getSpecialLocation(juce::File::userHomeDirectory));
    chooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
        [safe = juce::Component::SafePointer<PluginSettingsPage>(this)](
            const juce::FileChooser& chooser) {
            const juce::File chosen = chooser.getResult();
            if (safe == nullptr || chosen == juce::File{}) {
                return;
            }
            const std::filesystem::path folder = path_of(chosen);
            safe->act([page = safe.getComponent(), folder] {
                return page->model_.add_folder(folder);
            });
        });
}

PluginSettingsWindow::PluginSettingsWindow(PluginSettingsModel& model, juce::KeyListener* keys)
    : DocumentWindow("Plugin settings",
                     juce::Desktop::getInstance().getDefaultLookAndFeel().findColour(
                         juce::ResizableWindow::backgroundColourId),
                     DocumentWindow::closeButton)
{
    page_ = new PluginSettingsPage(model);
    setContentOwned(page_, true);
    setUsingNativeTitleBar(true);
    setResizable(true, false);
    if (keys != nullptr) {
        addKeyListener(keys);
    }
    centreWithSize(getWidth(), getHeight());
    setVisible(true);
}

} // namespace evenflow::app
