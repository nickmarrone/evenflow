// SPDX-License-Identifier: AGPL-3.0-or-later

#include "tempo_rows.hpp"

#include "keyboard_focus.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::app {

namespace layout = timeline_layout;
using engine::Tick;
using Row = TempoModel::Row;
using State = TempoModel::State;

namespace {

constexpr int box_height = 20;
constexpr int least_drag = 3;

const char* name_of(Row row)
{
    return row == Row::tempo ? "Tempo" : "Time signature";
}

const char* type_name(Row row)
{
    return row == Row::tempo ? "Type Tempo..." : "Type Time Signature...";
}

const char* delete_name(Row row)
{
    return row == Row::tempo ? "Delete Tempo Change" : "Delete Time Signature";
}

const char* add_name(Row row)
{
    return row == Row::tempo ? "Add tempo change here" : "Add time signature here";
}

} // namespace

// ---- One row along the time --------------------------------------------------------------

class TempoRows::Times final : public juce::Component,
                               public PaintsParts,
                               public HasFocusWithin {
public:
    Times(TempoRows& owner, Row row) : owner_(owner), row_(row)
    {
        setTitle(row == Row::tempo ? "Tempo changes" : "Time signature changes");
        setOpaque(true);
        setWantsKeyboardFocus(true);
    }

    // What has changed, elsewhere too.
    void show_state()
    {
        auto changes = owner_.model_.changes(row_);
        const State state = owner_.model_.state(row_);
        if (changes == changes_ && state == state_) {
            return;
        }
        changes_ = std::move(changes);
        state_ = state;
        if (selected_ && find(*selected_) == changes_.end()) {
            selected_.reset();
        }
        told();
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(parts::to_juce(look::ground));
        g.setColour(parts::to_juce(look::line));
        for (const layout::Mark& mark : owner_.with_.marks()) {
            if (!mark.label.empty()) {
                g.fillRect(static_cast<float>(mark.x), 0.0F, 1.0F,
                           static_cast<float>(getHeight()));
            }
        }
        g.fillRect(getLocalBounds().withTop(getHeight() - 1));

        const bool counts = state_ == State::counts;
        if (row_ == Row::tempo) {
            paint_line(g, counts);
        }
        for (const TempoModel::Change& change : changes_) {
            const auto box = bounds_of(change);
            const bool selected = selected_ == change.tick;
            parts::paint_shape(g, box.toFloat(),
                               selected ? look::PartStyle{.fill = look::ink}
                                        : look::PartStyle{.fill = look::panel,
                                                          .outline = counts ? look::edge
                                                                            : look::line,
                                                          .line_width = 1.0F},
                               2.0F);
            g.setColour(parts::to_juce(selected ? look::ink_on_light
                                       : counts ? look::ink
                                                : look::muted));
            g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
            g.drawText(utf8(change.text), box, juce::Justification::centred, false);
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> parts;
        for (const TempoModel::Change& change : changes_) {
            juce::String value = utf8(change.text);
            if (change.ramps) {
                value += ", ramps to the next";
            }
            parts.push_back({.role = row_ == Row::tempo ? "tempo change" : "time signature change",
                             .name = utf8(owner_.with_.position_text(change.tick)),
                             .value = value,
                             .bounds = bounds_of(change),
                             .selected = selected_ == change.tick,
                             .on = state_ == State::counts});
        }
        return parts;
    }

    std::optional<juce::Rectangle<int>> focus_within() const override
    {
        const auto change = selected_ ? find(*selected_) : changes_.end();
        const auto bounds = change != changes_.end()
                                ? bounds_of(*change).getIntersection(getLocalBounds())
                                : juce::Rectangle<int>();
        return bounds.isEmpty() ? getLocalBounds() : bounds;
    }

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return handler_for_parts(*this, [this]() -> juce::String {
            const auto change = selected_ ? find(*selected_) : changes_.end();
            if (change == changes_.end()) {
                return juce::String(static_cast<int>(changes_.size()))
                       + (changes_.size() == 1 ? " value" : " values");
            }
            return utf8(owner_.with_.position_text(change->tick)) + ", " + utf8(change->text)
                   + (change->ramps ? ", ramps to the next" : "");
        });
    }

    void mouseMove(const juce::MouseEvent& event) override
    {
        const auto change = change_at(event.getPosition());
        setMouseCursor(change && *change != 0 ? juce::MouseCursor::DraggingHandCursor
                                              : juce::MouseCursor::NormalCursor);
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        end_typing(true);
        grabKeyboardFocus();
        select(change_at(event.getPosition()));
        held_ = event.mods.isPopupMenu() ? std::nullopt : selected_;
        from_ = held_.value_or(0);
        gesture_ = Gesture::start();
        if (event.mods.isPopupMenu()) {
            open_menu(tick_at(event));
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!held_ || event.getDistanceFromDragStart() < least_drag) {
            return;
        }
        const Tick by = std::llround(
            owner_.with_.sight().ticks_in(event.getDistanceFromDragStartX()));
        const Tick to = from_ + by;
        move(event.mods.isAltDown() ? to : owner_.model_.to_bar(to), gesture_);
        held_ = selected_;
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        held_.reset();
        gesture_ = {};
    }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu()) {
            return;
        }
        if (change_at(event.getPosition())) {
            type();
        } else {
            owner_.add(row_, tick_at(event));
        }
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        const bool command = key.getModifiers().isCommandDown();
        if (key == juce::KeyPress::escapeKey && selected_) {
            select(std::nullopt);
            return true;
        }
        if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) {
            remove(); // always ours while the keys are here
            return true;
        }
        if (is_menu_key(key)) {
            key_mouse::open_menu(*this, focus_within()->getCentre());
            return true;
        }
        if (key.isKeyCode(juce::KeyPress::returnKey)) {
            key_mouse::keys_went();
            if (command) {
                owner_.add(row_, owner_.model_.to_bar(owner_.model_.position()));
            } else {
                type();
            }
            return true;
        }
        const auto way = arrow_of(key);
        if (!way || way->x == 0) {
            return false; // on to the next row
        }
        key_mouse::keys_went();
        const auto change = selected_ ? find(*selected_) : changes_.end();
        if (command || change == changes_.end()) {
            const auto n = change == changes_.end() ? (way->x > 0 ? 0 : last())
                                                    : change - changes_.begin() + way->x;
            select(changes_[static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(n, 0, last()))]
                       .tick);
            return true;
        }
        // To the bar before or after, from between two of them as well.
        const Tick at = change->tick;
        const Tick bar = owner_.model_.to_bar(at);
        const bool there = way->x > 0 ? bar > at : bar < at;
        move(there ? bar
             : way->x > 0
                 ? owner_.model_.to_bar(at + bar_after(at))
                 : owner_.model_.to_bar(at - bar_after(at - 1)),
             {});
        return true;
    }

    void select(std::optional<Tick> tick)
    {
        if (tick != selected_) {
            selected_ = tick;
            told();
        }
    }

    // The value of what is selected, typed over it.
    void type()
    {
        end_typing(false);
        const auto change = selected_ ? find(*selected_) : changes_.end();
        if (change == changes_.end()) {
            return;
        }
        typing_ = std::make_unique<juce::TextEditor>();
        typing_->setTitle(row_ == Row::tempo ? "Tempo from here" : "Time signature from here");
        typing_->setText(utf8(change->text), false);
        typing_->selectAll();
        typing_->onReturnKey = [this] { end_typing(true); };
        typing_->onEscapeKey = [this] { end_typing(false); };
        typing_->onFocusLost = [this] { end_typing(true); };
        addAndMakeVisible(*typing_);
        typing_->setBounds(bounds_of(*change)
                               .withSizeKeepingCentre(std::max(bounds_of(*change).getWidth(), 64),
                                                      getHeight() - 2)
                               .constrainedWithin(getLocalBounds()));
        typing_->grabKeyboardFocus();
    }

