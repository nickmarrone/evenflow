// SPDX-License-Identifier: AGPL-3.0-or-later

#include "browser_panel.hpp"

#include "groove_removal.hpp"

#include "juce_text.hpp"
#include "keyboard_focus.hpp"
#include "look_and_feel.hpp"
#include "one_off.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int margin = 8;
constexpr int gap = 4;
constexpr int field_height = 28;
constexpr int button_height = 24;
constexpr int row_height = 27;
constexpr int star_width = 24;
constexpr int line_height = 18;
constexpr int refreshes_per_second = 5;

const char* name_of(BrowserModel::Section section)
{
    switch (section) {
    case BrowserModel::Section::sounds: return "Sounds";
    case BrowserModel::Section::devices: return "Devices";
    case BrowserModel::Section::plugins: return "Plugins";
    case BrowserModel::Section::presets: return "Presets";
    case BrowserModel::Section::grooves: return "Grooves";
    case BrowserModel::Section::tunings: return "Tunings";
    case BrowserModel::Section::project: return "This Project";
    }
    return "";
}

void paint_star(juce::Graphics& g, juce::Point<float> centre, bool full, engine::Colour colour)
{
    juce::Path star;
    star.addStar(centre, 5, 2.8F, 6.5F);
    g.setColour(parts::to_juce(colour));
    if (full) {
        g.fillPath(star);
    } else {
        g.strokePath(star, juce::PathStrokeType(1.0F));
    }
}

} // namespace

