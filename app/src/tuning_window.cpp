// SPDX-License-Identifier: AGPL-3.0-or-later

#include "tuning_window.hpp"

#include "juce_text.hpp"
#include "keyboard_focus.hpp"
#include "one_off.hpp"
#include "own_files_menu.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <initializer_list>
#include <optional>

namespace evenflow::app {
namespace {

constexpr int margin = 14;
constexpr int gap = 8;
constexpr int field_height = 26;
constexpr int line_height = 34;
constexpr int name_width = 110;

// The items of a row's list; the user's tunings come after these.
constexpr int as_the_project = 1;
constexpr int equal = 2;
constexpr int not_listed = 3; // in the Project, but no file of the user's any more
constexpr int first_name = 10;

void make_typed(TypingLabel& field, const juce::String& title)
{
    field.setTitle(title);
    field.setEditable(true, true, false);
    field.setColour(juce::Label::backgroundColourId, parts::to_juce(look::well));
    field.setColour(juce::Label::outlineColourId, parts::to_juce(look::line));
}

} // namespace

class TuningPage::Row final : public juce::Component {
public:
    Row(TuningPage& page, TuningModel::Of of) : page_(page), of_(of)
    {
        const juce::String whose = of ? "Tuning of the track" : "Tuning of the Project";
        name_.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
        name_.setBorderSize({});
        about_.setColour(juce::Label::textColourId, parts::to_juce(look::muted));
        scale_.setTitle(whose);
        scale_.onChange = [this] { choose(scale_.getSelectedId()); };
        load_.setTooltip("Loads a scale file (.scl), or a keyboard mapping (.kbm) for the scale "
                         "that is there");
        load_.onClick = [this] { page_.load(of_); };
        by_bend_.setTooltip("Each note goes on a channel of its own with a bend, for up to 15 "
                            "notes at once");
        by_bend_.onClick = [this] {
            page_.say(page_.model_.set_bend_range(
                *of_, by_bend_.getToggleState()
                          ? std::optional(engine::Track::usual_bend_range)
                          : std::nullopt));
            page_.look();
        };
        make_typed(range_, "Bend range");
        range_.setTooltip("In semitones, as it is set on the other side");
        range_.onTextChange = [this] {
            const double typed = range_.getText().retainCharacters("0123456789.").getDoubleValue();
            if (typed > 0.0) {
                page_.say(page_.model_.set_bend_range(*of_, typed));
            }
            page_.look();
        };
        warning_.setTitle("Not in the tuning");
        warning_.setColour(juce::Label::textColourId, parts::to_juce(look::warning));
        for (juce::Component* const part : std::initializer_list<juce::Component*>{
                 &name_, &scale_, &load_, &about_}) {
            addAndMakeVisible(*part);
        }
        for (juce::Component* const part :
             std::initializer_list<juce::Component*>{&by_bend_, &range_, &warning_}) {
            addChildComponent(*part);
        }
        for (juce::Component* const part : std::initializer_list<juce::Component*>{
                 &scale_, &load_, &by_bend_}) {
            keep_focus_away(*part);
        }
    }

    [[nodiscard]] TuningModel::Of of() const { return of_; }
    [[nodiscard]] int height() const { return two_lines_ ? 2 * line_height : line_height; }

    void show(const TuningModel::Row& row, const std::vector<std::string>& names)
    {
        names_ = names;
        setTitle(utf8(row.name));
        name_.setText(utf8(row.name), juce::dontSendNotification);
        about_.setText(utf8(row.about), juce::dontSendNotification);
        scale_.clear(juce::dontSendNotification);
        if (of_) {
            scale_.addItem("The Project's", as_the_project);
        }
        scale_.addItem("Equal", equal);
        int chosen = row.as_project ? as_the_project : row.scale ? not_listed : equal;
        for (std::size_t n = 0; n < names_.size(); ++n) {
            const int id = first_name + static_cast<int>(n);
            scale_.addItem(utf8(names_[n]), id);
            if (chosen == not_listed && names_[n] == *row.scale) {
                chosen = id;
            }
        }
        if (chosen == not_listed) {
            scale_.addItem(utf8(*row.scale), not_listed);
        }
        scale_.setSelectedId(chosen, juce::dontSendNotification);
        two_lines_ = row.can_bend && (!row.warning.empty() || row.bend_range);
        by_bend_.setVisible(two_lines_);
        by_bend_.setToggleState(row.bend_range.has_value(), juce::dontSendNotification);
        range_.setVisible(two_lines_ && row.bend_range);
        if (!range_.isBeingEdited() && row.bend_range) {
            range_.setText(utf8("\xC2\xB1") + juce::String(*row.bend_range) + " st",
                           juce::dontSendNotification);
        }
        warning_.setVisible(!row.warning.empty());
        warning_.setText(utf8(row.warning), juce::dontSendNotification);
        resized();
    }