private:
    using Changes = std::vector<TempoModel::Change>;

    [[nodiscard]] Changes::const_iterator find(Tick tick) const
    {
        return std::ranges::find(changes_, tick, &TempoModel::Change::tick);
    }
    [[nodiscard]] std::ptrdiff_t last() const { return std::ssize(changes_) - 1; }

    [[nodiscard]] int x_of(Tick tick) const
    {
        // Held to numbers that a rectangle can have, far zoomed in.
        return static_cast<int>(std::lround(std::clamp(
            owner_.with_.sight().x_of(static_cast<double>(tick)), -1.0e6, 1.0e6)));
    }

    [[nodiscard]] juce::Rectangle<int> bounds_of(const TempoModel::Change& change) const
    {
        const float wide = parts::width_of(utf8(change.text),
                                           parts::font(look::usual_text, parts::Weight::semi_bold));
        return {x_of(change.tick), (getHeight() - box_height) / 2, juce::roundToInt(wide) + 12,
                box_height};
    }

    // The one on top there.
    [[nodiscard]] std::optional<Tick> change_at(juce::Point<int> at) const
    {
        for (auto change = changes_.rbegin(); change != changes_.rend(); ++change) {
            if (bounds_of(*change).expanded(2).contains(at)) {
                return change->tick;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] Tick tick_at(const juce::MouseEvent& event) const
    {
        const auto tick = std::max<Tick>(
            std::llround(owner_.with_.sight().tick_at(event.x)), 0);
        return event.mods.isAltDown() ? tick : owner_.model_.to_bar(tick);
    }

    // How long the bar is that a tick is in.
    [[nodiscard]] Tick bar_after(Tick tick) const { return owner_.model_.bar_at(tick); }

    void paint_line(juce::Graphics& g, bool counts)
    {
        double least = changes_.front().value;
        double most = least;
        for (const TempoModel::Change& change : changes_) {
            least = std::min(least, change.value);
            most = std::max(most, change.value);
        }
        const float top = 5.0F;
        const float bottom = static_cast<float>(getHeight()) - 6.0F;
        const auto y = [&](double value) {
            return most > least ? bottom
                                      - static_cast<float>((value - least) / (most - least))
                                            * (bottom - top)
                                : (top + bottom) / 2.0F;
        };
        juce::Path line;
        for (std::size_t n = 0; n < changes_.size(); ++n) {
            const auto x = static_cast<float>(x_of(changes_[n].tick));
            if (n == 0) {
                line.startNewSubPath(x, y(changes_[n].value));
            } else {
                if (!changes_[n - 1].ramps) {
                    line.lineTo(x, y(changes_[n - 1].value));
                }
                line.lineTo(x, y(changes_[n].value));
            }
        }
        line.lineTo(static_cast<float>(std::max(getWidth(), x_of(changes_.back().tick))),
                    y(changes_.back().value));
        g.setColour(parts::to_juce(counts ? look::ink : look::muted));
        const juce::PathStrokeType stroke(1.5F);
        if (counts) {
            g.strokePath(line, stroke);
        } else { // as a lane that is held against
            juce::Path dashed;
            const float dashes[]{5.0F, 4.0F};
            stroke.createDashedStroke(dashed, line, dashes, 2);
            g.fillPath(dashed);
        }
    }

    void move(Tick to, Gesture gesture)
    {
        if (selected_) {
            const Tick now = owner_.model_.move(row_, *selected_, std::max<Tick>(to, 0), gesture);
            const bool went = now != *selected_;
            selected_ = now;
            if (went) {
                show_state();
            }
        }
    }

    void remove()
    {
        if (selected_) {
            owner_.with_.say(owner_.model_.remove(row_, *selected_));
            show_state();
        }
    }

    void open_menu(Tick tick)
    {
        juce::PopupMenu menu;
        const juce::Component::SafePointer<Times> self(this);
        if (const auto change = selected_ ? find(*selected_) : changes_.end();
            change != changes_.end()) {
            if (row_ == Row::tempo) {
                const bool ramps = change->ramps;
                menu.addItem("Ramp to the Next", std::next(change) != changes_.end(), ramps,
                             [self, ramps, at = change->tick] {
                                 if (self != nullptr) {
                                     self->owner_.with_.say(
                                         self->owner_.model_.set_ramps(at, !ramps));
                                     self->show_state();
                                 }
                             });
            }
            menu.addItem(type_name(row_), [self] {
                if (self != nullptr) {
                    self->type();
                }
            });
            menu.addItem(delete_name(row_), change->tick != 0, false,
                         [self] {
                             if (self != nullptr) {
                                 self->remove();
                             }
                         });
            menu.addSeparator();
        }
        owner_.add_commands(menu, tick);
        menu.showMenuAsync(
            juce::PopupMenu::Options().withTargetComponent(this).withMousePosition());
    }

    void end_typing(bool take)
    {
        if (typing_ == nullptr) {
            return;
        }
        // Taken out first, and destroyed after its own callback returns.
        auto typing = std::shared_ptr<juce::TextEditor>(std::move(typing_));
        const bool had_keys = typing->hasKeyboardFocus(true);
        removeChildComponent(typing.get());
        juce::MessageManager::callAsync([typing] {});
        if (take && selected_) {
            owner_.with_.say(owner_.model_.set_text(row_, *selected_,
                                                    typing->getText().toStdString()));
            show_state();
        }
        if (had_keys) {
            grabKeyboardFocus();
        }
    }

    void told()
    {
        repaint();
        if (auto* const handler = getAccessibilityHandler()) {
            handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
        }
    }


    TempoRows& owner_;
    Row row_;
    Changes changes_;
    State state_ = State::counts;
    std::optional<Tick> selected_; // by where it is
    std::optional<Tick> held_;     // by the mouse
    Tick from_ = 0;                // where that was
    Gesture gesture_;
    std::unique_ptr<juce::TextEditor> typing_;
};

// ---- Both, and their heads ---------------------------------------------------------------

TempoRows::TempoRows(TempoModel& model, Surroundings with)
    : model_(model), with_(std::move(with))
{
    for (const Row row : {Row::tempo, Row::time_signature}) {
        const auto n = static_cast<std::size_t>(row);
        times_[n] = std::make_unique<Times>(*this, row);
        addAndMakeVisible(*times_[n]);
        add_[n].setTitle(row == Row::tempo ? "Add tempo change" : "Add time signature");
        add_[n].setTooltip(row == Row::tempo
                               ? "Adds a tempo change at the bar nearest to the position"
                               : "Adds a time signature at the bar nearest to the position");
        add_[n].onClick = [this, row] { add(row, model_.to_bar(model_.position())); };
        keep_focus_away(add_[n]);
        addAndMakeVisible(add_[n]);
    }
    show_state();
}

TempoRows::~TempoRows() = default;

void TempoRows::place(int head_width, int time_x)
{
    head_width_ = head_width;
    time_x_ = time_x;
    resized();
    repaint();
}

void TempoRows::resized()
{
    for (std::size_t n = 0; n < times_.size(); ++n) {
        const int y = static_cast<int>(n) * row_height;
        add_[n].setBounds(head_width_ - 30, y + 2, 24, row_height - 4);
        times_[n]->setBounds(time_x_, y, std::max(0, getWidth() - time_x_), row_height);
    }
}

void TempoRows::show_state()
{
    for (const Row row : {Row::tempo, Row::time_signature}) {
        const auto n = static_cast<std::size_t>(row);
        times_[n]->show_state();
        if (Head head{model_.heard(row), model_.state(row)}; head != heads_[n]) {
            heads_[n] = std::move(head);
            repaint(0, static_cast<int>(n) * row_height, head_width_, row_height);
        }
    }
}

void TempoRows::repaint_times()
{
    for (const auto& times : times_) {
        times->repaint();
    }
}

void TempoRows::add(Row row, Tick tick)
{
    const std::string refused = model_.add(row, tick);
    with_.say(refused);
    if (refused.empty()) {
        Times& times = *times_[static_cast<std::size_t>(row)];
        times.show_state();
        times.select(tick);
        times.grabKeyboardFocus();
    }
}

void TempoRows::add_commands(juce::PopupMenu& menu, Tick tick)
{
    const juce::Component::SafePointer<TempoRows> self(this);
    for (const Row row : {Row::tempo, Row::time_signature}) {
        menu.addItem(add_name(row), [self, row, tick] {
            if (self != nullptr) {
                self->add(row, tick);
            }
        });
    }
}

void TempoRows::paint(juce::Graphics& g)
{
    for (const Row row : {Row::tempo, Row::time_signature}) {
        const auto n = static_cast<std::size_t>(row);
        const Head& head = heads_[n];
        auto area = juce::Rectangle<int>(0, static_cast<int>(n) * row_height, head_width_,
                                         row_height);
        g.setColour(parts::to_juce(look::bar));
        g.fillRect(area.withTrimmedBottom(1));
        area = area.withTrimmedLeft(10).withTrimmedRight(42);
        const auto bold = parts::font(look::usual_text, parts::Weight::semi_bold);
        g.setFont(bold);
        g.setColour(parts::to_juce(look::ink));
        g.drawText(utf8(head.value), area.removeFromRight(64),
                   juce::Justification::centredRight, false);
        const juce::String name = name_of(row);
        g.drawText(name,
                   area.removeFromLeft(juce::roundToInt(parts::width_of(name, bold)) + 8),
                   juce::Justification::centredLeft, false);
        g.setColour(parts::to_juce(head.state == State::held ? look::live : look::muted));
        g.setFont(head.state == State::held ? bold : parts::font());
        g.drawText(head.state == State::held    ? "Held"
                   : head.state == State::rests ? "Rests: follows a clock"
                                                : "",
                   area, juce::Justification::centredLeft, true);
    }
}

} // namespace evenflow::app