BrowserPanel::BrowserPanel(BrowserModel& model, BrowserLibrary& library)
    : model_(model), library_(library)
{
    field_.setTitle("Search the browser");
    dress_field(field_, true);
    field_.setTextToShowWhenEmpty("Search", parts::to_juce(look::muted));
    field_.onTextChange = [this] { catch_up(); };
    field_.addKeyListener(this);
    addAndMakeVisible(field_);
    clear_.setTitle("Clear the search");
    clear_.onClick = [this] {
        field_.setText({}, juce::dontSendNotification);
        catch_up();
        field_.grabKeyboardFocus();
    };
    addChildComponent(clear_);
    for (std::size_t n = 0; n < buttons_.size(); ++n) {
        juce::TextButton& button = buttons_[n];
        const auto section = static_cast<Section>(n);
        button.setButtonText(name_of(section));
        button.setTitle(name_of(section));
        button.onClick = [this, section] { show_section(section); };
        addAndMakeVisible(button);
    }
    summary_.setTitle("How many are found");
    remark_.setTitle("Where the browser looks");
    remark_.setJustificationType(juce::Justification::centredRight);
    name_.setTitle("Chosen in the browser");
    about_.setTitle("About it");
    about_.setJustificationType(juce::Justification::topLeft);
    about_.setMinimumHorizontalScale(1.0F);
    summary_.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    name_.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    for (juce::Label* const label : {&summary_, &remark_, &name_, &about_}) {
        label->setBorderSize({});
        label->setColour(juce::Label::textColourId,
                         parts::to_juce(label == &remark_ || label == &about_ ? look::muted
                                                                             : look::ink));
        addAndMakeVisible(label);
    }
    remark_.setFont(parts::font(look::smallest_text));
    about_.setFont(parts::font());
    list_.setTitle("Found in the browser");
    list_.setRowHeight(row_height);
    list_.setColour(juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list_.addKeyListener(this);
    list_.addMouseListener(this, true);
    addAndMakeVisible(list_);
    folder_.setTooltip("Adds a folder with sounds; nothing outside of these is looked at");
    folder_.onClick = [this] { add_folder(); };
    folders_.setTitle("Folders of the browser");
    folders_.setTooltip("The folders that are there");
    folders_.onClick = [this] { show_folders(); };
    swap_.setTooltip("The arrows then try one after the other in place of what is selected");
    swap_.onClick = [this] { swap(!model_.swapping()); };
    put_.onClick = [this] { put(list_.getSelectedRow()); };
    tags_.setTooltip("Words of your own by which it is found, with commas between");
    tags_.onClick = [this] { edit_tags(); };
    for (juce::TextButton* const button : {&folder_, &folders_, &swap_, &put_, &tags_}) {
        addAndMakeVisible(button);
    }
    tag_field_.setTitle("Tags");
    dress_field(tag_field_, true);
    tag_field_.setTextToShowWhenEmpty("warm, for the end", parts::to_juce(look::muted));
    tag_field_.onReturnKey = [this] { keep_tags(true); };
    tag_field_.onEscapeKey = [this] { keep_tags(false); };
    tag_field_.onFocusLost = [this] { keep_tags(true); };
    addChildComponent(tag_field_);
    show_section(Section::sounds);
}

BrowserPanel::~BrowserPanel()
{
    stopTimer();
    tag_field_.onFocusLost = nullptr;
    field_.removeKeyListener(this);
    list_.removeKeyListener(this);
    list_.removeMouseListener(this);
}

void BrowserPanel::open()
{
    model_.look_again();
    if (model_.refresh()) {
        show_found(false);
    }
    startTimerHz(refreshes_per_second);
    set_refresh_ms(*this, 1000 / refreshes_per_second);
    if (field_.isShowing()) {
        field_.grabKeyboardFocus();
    }
}

void BrowserPanel::close()
{
    stopTimer();
    swap(false);
    if (on_left) {
        on_left();
    }
}

void BrowserPanel::go_to(const Found& found)
{
    swap(false);
    field_.setText({}, juce::dontSendNotification);
    catch_up();
    show_section(static_cast<Section>(found.section));
    chosen_key_ = found.key;
    show_found(false);
    list_.scrollToEnsureRowIsOnscreen(list_.getSelectedRow());
    if (field_.isShowing()) {
        field_.grabKeyboardFocus();
    }
}

void BrowserPanel::set_footer(juce::Component* footer, int height)
{
    footer_ = footer;
    footer_height_ = height;
    if (footer_ != nullptr) {
        addChildComponent(footer_);
    }
    resized();
}

void BrowserPanel::say(const std::string& message)
{
    if (on_message) {
        on_message(message);
    }
}

const BrowserModel::Item* BrowserPanel::chosen() const
{
    const int row = list_.getSelectedRow();
    return row >= 0 && static_cast<std::size_t>(row) < model_.size()
               ? &model_.item(static_cast<std::size_t>(row))
               : nullptr;
}

void BrowserPanel::timerCallback()
{
    catch_up();
    if (model_.refresh()) {
        show_found(false);
    } else {
        remark_.setText(utf8(model_.remark()), juce::dontSendNotification);
    }
    const std::string no = model_.swap_refused();
    swap_.setEnabled(no.empty() || model_.swapping());
    if (!no.empty()) {
        swap_.setTooltip(utf8(no));
    }
}

void BrowserPanel::catch_up()
{
    if (field_.getText() == searched_) {
        return;
    }
    searched_ = field_.getText();
    clear_.setVisible(searched_.isNotEmpty());
    model_.search(searched_.toStdString());
    show_found(true);
}

void BrowserPanel::show_section(Section section)
{
    model_.show(section);
    if (on_left) {
        on_left();
    }
    const bool sounds = section == Section::sounds;
    folder_.setVisible(sounds);
    folders_.setVisible(sounds);
    swap_.setVisible(sounds || section == Section::presets);
    swap_.setToggleState(model_.swapping(), juce::dontSendNotification);
    put_.setButtonText(section == Section::project ? "Go to it"
                       : section == Section::grooves || section == Section::tunings ? "Apply"
                       : sounds                      ? "Put it in"
                                                     : "Load");
    show_found(true);
    resized();
}

void BrowserPanel::show_found(bool from_the_top)
{
    for (std::size_t n = 0; n < buttons_.size(); ++n) {
        const auto section = static_cast<Section>(n);
        const auto count = model_.count(section);
        buttons_[n].setToggleState(section == model_.section(), juce::dontSendNotification);
        buttons_[n].setButtonText(juce::String(name_of(section))
                                  + (count ? "  " + juce::String(static_cast<int>(*count))
                                           : juce::String()));
    }
    summary_.setText(utf8(model_.summary()), juce::dontSendNotification);
    remark_.setText(utf8(model_.remark()), juce::dontSendNotification);
    int row = model_.size() == 0 ? -1 : 0;
    if (!from_the_top && !chosen_key_.empty()) {
        for (std::size_t n = 0; n < model_.size(); ++n) {
            if (model_.item(n).key == chosen_key_) {
                row = static_cast<int>(n);
                break;
            }
        }
    }
    {
        const juce::ScopedValueSetter<bool> settling(settling_, true);
        list_.updateContent();
        list_.selectRow(row, !from_the_top);
        if (row < 0) {
            list_.deselectAllRows();
        }
        if (from_the_top) {
            list_.scrollToEnsureRowIsOnscreen(0);
        }
    }
    list_.repaint();
    show_details();
}

void BrowserPanel::show_details()
{
    const BrowserModel::Item* const item = chosen();
    chosen_key_ = item != nullptr ? item->key : std::string();
    juce::String about;
    if (item != nullptr) {
        for (const std::string& line : item->about) {
            if (!line.empty()) {
                about << utf8(line) << "\n";
            }
        }
        const auto& tags = model_.marks(*item).tags;
        if (!tags.empty()) {
            juce::StringArray all;
            for (const std::string& tag : tags) {
                all.add(utf8(tag));
            }
            about << "Tags: " << all.joinIntoString(", ");
        }
    }
    name_.setText(item != nullptr ? utf8(item->name) : juce::String(), juce::dontSendNotification);
    about_.setText(about.trimEnd(), juce::dontSendNotification);
    put_.setEnabled(item != nullptr);
    tags_.setEnabled(item != nullptr && !item->key.empty());
}

void BrowserPanel::selectedRowsChanged(int row)
{
    if (settling_) {
        return;
    }
    show_details();
    just_chosen_ = true;
    const BrowserModel::Item* const item = row >= 0 ? chosen() : nullptr;
    if (item == nullptr) {
        return;
    }
    if (model_.swapping()) {
        const BrowserModel::Item tried = *item; // the edit may list them anew
        say(model_.try_item(tried));
    } else if (on_chosen) {
        on_chosen(*item);
    }
}

bool BrowserPanel::keyPressed(const juce::KeyPress& key, juce::Component* from)
{
    just_chosen_ = false;
    if (from == &field_) {
        catch_up(); // it tells of what was typed only after the next key, if that is fast
    }
    const int row = list_.getSelectedRow();
    if (key == juce::KeyPress::escapeKey) {
        if (model_.swapping()) {
            swap(false);
        } else if (field_.isEmpty()) {
            return false; // it is the window's
        } else {
            field_.setText({}, juce::dontSendNotification);
            catch_up();
        }
    } else if (key == juce::KeyPress::returnKey) {
        put(row);
    } else if (key == juce::KeyPress::downKey) {
        list_.selectRow(std::min(row + 1, getNumRows() - 1));
    } else if (key == juce::KeyPress::upKey) {
        list_.selectRow(std::max(row - 1, 0));
    } else if (key == juce::KeyPress(juce::KeyPress::F10Key, juce::ModifierKeys::shiftModifier, 0)) {
        show_menu(row, list_.localAreaToGlobal(list_.getRowPosition(std::max(row, 0), true)));
    } else {
        return false;
    }
    return true;
}

void BrowserPanel::put(int row)
{
    if (row < 0 || static_cast<std::size_t>(row) >= model_.size() || !on_put) {
        return;
    }
    if (model_.swapping()) {
        swap(false); // what was tried last stays
        return;
    }
    const BrowserModel::Item item = model_.item(static_cast<std::size_t>(row));
    on_put(item);
}

void BrowserPanel::swap(bool on)
{
    if (on == model_.swapping()) {
        return;
    }
    if (on) {
        if (const std::string no = model_.swap_refused(); !no.empty()) {
            say(no);
            return;
        }
        model_.start_swap();
        list_.grabKeyboardFocus();
    } else {
        model_.end_swap();
    }
    swap_.setToggleState(model_.swapping(), juce::dontSendNotification);
    show_found(false);
}

// ---- Favourites, tags and folders ---------------------------------------------------------

void BrowserPanel::toggle_favourite(int row)
{
    if (row < 0 || static_cast<std::size_t>(row) >= model_.size()) {
        return;
    }
    const BrowserModel::Item item = model_.item(static_cast<std::size_t>(row));
    if (item.key.empty()) {
        return;
    }
    say(model_.set_favourite(item, !model_.marks(item).favourite));
    if (model_.refresh()) {
        show_found(false);
    }
}

void BrowserPanel::edit_tags()
{
    const BrowserModel::Item* const item = chosen();
    if (item == nullptr || item->key.empty()) {
        return;
    }
    juce::StringArray tags;
    for (const std::string& tag : model_.marks(*item).tags) {
        tags.add(utf8(tag));
    }
    tag_field_.setText(tags.joinIntoString(", "), juce::dontSendNotification);
    tag_field_.setVisible(true);
    tag_field_.grabKeyboardFocus();
    tag_field_.selectAll();
}

void BrowserPanel::keep_tags(bool keep)
{
    if (!tag_field_.isVisible()) {
        return;
    }
    const std::string text = tag_field_.getText().toStdString();
    const bool had = tag_field_.hasKeyboardFocus(true);
    tag_field_.setVisible(false); // first, as this takes the keys from it
    if (const BrowserModel::Item* const item = chosen(); keep && item != nullptr) {
        say(model_.set_tags(BrowserModel::Item(*item), text));
        if (model_.refresh()) {
            show_found(false);
        }
    }
    if (had) {
        list_.grabKeyboardFocus();
    }
}

void BrowserPanel::show_menu(int row, juce::Rectangle<int> at)
{
    if (row < 0 || static_cast<std::size_t>(row) >= model_.size()) {
        return;
    }
    const juce::Component::SafePointer<BrowserPanel> self(this);
    const BrowserModel::Item& item = model_.item(static_cast<std::size_t>(row));
    juce::PopupMenu menu;
    menu.addItem(put_.getButtonText(), [self, row] {
        if (self != nullptr) {
            self->put(row);
        }
    });
    menu.addItem("Favourite", !item.key.empty(), model_.marks(item).favourite, [self, row] {
        if (self != nullptr) {
            self->toggle_favourite(row);
        }
    });
    menu.addItem("Tags...", !item.key.empty(), false, [self] {
        if (self != nullptr) {
            self->edit_tags();
        }
    });
    if (const auto* const groove = std::get_if<GroovesModel::Choice>(&item.what);
        groove != nullptr && GroovesModel::can_remove(*groove)) {
        menu.addSeparator();
        menu.addItem("Remove...", [self, choice = *groove] {
            if (self != nullptr) {
                remove_groove(*self, self->model_.grooves(), choice, [self](const std::string& said) {
                    self->say(said);
                    if (self->model_.refresh()) {
                        self->show_found(false);
                    }
                });
            }
        });
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(at));
}

void BrowserPanel::show_folders()
{
    const juce::Component::SafePointer<BrowserPanel> self(this);
    juce::PopupMenu menu;
    for (const std::filesystem::path& folder : library_.folders()) {
        juce::PopupMenu of;
        of.addItem("Take it out of the browser", [self, folder] {
            if (self != nullptr) {
                self->say(self->library_.remove_folder(folder));
                self->show_section(Section::sounds);
            }
        });
        menu.addSubMenu(utf8(engine::utf8(folder)), of);
    }
    if (library_.folders().empty()) {
        menu.addItem("No folder yet", false, false, [] {});
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&folders_));
}

