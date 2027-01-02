// SPDX-License-Identifier: AGPL-3.0-or-later

#include "controller_map_view.hpp"

#include "choice_box.hpp"
#include "keyboard_focus.hpp"
#include "one_off.hpp"
#include "parts.hpp"
#include "remove_button.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int help_width = 236;
constexpr int gap = 6;
constexpr int head_height = 30;
constexpr int row_height = 29;

// The columns: where each begins, and what it is called.
constexpr int control_at = 12;
constexpr int port_at = 150;
constexpr int moves_at = 300;
constexpr int from_at = 540;
constexpr int to_at = 614;
constexpr int mode_at = 688;
constexpr int kept_at = 822;
constexpr int passes_at = 902;
constexpr int now_at = 982;
constexpr int least_width = 1160;
constexpr std::array columns{
    std::pair{control_at, "Control"}, std::pair{port_at, "Port"},     std::pair{moves_at, "Moves"},
    std::pair{from_at, "From"},       std::pair{to_at, "to"},         std::pair{mode_at, "Mode"},
    std::pair{kept_at, "Kept in"},    std::pair{passes_at, "Also plays"}, std::pair{now_at, "Now"}};

} // namespace

class ControllerMapView::Row final : public juce::Component {
public:
    Row(ControllerMapModel& model, ControllerMapModel::Id id,
        std::function<void(std::string)> done)
        : model_(model), id_(id), done_(std::move(done))
    {
        setInterceptsMouseClicks(false, true);
        for (juce::Label* const label : {&control_, &port_, &moves_, &kept_, &now_}) {
            label->setFont(parts::font(look::usual_text));
            label->setMinimumHorizontalScale(0.8F);
            label->setBorderSize({});
            label->setInterceptsMouseClicks(false, false);
            addAndMakeVisible(label);
        }
        control_.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
        port_.setColour(juce::Label::textColourId, parts::to_juce(look::muted));
        const auto field = [this](juce::TextEditor& editor, auto set) {
            editor.setSelectAllWhenFocused(true);
            const auto take = [this, &editor, set] {
                const std::size_t place = &editor == &to_ ? 1U : 0U;
                const auto text = editor.getText();
                if (text != shown_[place]) {
                    // Until the model has it, or if it does not take it.
                    editor.setText(shown_[place], false);
                    done_(set(text.toStdString()));
                }
            };
            editor.onReturnKey = take;
            editor.onFocusLost = take;
            editor.onEscapeKey = [this, &editor] {
                const std::size_t place = &editor == &to_ ? 1U : 0U;
                editor.setText(shown_[place], false);
            };
            addChildComponent(editor);
        };
        field(from_, [this](const std::string& typed) {
            return steps_ ? model_.set_step(id_, typed) : model_.set_from(id_, typed);
        });
        field(to_, [this](const std::string& typed) { return model_.set_to(id_, typed); });
        mode_.on_choice = [this] {
            const auto chosen = static_cast<std::size_t>(mode_.getSelectedId() - 1);
            if (chosen < modes_.size()) {
                done_(model_.set_mode(id_, modes_[chosen]));
            }
        };
        addAndMakeVisible(mode_);
        passes_.setTooltip("Its messages reach the tracks as well");
        passes_.onClick = [this] { done_(model_.set_passes_on(id_, passes_.getToggleState())); };
        keep_focus_away(passes_);
        addChildComponent(passes_);
        remove_.setTooltip("Removes this mapping");
        remove_.onClick = [this] { done_(model_.remove(id_)); };
        addAndMakeVisible(remove_);
    }

    void show(const ControllerMapModel::Row& row)
    {
        const juce::String name = utf8(row.control + " to " + row.moves);
        control_.setText(utf8(row.control), juce::dontSendNotification);
        port_.setText(utf8(row.port), juce::dontSendNotification);
        moves_.setText(utf8(row.moves), juce::dontSendNotification);
        moves_.setTitle(name + " moves");
        kept_.setText(row.computer ? "Computer" : "Project", juce::dontSendNotification);
        kept_.setTitle(name + " kept in");
        now_.setText(utf8(row.now), juce::dontSendNotification);
        now_.setTitle(name + " now");
        now_.setColour(juce::Label::textColourId,
                       parts::to_juce(row.missing ? look::warning : look::ink));
        steps_ = row.step.has_value();
        // What a knob without ends moves goes by steps, over all of the way there is.
        const std::optional<std::string> first =
            steps_ ? std::optional(juce::String(*row.step, 1).toStdString() + "%") : row.from;
        from_.setTitle(name + (steps_ ? " step" : " from"));
        from_.setTooltip(steps_ ? "How much of the way each step goes" : "");
        to_.setTitle(name + " to");
        follow(from_, 0, first);
        follow(to_, 1, steps_ ? std::nullopt : row.to);
        modes_ = row.modes;
        juce::StringArray names;
        int chosen = 0;
        for (const ControllerMapModel::Mode mode : modes_) {
            names.add(ControllerMapModel::text_of(mode));
            chosen = mode == row.mode ? names.size() : chosen;
        }
        mode_.setTitle(name + " mode");
        mode_.setVisible(modes_.size() > 1);
        (void)mode_.offer(names, chosen);
        passes_.setTitle(name + " also plays");
        passes_.setVisible(row.passes_on.has_value());
        passes_.setToggleState(row.passes_on.value_or(false), juce::dontSendNotification);
        remove_.setTitle("Remove " + name);
    }

