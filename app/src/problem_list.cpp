// SPDX-License-Identifier: AGPL-3.0-or-later

#include "problem_list.hpp"
#include "one_off.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 10;
constexpr int margin = 6;
constexpr int heading_height = 32;
constexpr int least_row_height = 36;
constexpr int row_gap = 4;
constexpr int button_height = 24;
constexpr int sign_room = 30;

juce::String name_of(StatusModel::Action action, bool searching)
{
    switch (action) {
    case StatusModel::Action::reload: return "Reload";
    case StatusModel::Action::search_folder:
        return searching ? "Stop searching" : "Search a folder...";
    case StatusModel::Action::link_file: return "Link file...";
    case StatusModel::Action::settings: return "Settings...";
    case StatusModel::Action::reset: return "Reset";
    case StatusModel::Action::place_recordings: return "Put on new tracks";
    case StatusModel::Action::leave_recordings: return "Leave them";
    }
    return {};
}

} // namespace

class ProblemList::Row final : public juce::Component {
public:
    Row(ProblemList& owner, const StatusModel::Entry& entry) : entry_(entry)
    {
        const auto words = StatusModel::worded(entry);
        // What a screen reader says of the row.
        setTitle(utf8(words.title + (words.detail.empty() ? "" : ": " + words.detail)));
        const auto add = [this](const juce::String& piece, parts::Weight weight,
                                engine::Colour colour) {
            words_.append(piece, parts::font(look::usual_text, weight), parts::to_juce(colour));
        };
        add(utf8(words.title), parts::Weight::semi_bold, look::ink);
        add("  " + utf8(words.detail), parts::Weight::regular, look::muted);
        words_.setJustification(juce::Justification::centredLeft);
        words_.setWordWrap(juce::AttributedString::byWord);

        for (const StatusModel::Action action : StatusModel::actions_for(entry)) {
            auto& button = *buttons_.emplace_back(
                std::make_unique<juce::TextButton>(name_of(action, owner.searching())));
            button.onClick = [&owner, action, &button, this] {
                if (action == StatusModel::Action::reset) {
                    owner.model_.reset_dropouts();
                } else if (owner.on_act) {
                    owner.on_act(action, entry_, button);
                }
            };
            addAndMakeVisible(button);
        }
        dismiss_.setButtonText(juce::String::fromUTF8("\u00d7"));
        dismiss_.setTitle("Dismiss");
        dismiss_.setTooltip("Takes it off the list; it comes back if it happens again");
        dismiss_.onClick = [&owner, id = entry.id] { owner.model_.dismiss(id); };
        addAndMakeVisible(dismiss_);
    }

    [[nodiscard]] int height_for(int width) const
    {
        juce::TextLayout layout;
        layout.createLayout(words_, static_cast<float>(words_width(width)));
        return std::max(least_row_height, static_cast<int>(layout.getHeight()) + 14);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(margin, 0);
        const auto place = [&area](juce::Component& button, int width) {
            button.setBounds(area.removeFromRight(width).withSizeKeepingCentre(width, button_height));
            area.removeFromRight(margin);
        };
        place(dismiss_, button_height);
        for (auto button = buttons_.rbegin(); button != buttons_.rend(); ++button) {
            place(**button, width_of(**button));
        }
    }

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat();
        parts::paint_shape(g, area, {.fill = look::ground});
        parts::paint_warning(g, {10.0F, area.getCentreY() - 6.0F, 12.0F, 12.0F}, look::warning);
        words_.draw(g, juce::Rectangle<int>(sign_room, 0, words_width(getWidth()), getHeight())
                           .toFloat());
    }

private:
    [[nodiscard]] static int width_of(const juce::TextButton& button)
    {
        return static_cast<int>(parts::width_of(button.getButtonText(), parts::font())) + 20;
    }
    [[nodiscard]] int words_width(int width) const
    {
        int left = width - sign_room - 2 * margin - button_height;
        for (const auto& button : buttons_) {
            left -= width_of(*button) + margin;
        }
        return std::max(80, left - margin);
    }

    StatusModel::Entry entry_;
    juce::AttributedString words_;
    std::vector<std::unique_ptr<juce::TextButton>> buttons_;
    juce::TextButton dismiss_;
};

ProblemList::ProblemList(StatusModel& model) : model_(model)
{
    setWantsKeyboardFocus(true);
    heading_.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    heading_.setTitle("Heading");
    addAndMakeVisible(heading_);
    close_.onClick = [this] { close(); };
    addAndMakeVisible(close_);
    viewport_.setViewedComponent(&content_, false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollBarThickness(8);
    addAndMakeVisible(viewport_);
}

ProblemList::~ProblemList()
{
    stopTimer();
}

void ProblemList::open()
{
    had_focus_ = juce::Component::getCurrentlyFocusedComponent();
    fill();
    setVisible(true);
    toFront(false);
    grabKeyboardFocus();
    startTimerHz(refreshes_per_second);
    set_refresh_ms(*this, 1000 / refreshes_per_second);
}

void ProblemList::close()
{
    stopTimer();
    // The keys go on where they went before.
    const bool had = hasKeyboardFocus(true);
    setVisible(false);
    if (had && had_focus_ != nullptr && had_focus_->isShowing()) {
        had_focus_->grabKeyboardFocus();
    }
}

int ProblemList::wanted_height() const
{
    int height = 2 * margin + heading_height;
    const int width = getWidth() - 2 * margin;
    for (const auto& row : rows_) {
        height += row_gap + row->height_for(width);
    }
    return height;
}

void ProblemList::fill()
{
    shown_revision_ = model_.revision();
    shown_searching_ = searching();
    const auto entries = model_.worst_first();
    const auto count = juce::String(entries.size());
    heading_.setText(entries.size() == 1 ? "1 problem" : count + " problems, the worst first",
                     juce::dontSendNotification);
    rows_.clear();
    for (const StatusModel::Entry& entry : entries) {
        content_.addAndMakeVisible(*rows_.emplace_back(std::make_unique<Row>(*this, entry)));
    }
    if (on_resize) {
        on_resize();
    }
    resized();
}

void ProblemList::paint(juce::Graphics& g)
{
    parts::paint_shape(g, getLocalBounds().toFloat(),
                       {.fill = look::panel, .outline = look::ink, .line_width = 1.5F});
}

void ProblemList::resized()
{
    auto area = getLocalBounds().reduced(margin);
    auto top = area.removeFromTop(heading_height);
    close_.setBounds(top.removeFromRight(70).withSizeKeepingCentre(70, button_height));
    heading_.setBounds(top);
    viewport_.setBounds(area);

    const auto lay_out = [this](int width) {
        int y = row_gap;
        for (const auto& row : rows_) {
            row->setBounds(0, y, width, row->height_for(width));
            y = row->getBottom() + row_gap;
        }
        return std::max(0, y - row_gap);
    };
    int width = area.getWidth();
    int height = lay_out(width);
    if (height > area.getHeight()) {
        width -= viewport_.getScrollBarThickness() + 2;
        height = lay_out(width);
    }
    content_.setSize(width, height);
}

bool ProblemList::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey) {
        close();
        return true;
    }
    return false;
}

void ProblemList::timerCallback()
{
    // A button that is pressed stays where it is until it has been let go.
    if (juce::Component::isMouseButtonDownAnywhere()
        || (model_.revision() == shown_revision_ && searching() == shown_searching_)) {
        return;
    }
    if (model_.entries().empty()) {
        close();
        return;
    }
    fill();
}

} // namespace evenflow::app