void BrowserPanel::add_folder()
{
    chooser_ = std::make_unique<juce::FileChooser>("Add a folder with sounds to the browser");
    const juce::Component::SafePointer<BrowserPanel> self(this);
    chooser_->launchAsync(juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectDirectories,
                          [self](const juce::FileChooser& chooser) {
                              const juce::File folder = chooser.getResult();
                              if (self == nullptr || folder == juce::File()) {
                                  return;
                              }
                              self->say(self->library_.add_folder(path_of(folder)));
                              self->show_section(Section::sounds);
                          });
}

// ---- The mouse ----------------------------------------------------------------------------

void BrowserPanel::listBoxItemClicked(int row, const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu()) {
        show_menu(row, juce::Rectangle<int>(event.getScreenX(), event.getScreenY(), 1, 1));
    } else if (event.x < star_width) {
        toggle_favourite(row);
    } else if (const BrowserModel::Item* const item = chosen();
               item != nullptr && !std::exchange(just_chosen_, false) && on_chosen
               && !model_.swapping()) {
        on_chosen(*item);
    }
    just_chosen_ = false;
}

void BrowserPanel::listBoxItemDoubleClicked(int row, const juce::MouseEvent& event)
{
    if (event.x >= star_width) {
        put(row);
    }
}