    void resized() override
    {
        const auto place = [](juce::Component& part, int from, int to) {
            part.setBounds(from, 2, to - from - gap, row_height - 5);
        };
        place(control_, control_at, port_at);
        place(port_, port_at, moves_at);
        place(moves_, moves_at, from_at);
        place(from_, from_at, to_at);
        place(to_, to_at, mode_at);
        place(mode_, mode_at, kept_at);
        place(kept_, kept_at, passes_at);
        place(passes_, passes_at, now_at);
        place(now_, now_at, getWidth() - 34);
        remove_.setBounds(getWidth() - 34, 2, 26, row_height - 5);
    }

private:
    void follow(juce::TextEditor& editor, std::size_t place, const std::optional<std::string>& text)
    {
        editor.setVisible(text.has_value());
        // What is typed stays until it is taken. That it differs says so: the editor itself
        // tells of a change only a moment later.
        if (text && editor.getText() == shown_[place] && editor.getText() != utf8(*text)) {
            editor.setText(utf8(*text), false);
        }
        shown_[place] = text ? utf8(*text) : juce::String();
    }

    ControllerMapModel& model_;
    ControllerMapModel::Id id_;
    std::function<void(std::string)> done_;
    std::array<juce::String, 2> shown_;
    std::vector<ControllerMapModel::Mode> modes_;
    bool steps_ = false;
    juce::Label control_;
    juce::Label port_;
    juce::Label moves_;
    juce::Label kept_;
    juce::Label now_;
    juce::TextEditor from_;
    juce::TextEditor to_;
    ChoiceBox mode_;
    juce::ToggleButton passes_;
    RemoveButton remove_;
};

class ControllerMapView::Rows final : public juce::Component {
public:
    Rows(ControllerMapModel& model, std::function<void(const std::string&)> say)
        : model_(model), say_(std::move(say))
    {
    }

    void show()
    {
        const std::vector<ControllerMapModel::Row> now = model_.rows();
        std::vector<ControllerMapModel::Id> ids;
        for (const ControllerMapModel::Row& row : now) {
            ids.push_back(row.id);
        }
        if (ids != ids_) {
            ids_ = std::move(ids);
            rows_.clear();
            for (const ControllerMapModel::Row& row : now) {
                auto& made = *rows_.emplace_back(
                    std::make_unique<Row>(model_, row.id, [this](std::string message) {
                        // Later: the row may go with what was done.
                        juce::MessageManager::callAsync(
                            [self = juce::Component::SafePointer<Rows>(this),
                             message = std::move(message)] {
                                if (self != nullptr) {
                                    self->say_(message);
                                }
                            });
                    }));
                addAndMakeVisible(made);
            }
            setSize(getWidth(), static_cast<int>(rows_.size()) * row_height);
            resized();
        }
        for (std::size_t n = 0; n < rows_.size(); ++n) {
            rows_[n]->show(now[n]);
        }
    }
    [[nodiscard]] bool empty() const { return rows_.empty(); }
    void resized() override
    {
        for (std::size_t n = 0; n < rows_.size(); ++n) {
            rows_[n]->setBounds(0, static_cast<int>(n) * row_height, getWidth(), row_height);
        }
    }
    // The heads of the columns are its own, over it.
    static void paint_heads(juce::Graphics& g, juce::Rectangle<int> area)
    {
        g.setFont(parts::font());
        g.setColour(parts::to_juce(look::muted));
        for (const auto& [at, name] : columns) {
            g.drawText(name, area.withTrimmedLeft(at), juce::Justification::centredLeft, false);
        }
    }

private:
    ControllerMapModel& model_;
    std::function<void(const std::string&)> say_;
    std::vector<ControllerMapModel::Id> ids_;
    std::vector<std::unique_ptr<Row>> rows_;
};