    void resized() override
    {
        auto area = getLocalBounds();
        auto line = area.removeFromTop(line_height).withSizeKeepingCentre(getWidth(), field_height);
        name_.setBounds(line.removeFromLeft(name_width));
        scale_.setBounds(line.removeFromLeft(190));
        line.removeFromLeft(gap);
        load_.setBounds(line.removeFromLeft(78));
        line.removeFromLeft(2 * gap);
        about_.setBounds(line);
        if (two_lines_) {
            auto second =
                area.removeFromTop(line_height).withSizeKeepingCentre(getWidth(), field_height);
            second.removeFromLeft(name_width);
            by_bend_.setBounds(second.removeFromLeft(140));
            range_.setBounds(range_.isVisible() ? second.removeFromLeft(70)
                                                : second.withWidth(0));
            second.removeFromLeft(gap);
            warning_.setBounds(second);
        }
    }

private:
    void choose(int id)
    {
        TuningModel& model = page_.model_;
        std::string said;
        if (id == as_the_project && of_) {
            said = model.choose_project(*of_);
        } else if (id == equal) {
            said = model.choose_equal(of_);
        } else if (id >= first_name
                   && static_cast<std::size_t>(id - first_name) < names_.size()) {
            said = model.choose(of_, names_[static_cast<std::size_t>(id - first_name)]);
        }
        page_.say(said);
        page_.look();
    }

    TuningPage& page_;
    TuningModel::Of of_;
    std::vector<std::string> names_;
    bool two_lines_ = false;
    juce::Label name_;
    juce::ComboBox scale_;
    juce::TextButton load_{"Load..."};
    juce::Label about_;
    juce::ToggleButton by_bend_{"By pitch bend"};
    TypingLabel range_;
    juce::Label warning_;
};

TuningPage::TuningPage(TuningModel& model) : model_(model)
{
    make_typed(reference_, "Reference of the tunings");
    reference_.setTooltip("Where the A is, from 400 to 480 Hz; a keyboard mapping has its own");
    reference_.onTextChange = [this] {
        const double typed = reference_.getText().retainCharacters("0123456789.").getDoubleValue();
        say(typed > 0.0 ? model_.set_reference(typed) : std::string());
        look();
    };
    own_.setTooltip("Renames your tunings, or takes them away; a Project keeps those it uses");
    own_.onClick = [this] {
        juce::PopupMenu menu;
        add_own_files(menu, *this,
                      {.title = {},
                       .one = "Tuning",
                       .names = model_.names(),
                       .rename = [this](const std::string& from, const std::string& to) {
                           return model_.rename(from, to);
                       },
                       .remove = [this](const std::string& name) {
                           return model_.remove(name, move_to_trash);
                       }},
                      [this](const std::string& said) {
                          say(said);
                          look();
                      });
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&own_));
    };
    message_.setTitle("About the tunings");
    message_.setMinimumHorizontalScale(1.0F);
    message_.setJustificationType(juce::Justification::centredLeft);
    scroller_.setViewedComponent(&list_, false);
    scroller_.setScrollBarsShown(true, false);
    for (juce::Component* const part : std::initializer_list<juce::Component*>{
             &reference_caption_, &reference_, &own_, &scroller_, &message_}) {
        addAndMakeVisible(*part);
    }
    setSize(660, 340);
    look();
}

TuningPage::~TuningPage() = default;

void TuningPage::say(const std::string& what)
{
    message_.setText(utf8(what), juce::dontSendNotification);
}

void TuningPage::visibilityChanged()
{
    startTimerHz(4); // the tracks and their Instruments change outside of this window
    set_refresh_ms(*this, 250);
}

void TuningPage::timerCallback()
{
    if (!isShowing()) {
        return;
    }
    // Not while a list is open or something is typed, which are both modal.
    if (juce::ModalComponentManager::getInstance()->getNumModalComponents() == 0
        && !juce::Component::isMouseButtonDownAnywhere()) {
        look();
    }
}

void TuningPage::look()
{
    names_ = model_.names();
    own_.setEnabled(!names_.empty());
    const std::vector<TuningModel::Row> rows = model_.rows();
    bool same = rows.size() == rows_.size();
    for (std::size_t n = 0; same && n < rows.size(); ++n) {
        same = rows[n].of == rows_[n]->of();
    }
    if (!same) {
        rows_.clear();
        for (const TuningModel::Row& row : rows) {
            rows_.push_back(std::make_unique<Row>(*this, row.of));
            list_.addAndMakeVisible(*rows_.back());
        }
    }
    for (std::size_t n = 0; n < rows.size(); ++n) {
        rows_[n]->show(rows[n], names_);
    }
    if (!reference_.isBeingEdited()) {
        reference_.setText(juce::String(model_.reference(), 1) + " Hz", juce::dontSendNotification);
    }
    place_rows();
}

void TuningPage::load(TuningModel::Of of)
{
    chooser_ = std::make_unique<juce::FileChooser>("Load a tuning", juce::File(), "*.scl;*.kbm");
    const juce::Component::SafePointer<TuningPage> self(this);
    chooser_->launchAsync(juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [self, of](const juce::FileChooser& chooser) {
                              const juce::File file = chooser.getResult();
                              if (self != nullptr && file != juce::File()) {
                                  self->say(self->model_.load(of, path_of(file)));
                                  self->look();
                              }
                          });
}

void TuningPage::place_rows()
{
    int height = 0;
    const int width = scroller_.getMaximumVisibleWidth();
    for (const auto& row : rows_) {
        row->setBounds(0, height, width, row->height());
        height += row->height();
    }
    list_.setSize(width, height);
}

void TuningPage::resized()
{
    auto area = getLocalBounds().reduced(margin);
    auto top = area.removeFromTop(field_height);
    reference_caption_.setBounds(top.removeFromLeft(name_width));
    reference_.setBounds(top.removeFromLeft(90));
    own_.setBounds(top.removeFromRight(120));
    area.removeFromTop(gap);
    message_.setBounds(area.removeFromBottom(field_height));
    area.removeFromBottom(gap);
    scroller_.setBounds(area);
    place_rows();
}

} // namespace evenflow::app