void BrowserPanel::mouseDrag(const juce::MouseEvent& event)
{
    if (!event.originalComponent->isParentOf(&list_) && !list_.isParentOf(event.originalComponent)) {
        return;
    }
    if (dynamic_cast<const juce::ScrollBar*>(event.originalComponent) != nullptr) {
        return;
    }
    if (!dragged_ && event.getDistanceFromDragStart() > 5) {
        const auto from = event.getEventRelativeTo(&list_).getMouseDownPosition();
        const int row = list_.getRowContainingPosition(from.x, from.y);
        if (row < 0 || static_cast<std::size_t>(row) >= model_.size()) {
            return;
        }
        dragged_ = model_.item(static_cast<std::size_t>(row));
    }
    if (dragged_ && on_drag) {
        on_drag(Drag::over, *dragged_, event.getScreenPosition());
    }
}

void BrowserPanel::mouseUp(const juce::MouseEvent& event)
{
    if (const auto item = std::exchange(dragged_, std::nullopt); item && on_drag) {
        on_drag(Drag::drop, *item, event.getScreenPosition());
        on_drag(Drag::end, *item, event.getScreenPosition());
    }
}

// ---- How it looks -------------------------------------------------------------------------

juce::String BrowserPanel::getNameForRow(int row)
{
    if (row < 0 || static_cast<std::size_t>(row) >= model_.size()) {
        return {};
    }
    const BrowserModel::Item& item = model_.item(static_cast<std::size_t>(row));
    return utf8(item.name + ", " + item.right)
           + (model_.marks(item).favourite ? ", favourite" : "");
}

