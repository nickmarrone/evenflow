// SPDX-License-Identifier: AGPL-3.0-or-later

#include "grid_view.hpp"

#include <filesystem>
#include <optional>
#include <string>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 30;
constexpr int header_height = 24;
constexpr int slot_height = 30;
constexpr int stop_height = 26;
constexpr int scene_width = 150;
constexpr int message_height = 24;
// A pending Slot blinks, on and off this many times a second.
constexpr juce::uint32 pending_blink_ms = 250;

const juce::String audio_files = "*.wav;*.wave";
const juce::String midi_files = "*.mid;*.midi";

} // namespace

GridView::GridView(GridModel& model) : model_(model)
{
    for (std::size_t track = 0; track < model_.track_count(); ++track) {
        auto button = std::make_unique<juce::TextButton>("Stop");
        button->setTooltip("Stops this track's clip");
        button->onClick = [this, track] { model_.stop(track); };
        addAndMakeVisible(*button);
        stop_buttons_.push_back(std::move(button));
    }
    message_.setColour(juce::Label::textColourId, juce::Colours::orange);
    addAndMakeVisible(message_);
    startTimerHz(refreshes_per_second);
}

GridView::~GridView()
{
    stopTimer();
}

juce::Rectangle<int> GridView::slot_bounds(Cell cell) const
{
    const int x = margin + static_cast<int>(cell.track) * (column_width + gap);
    const int y = margin + header_height + gap + static_cast<int>(cell.scene) * (slot_height + gap);
    return {x, y, column_width, slot_height};
}

juce::Rectangle<int> GridView::scene_bounds(std::size_t scene) const
{
    // After the last track's column, in the row of its Slots.
    const int x = margin + static_cast<int>(model_.track_count()) * (column_width + gap);
    const int y = margin + header_height + gap + static_cast<int>(scene) * (slot_height + gap);
    return {x, y, scene_width, slot_height};
}

std::optional<std::size_t> GridView::scene_at(juce::Point<int> point) const
{
    for (std::size_t scene = 0; scene < model_.scene_count(); ++scene) {
        if (scene_bounds(scene).contains(point)) {
            return scene;
        }
    }
    return std::nullopt;
}

std::optional<GridView::Cell> GridView::cell_at(juce::Point<int> point) const
{
    for (std::size_t track = 0; track < model_.track_count(); ++track) {
        for (std::size_t scene = 0; scene < model_.scene_count(); ++scene) {
            if (slot_bounds({track, scene}).contains(point)) {
                return Cell{track, scene};
            }
        }
    }
    return std::nullopt;
}

void GridView::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId));
    g.setFont(juce::FontOptions(14.0f));

    // Each Scene's launch control: its number and name (GRID-10, GRID-12).
    for (std::size_t scene = 0; scene < model_.scene_count(); ++scene) {
        const auto bounds = scene_bounds(scene).toFloat();
        g.setColour(juce::Colours::dimgrey);
        g.fillRoundedRectangle(bounds, 3.0f);
        g.setColour(juce::Colours::white);
        g.drawText(juce::String::fromUTF8("\xe2\x96\xb6 ")
                       + juce::String::fromUTF8(model_.scene_label(scene).c_str()),
                   bounds.reduced(8.0f, 0.0f), juce::Justification::centredLeft, true);
    }

    for (std::size_t track = 0; track < model_.track_count(); ++track) {
        const auto first = slot_bounds({track, 0});
        g.setColour(juce::Colours::white);
        g.drawText(juce::String::fromUTF8(model_.track_name(track).c_str()),
                   first.withY(margin).withHeight(header_height), juce::Justification::centred);

        for (std::size_t scene = 0; scene < model_.scene_count(); ++scene) {
            const auto bounds = slot_bounds({track, scene}).toFloat();
            const auto slot = model_.slot(track, scene);
            if (!slot.filled) {
                g.setColour(juce::Colours::grey.withAlpha(0.5f));
                g.drawRoundedRectangle(bounds.reduced(0.5f), 3.0f, 1.0f);
                continue;
            }
            // A launched clip blinks until its boundary (GRID-5, UI-3).
            const bool blink_on =
                juce::Time::getMillisecondCounter() / pending_blink_ms % 2 == 0;
            g.setColour(slot.playing                ? juce::Colours::seagreen
                        : slot.pending && blink_on ? juce::Colours::darkorange
                                                    : juce::Colours::steelblue);
            g.fillRoundedRectangle(bounds, 3.0f);
            if (slot.pending && slot.playing) {
                // Launched again while playing: it restarts at the boundary.
                g.setColour(blink_on ? juce::Colours::darkorange : juce::Colours::seagreen);
                g.drawRoundedRectangle(bounds.reduced(1.0f), 3.0f, 2.0f);
            }
            if (slot.playing) {
                // How far through the clip (UI-3).
                const auto bar = bounds.reduced(3.0f).removeFromBottom(3.0f);
                g.setColour(juce::Colours::white.withAlpha(0.8f));
                g.fillRect(bar.withWidth(bar.getWidth() * static_cast<float>(slot.progress)));
            }
            g.setColour(juce::Colours::white);
            const juce::String marker = slot.playing ? juce::String::fromUTF8("\xe2\x96\xb6 ")
                                                     : juce::String::fromUTF8("\xe2\x96\xb7 ");
            g.drawText(marker + juce::String::fromUTF8(slot.name.c_str()),
                       bounds.reduced(8.0f, 0.0f), juce::Justification::centredLeft, true);
        }
    }
}