ControllerMapView::ControllerMapView(ControllerMapModel& model)
    : model_(model),
      rows_(std::make_unique<Rows>(model, [this](const std::string& message) { say(message); }))
{
    prompt_.setTitle("What to do now");
    prompt_.setFont(parts::font(15.0F, parts::Weight::semi_bold));
    moved_.setTitle("Last moved");
    already_.setTitle("What it moves");
    for (juce::Label* const label : {&prompt_, &moved_, &already_}) {
        label->setJustificationType(juce::Justification::topLeft);
        label->setBorderSize({});
        label->setMinimumHorizontalScale(1.0F);
        label->setInterceptsMouseClicks(false, false);
        addAndMakeVisible(label);
    }
    moved_.setFont(parts::font(look::usual_text));
    already_.setFont(parts::font(look::usual_text));
    block_.setTooltip("Maps a block of pads to a block of Slots, by its first and its last one");
    block_.onClick = [this] {
        model_.pick_block();
        show_state();
    };
    command_.setTooltip("Maps a button to a command, such as Undo; the computer keeps it, for every Project");
    command_.onClick = [this] {
        juce::PopupMenu menu;
        for (const auto& [command, name] : model_.commands()) {
            menu.addItem(utf8(name), [self = juce::Component::SafePointer<ControllerMapView>(this),
                                      picked = command] {
                if (self != nullptr) {
                    self->say(self->model_.pick(picked));
                }
            });
        }
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&command_));
    };
    switch_.setTooltip("Maps a button to a switch of a track or a Device, such as Solo");
    switch_.onClick = [this] {
        juce::PopupMenu menu;
        for (const ControllerSwitches::Owner& owner : model_.switches()) {
            juce::PopupMenu of;
            for (const ControllerSwitches::Switch& each : owner.switches) {
                of.addItem(utf8(each.name),
                           [self = juce::Component::SafePointer<ControllerMapView>(this),
                            target = each.target] {
                               if (self != nullptr) {
                                   self->say(self->model_.pick(target));
                               }
                           });
            }
            menu.addSubMenu(utf8(owner.name), of);
        }
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&switch_));
    };
    done_.setTooltip("Ends mapping (Esc)");
    done_.onClick = [this] { model_.end(); };
    for (juce::TextButton* const button : {&block_, &switch_, &command_, &done_}) {
        keep_focus_away(*button);
        addAndMakeVisible(button);
    }
    empty_.setText("Nothing is mapped yet. Remote has to be on for the controller's port, in Settings > MIDI.",
                   juce::dontSendNotification);
    empty_.setTitle("Nothing mapped");
    empty_.setColour(juce::Label::textColourId, parts::to_juce(look::muted));
    addChildComponent(empty_);
    scroll_.setViewedComponent(rows_.get(), false);
    scroll_.setScrollBarsShown(true, true);
    addAndMakeVisible(scroll_);
    startTimerHz(15);
    set_refresh_ms(*this, 1000 / 15);
}

ControllerMapView::~ControllerMapView()
{
    stopTimer();
}

void ControllerMapView::say(const std::string& message)
{
    if (on_message) {
        on_message(message);
    }
    show_state();
}

void ControllerMapView::timerCallback()
{
    if (isShowing()) {
        show_state();
    }
}

void ControllerMapView::show_state()
{
    head_.show("Mappings", "Controllers");
    prompt_.setText(utf8(model_.prompt()), juce::dontSendNotification);
    const std::string moved = model_.last_moved();
    moved_.setText(moved.empty() ? "No control was moved yet." : utf8("Last moved: " + moved),
                   juce::dontSendNotification);
    already_.setText(utf8(model_.moves_already()), juce::dontSendNotification);
    block_.setToggleState(model_.picks_block(), juce::dontSendNotification);
    rows_->show();
    empty_.setVisible(rows_->empty());
}

void ControllerMapView::paint(juce::Graphics& g)
{
    auto area = getLocalBounds().reduced(gap);
    g.setColour(parts::to_juce(look::panel));
    g.fillRoundedRectangle(area.removeFromLeft(help_width).toFloat(), 4.0F);
    area.removeFromLeft(gap);
    g.fillRoundedRectangle(area.toFloat(), 4.0F);
    const juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(area);
    Rows::paint_heads(g, area.removeFromTop(head_height).translated(-scroll_.getViewPositionX(), 0));
    g.setColour(parts::to_juce(look::line));
    g.fillRect(area.removeFromTop(1));
}

void ControllerMapView::resized()
{
    auto area = getLocalBounds().reduced(gap);
    auto help = area.removeFromLeft(help_width).reduced(14, 10);
    done_.setBounds(help.removeFromBottom(24));
    help.removeFromBottom(gap);
    command_.setBounds(help.removeFromBottom(24));
    help.removeFromBottom(gap);
    switch_.setBounds(help.removeFromBottom(24));
    help.removeFromBottom(gap);
    block_.setBounds(help.removeFromBottom(24));
    prompt_.setBounds(help.removeFromTop(56));
    moved_.setBounds(help.removeFromTop(34));
    already_.setBounds(help);
    area.removeFromLeft(gap);
    area.removeFromTop(head_height + 1);
    empty_.setBounds(area.reduced(8, 4).removeFromTop(24));
    scroll_.setBounds(area);
    rows_->setSize(std::max(scroll_.getMaximumVisibleWidth(), least_width), rows_->getHeight());
}

} // namespace evenflow::app