void BrowserPanel::paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool chosen)
{
    if (row < 0 || static_cast<std::size_t>(row) >= model_.size()) {
        return;
    }
    const BrowserModel::Item& item = model_.item(static_cast<std::size_t>(row));
    auto area = juce::Rectangle<int>(width, height).withTrimmedBottom(2);
    g.setColour(parts::to_juce(chosen ? look::ink : look::panel));
    g.fillRoundedRectangle(area.toFloat(), 2.0F);
    const auto star = area.removeFromLeft(star_width).toFloat().getCentre();
    if (!item.key.empty()) {
        const bool favourite = model_.marks(item).favourite;
        paint_star(g, star, favourite,
                   chosen ? look::ink_on_light : favourite ? look::ink : look::muted);
    }
    area.removeFromRight(6);
    const auto font = parts::font();
    const auto right = utf8(item.right);
    g.setFont(font);
    g.setColour(parts::to_juce(chosen ? look::ink_on_light : look::muted));
    const int right_width = std::min(area.getWidth() * 2 / 5,
                                     static_cast<int>(parts::width_of(right, font)) + 2);
    g.drawText(right, area.removeFromRight(right_width), juce::Justification::centredRight, true);
    area.removeFromRight(6);
    g.setColour(parts::to_juce(chosen ? look::ink_on_light : look::ink));
    g.setFont(parts::font(look::usual_text,
                          chosen ? parts::Weight::semi_bold : parts::Weight::regular));
    g.drawText(utf8(item.name), area, juce::Justification::centredLeft, true);
}

void BrowserPanel::paint(juce::Graphics& g)
{
    g.setColour(parts::to_juce(look::line));
    g.fillRect(getLocalBounds().withY(name_.getY() - 6).withHeight(1).reduced(margin, 0));
}

void BrowserPanel::resized()
{
    auto area = getLocalBounds().reduced(margin, 0);
    auto top = area.removeFromTop(field_height);
    field_.setBounds(top);
    clear_.setBounds(top.removeFromRight(field_height).reduced(4));
    area.removeFromTop(margin);
    // Two beside each other.
    for (std::size_t n = 0; n < buttons_.size(); n += 2) {
        auto line = area.removeFromTop(button_height);
        area.removeFromTop(gap);
        if (n + 1 == buttons_.size()) {
            buttons_[n].setBounds(line);
            break;
        }
        buttons_[n].setBounds(line.removeFromLeft((line.getWidth() - gap) / 2));
        line.removeFromLeft(gap);
        buttons_[n + 1].setBounds(line);
    }
    area.removeFromTop(gap);
    auto says = area.removeFromTop(line_height);
    summary_.setBounds(says.removeFromLeft(says.getWidth() / 2));
    remark_.setBounds(says);
    area.removeFromTop(gap);

    area.removeFromBottom(margin);
    if (footer_ != nullptr) {
        const bool shown = model_.section() == Section::sounds;
        footer_->setVisible(shown);
        if (shown) {
            footer_->setBounds(area.removeFromBottom(footer_height_));
            area.removeFromBottom(gap);
        }
    }
    auto does = area.removeFromBottom(button_height);
    put_.setBounds(does.removeFromLeft((does.getWidth() - gap) / 2));
    does.removeFromLeft(gap);
    tags_.setBounds(does);
    tag_field_.setBounds(put_.getBounds().getUnion(tags_.getBounds()));
    area.removeFromBottom(gap);
    about_.setBounds(area.removeFromBottom(3 * line_height));
    name_.setBounds(area.removeFromBottom(line_height));
    area.removeFromBottom(12);
    if (swap_.isVisible()) {
        swap_.setBounds(area.removeFromBottom(button_height));
        area.removeFromBottom(gap);
    }
    if (folder_.isVisible()) {
        auto line = area.removeFromBottom(button_height);
        folders_.setBounds(line.removeFromRight(32));
        line.removeFromRight(gap);
        folder_.setBounds(line);
        area.removeFromBottom(gap);
    }
    list_.setBounds(area);
}

} // namespace evenflow::app