void GridView::resized()
{
    for (std::size_t track = 0; track < stop_buttons_.size(); ++track) {
        const auto below = slot_bounds({track, model_.scene_count()});
        stop_buttons_[track]->setBounds(below.withHeight(stop_height));
    }
    message_.setBounds(getLocalBounds().reduced(margin, 0).removeFromBottom(message_height));
}

void GridView::mouseDown(const juce::MouseEvent& event)
{
    if (const auto scene = scene_at(event.getPosition())) {
        if (!event.mods.isPopupMenu()) {
            model_.launch_scene(*scene);
        }
        return;
    }
    const auto cell = cell_at(event.getPosition());
    if (!cell) {
        return;
    }
    if (event.mods.isPopupMenu()) {
        show_menu(*cell);
    } else if (model_.slot(cell->track, cell->scene).filled) {
        model_.launch(cell->track, cell->scene);
    } else if (model_.is_midi_track(cell->track)) {
        // An empty Slot of a MIDI Track makes an empty clip; the menu imports a file.
        message_.setText(juce::String::fromUTF8(model_.create_midi_clip(cell->track, cell->scene).c_str()),
                         juce::dontSendNotification);
        repaint();
    } else {
        choose_file(*cell);
    }
}

void GridView::show_menu(Cell cell)
{
    const bool filled = model_.slot(cell.track, cell.scene).filled;
    juce::PopupMenu menu;
    menu.addItem("Launch", filled, false, [this, cell] { model_.launch(cell.track, cell.scene); });
    if (filled) {
        // The clip's own launch quantization, or Global (TR-11).
        const auto own = model_.clip_launch_quantization(cell.track, cell.scene);
        juce::PopupMenu quantization;
        const std::string global =
            "Global (" + launch_quantization_name(model_.launch_quantization()) + ")";
        quantization.addItem(juce::String::fromUTF8(global.c_str()), true, !own.has_value(),
                             [this, cell] {
                                 model_.set_clip_launch_quantization(cell.track, cell.scene,
                                                                     std::nullopt);
                             });
        for (const engine::LaunchQuantization choice : launch_quantization_choices()) {
            const std::string name = launch_quantization_name(choice);
            quantization.addItem(juce::String::fromUTF8(name.c_str()), true, own == choice,
                                 [this, cell, choice] {
                                     model_.set_clip_launch_quantization(cell.track, cell.scene,
                                                                         choice);
                                 });
        }
        menu.addSubMenu("Launch quantization", quantization);
    }
    if (model_.is_midi_track(cell.track)) {
        menu.addItem("New MIDI clip", [this, cell] {
            message_.setText(
                juce::String::fromUTF8(model_.create_midi_clip(cell.track, cell.scene).c_str()),
                juce::dontSendNotification);
            repaint();
        });
        menu.addItem("Import MIDI file...", [this, cell] { choose_file(cell); });
    } else {
        menu.addItem("Import audio file...", [this, cell] { choose_file(cell); });
    }
    menu.addItem("Remove clip", filled, false, [this, cell] {
        model_.remove_clip(cell.track, cell.scene);
        repaint();
    });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this));
}

void GridView::choose_file(Cell cell)
{
    const bool midi = model_.is_midi_track(cell.track);
    chooser_ = std::make_unique<juce::FileChooser>(
        midi ? "Import a MIDI file into the Slot" : "Import an audio file into the Slot",
        juce::File(), midi ? midi_files : audio_files);
    chooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this, cell](const juce::FileChooser& chooser) {
            const juce::File file = chooser.getResult();
            if (file != juce::File()) {
                import(cell, file);
            }
        });
}

void GridView::import(Cell cell, const juce::File& file)
{
    const juce::String path = file.getFullPathName();
    const std::string problem =
        model_.import_file(cell.track, cell.scene,
                           std::filesystem::path(reinterpret_cast<const char8_t*>(path.toRawUTF8())));
    message_.setText(juce::String::fromUTF8(problem.c_str()), juce::dontSendNotification);
    repaint();
}

bool GridView::isInterestedInFileDrag(const juce::StringArray& files)
{
    return files.size() == 1;
}

void GridView::filesDropped(const juce::StringArray& files, int x, int y)
{
    if (const auto cell = cell_at({x, y}); cell && files.size() == 1) {
        import(*cell, juce::File(files[0]));
    }
}

void GridView::timerCallback()
{
    model_.refresh();
    repaint();
}

} // namespace evenflow::app
