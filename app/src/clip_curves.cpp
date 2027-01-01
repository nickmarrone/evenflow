// SPDX-License-Identifier: AGPL-3.0-or-later

#include "clip_curves.hpp"

#include "keyboard_focus.hpp"
#include "lane_offers.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::app {

using engine::Tick;

namespace {

constexpr int which_width = 226;
constexpr int length_width = 140;
constexpr int below_width = 74; // of each of the five
constexpr int gap = 6;
constexpr double step_points = 10.0;  // the least that a step of the grid has
constexpr double mark_points = 24.0;

juce::String shown_name(const ClipCurvesModel::Item& item)
{
    return utf8(item.tag.empty() ? item.name : item.tag + "  " + item.name);
}

juce::String bends_text(int semitones)
{
    return utf8("\xC2\xB1") + juce::String(semitones) + " semitones";
}

} // namespace

ClipCurves::ClipCurves(ClipCurvesModel& model, std::function<std::optional<Scale>()> scale,
                       std::optional<engine::ModulatorId> source)
    : model_(model),
      find_scale_(std::move(scale)),
      source_(source),
      curve_({.sight = {},
              .x_of = [this](double tick) { return x_of(tick); },
              .tick_at = [this](double x) { return tick_at(x); },
              .marks = [this] { return marks(); },
              .snapped =
                  [this](Tick tick) {
                      if (scale_ && !scale_->snaps) {
                          return tick;
                      }
                      const Tick by = step();
                      return (tick + by / 2) / by * by;
                  },
              .step = [this] { return step(); },
              .position_text =
                  [this](Tick tick) { return ClipCurvesModel::position_text(view_, tick); },
              .position_of =
                  [this](const std::string& text) {
                      return ClipCurvesModel::position_of(view_, text);
                  },
              .value_text =
                  [this](double value) {
                      return item() != nullptr ? model_.text(item()->curve, value)
                                               : std::string();
                  },
              .value_of = [this](const std::string& text) -> std::optional<double> {
                  return item() != nullptr ? model_.value(item()->curve, text) : std::nullopt;
              },
              .keep =
                  [this](const engine::AutomationPoints& points, const char* name) {
                      if (item() != nullptr) {
                          done(model_.set_points(view_.target, item()->curve, points, name));
                      }
                  },
              .go_along =
                  [this](int by) {
                      if (scale_ && scale_->go_along) {
                          scale_->go_along(by);
                      }
                  },
              .draws = [this] { return draw_.getToggleState(); },
              .position = [this] { return view_.length ? 0 : view_.from; },
              .copy = [this](PointEditor::Copied copied) { copied_ = std::move(copied); },
              .copied = [this]() -> const PointEditor::Copied* {
                  return copied_ ? &*copied_ : nullptr;
              },
              .say = [this](const std::string& message) { done(message); }})
{
    constexpr std::pair<const char*, const char*> names[] = {
        {"Velocities", "How hard each note is struck"},
        {"Chance", "How often each note plays"},
        {"Note", "The bend, pressure and slide of the selected note"},
        {"Controller", "What the pitch wheel, the pressure or another controller does in this clip"},
        {"Curve", "A curve of this clip for a parameter or a CV module"}};
    for (std::size_t n = 0; n < below_.size(); ++n) {
        juce::TextButton& button = below_[n];
        button.setButtonText(names[n].first);
        button.setTitle(names[n].first + juce::String(" below the notes"));
        button.setTooltip(names[n].second);
        button.setConnectedEdges((n > 0 ? juce::Button::ConnectedOnLeft : 0)
                                 | (n + 1 < below_.size() ? juce::Button::ConnectedOnRight : 0));
        button.onClick = [this, n] {
            model_.choose_below(static_cast<ClipCurvesModel::Below>(n));
            refresh();
        };
        keep_focus_away(button);
        addChildComponent(button);
    }
    which_.setTitle("Curve");
    which_.setTooltip("The curve of this clip that shows");
    which_.on_open = [this] { offer_curves(); };
    which_.on_choice = [this] {
        const int item = which_.getSelectedId() - (shows_controller() || shows_note() ? 1 : 2);
        if (item >= 0 && item < static_cast<int>(view_.items.size())) {
            model_.choose(view_.items[static_cast<std::size_t>(item)].curve);
        } else {
            model_.choose(std::nullopt);
        }
        refresh();
    };
    automation_.setTooltip("A curve that sets a parameter of the track while this clip plays");
    automation_.onClick = [this] { offer_parameters(); };
    modulation_.setTooltip("Adds a CV module to the track whose curve each clip has for itself");
    modulation_.onClick = [this] { done(model_.add_source()); };
    length_.setTitle("Length of the curve");
    length_.setTooltip("The curve goes round with the clip, or by itself in this length");
    length_.on_open = [this] { offer_lengths(); };
    length_.on_choice = [this] {
        if (shows_bends()) {
            const int range = length_.getSelectedId() - 1;
            if (range >= 0 && range < static_cast<int>(ClipCurvesModel::bend_ranges.size())) {
                model_.show_bends(ClipCurvesModel::bend_ranges[static_cast<std::size_t>(range)]);
                refresh();
            }
            return;
        }
        const int chosen = length_.getSelectedId() - 2;
        const auto all = ClipCurvesModel::lengths(view_);
        if (item() != nullptr && chosen < static_cast<int>(all.size())) {
            done(model_.set_length(view_.target, item()->curve,
                                   chosen < 0 ? std::nullopt
                                              : std::optional(
                                                    all[static_cast<std::size_t>(chosen)])));
        }
    };
    draw_.setClickingTogglesState(true);
    draw_.setTitle("Draw in the clip's curve");
    draw_.setTooltip("Dragging draws: a value for each step of the grid, or with Alt a free line");
    for (juce::Component* const part : std::initializer_list<juce::Component*>{
             &which_row_, &automation_, &modulation_, &length_row_, &draw_, &curve_}) {
        addChildComponent(*part);
    }
    for (juce::TextButton* const button : {&automation_, &modulation_, &draw_}) {
        keep_focus_away(*button);
    }
}

void ClipCurves::set_source(engine::ModulatorId source)
{
    if (source_ != source) {
        source_ = source;
        refresh();
    }
}

void ClipCurves::set_curve_left(int left)
{
    if (left != curve_left_) {
        curve_left_ = left;
        resized();
    }
}

// ---- The time ----------------------------------------------------------------------------

double ClipCurves::x_of(double tick) const
{
    if (scale_) {
        return scale_->x_of(tick);
    }
    const auto from = static_cast<double>(view_.length ? 0 : view_.from);
    const auto to = static_cast<double>(view_.length.value_or(view_.to));
    return (tick - from) / std::max(to - from, 1.0) * curve_.getWidth();
}

double ClipCurves::tick_at(double x) const
{
    if (scale_) {
        return scale_->tick_at(x);
    }
    const auto from = static_cast<double>(view_.length ? 0 : view_.from);
    const auto to = static_cast<double>(view_.length.value_or(view_.to));
    return from + x / std::max(1, curve_.getWidth()) * (to - from);
}

Tick ClipCurves::unit(double points) const
{
    const double width = std::max(1, curve_.getWidth());
    const double least = std::max(1.0, (tick_at(width) - tick_at(0.0)) / width * points);
    if (view_.seconds) {
        constexpr auto second = static_cast<double>(engine::ClipAutomation::ticks_per_second);
        for (const double each : {0.01, 0.05, 0.1, 0.5, 1.0, 5.0, 10.0, 30.0}) {
            if (each * second >= least) {
                return std::llround(each * second);
            }
        }
        return std::llround(60.0 * second);
    }
    for (const Tick parts : {16, 8, 4, 2, 1}) {
        const Tick each = engine::ticks_per_quarter_note / parts;
        if (static_cast<double>(each) >= least) {
            return each;
        }
    }
    Tick bars = view_.signature.ticks_per_bar();
    while (static_cast<double>(bars) < least) {
        bars *= 2;
    }
    return bars;
}

Tick ClipCurves::step() const
{
    return std::max<Tick>(scale_ && scale_->step ? *scale_->step : unit(step_points), 1);
}

std::vector<timeline_layout::Mark> ClipCurves::marks() const
{
    std::vector<timeline_layout::Mark> marks;
    const int width = curve_.getWidth();
    if (width <= 0) {
        return marks;
    }
    const Tick each = unit(mark_points);
    const Tick bar = view_.seconds ? engine::ClipAutomation::ticks_per_second
                                   : view_.signature.ticks_per_bar();
    const auto first = static_cast<Tick>(std::max(0.0, tick_at(0.0)));
    for (Tick tick = (first + each - 1) / each * each; marks.size() < 1'000; tick += each) {
        const double x = x_of(static_cast<double>(tick));
        if (x >= width) {
            break;
        }
        marks.push_back({.x = x, .label = {}, .strong = tick % bar == 0});
    }
    return marks;
}

// ---- What shows --------------------------------------------------------------------------

const ClipCurvesModel::Item* ClipCurves::item() const
{
    return view_.chosen ? &view_.items[*view_.chosen] : nullptr;
}

void ClipCurves::refresh()
{
    const bool had = view_.chosen.has_value();
    const auto was = view_.below;
    const bool had_bends = shows_bends();
    view_ = source_ ? model_.view_of(*source_) : model_.view();
    // One with a length of its own has a time of its own.
    scale_ = view_.length || !find_scale_ ? std::nullopt : find_scale_();
    const bool has = view_.chosen.has_value();
    const bool curves =
        !source_ && view_.shown
        && view_.below.value_or(ClipCurvesModel::Below::curve) == ClipCurvesModel::Below::curve;
    for (std::size_t n = 0; n < below_.size(); ++n) {
        below_[n].setVisible(!source_ && view_.shown && view_.below);
        below_[n].setToggleState(view_.below == static_cast<ClipCurvesModel::Below>(n),
                                 juce::dontSendNotification);
    }
    which_.setTitle(shows_controller() ? "Which controller"
                    : shows_note()     ? "Which of the note"
                                       : "Curve");
    which_row_.set_name(shows_controller() || shows_note() ? "" : "Curve"); // the switch beside it says it
    which_row_.setVisible(curves || (!source_ && view_.shown
                                     && (shows_controller() || shows_note())));
    automation_.setVisible(curves && !view_.on_timeline);
    modulation_.setVisible(curves);
    modulation_.setEnabled(view_.can_add_source);
    length_row_.setVisible(has && !shows_controller() && (!shows_note() || shows_bends()));
    length_.setTitle(shows_bends() ? "Range of the bend" : "Length of the curve");
    length_.setTooltip(shows_bends() ? "How far up and down the lane goes"
                                     : "The curve goes round with the clip, or by itself in this "
                                       "length");
    length_row_.set_name(shows_bends() ? "Shown" : "Length");
    draw_.setVisible(has);
    curve_.setVisible(has);
    which_.show_text(has ? shown_name(*item()) : juce::String("None"));
    if (has) {
        length_.setEnabled(shows_bends() || !view_.points.empty());
        length_.show_text(shows_bends()
                              ? bends_text(juce::roundToInt(view_.range.max))
                              : utf8(ClipCurvesModel::length_text(view_, view_.length)));
        const auto* const source = std::get_if<engine::ModulatorId>(&item()->curve);
        curve_.setTitle("Points: " + utf8(item()->name));
        const auto within = view_.note ? std::optional(std::pair(view_.note->from, view_.note->to))
                                       : std::nullopt;
        curve_.show({.points = view_.points,
                     .range = view_.range,
                     .level = view_.level,
                     .colour = source != nullptr ? std::optional(look::source_colour(
                                                       look::Source::clip_modulation))
                                                 : std::nullopt,
                     .others = view_.others,
                     .within = within,
                     .middle = source != nullptr
                                || ((shows_controller() || shows_note())
                                    && view_.range.min < 0.0)});
    }
    if (has != had || view_.below != was || shows_bends() != had_bends) {
        resized();
        repaint();
        if (on_layout) {
            on_layout();
        }
    }
    curve_.repaint();
}

void ClipCurves::done(std::string message)
{
    refresh();
    if (on_message) {
        on_message(std::move(message));
    }
}

void ClipCurves::offer_curves()
{
    juce::StringArray names;
    if (!shows_controller() && !shows_note()) {
        names.add("None");
    }
    for (const ClipCurvesModel::Item& each : view_.items) {
        names.add(shown_name(each) + (each.drawn ? "" : " (not drawn yet)"));
    }
    (void)which_.offer(names, view_.chosen ? static_cast<int>(*view_.chosen) + names.size()
                                             - static_cast<int>(view_.items.size()) + 1
                                             : 1);
}

void ClipCurves::offer_parameters()
{
    juce::PopupMenu menu;
    const juce::Component::SafePointer<ClipCurves> self(this);
    add_offers(menu, model_.offers(), [self](const engine::ModulationDestination& destination) {
        if (self != nullptr) {
            self->model_.choose(destination);
            self->refresh();
            if (self->curve_.isShowing()) {
                self->curve_.grabKeyboardFocus();
            }
        }
    });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&automation_));
}

bool ClipCurves::shows_bends() const
{
    return shows_note() && view_.range.min < 0.0;
}

void ClipCurves::offer_lengths()
{
    if (shows_bends()) {
        juce::StringArray ranges;
        int now = 0;
        for (const int range : ClipCurvesModel::bend_ranges) {
            ranges.add(bends_text(range));
            if (range == juce::roundToInt(view_.range.max)) {
                now = ranges.size();
            }
        }
        (void)length_.offer(ranges, now);
        return;
    }
    juce::StringArray names{"The clip's"};
    int now = view_.length ? 0 : 1;
    for (const Tick each : ClipCurvesModel::lengths(view_)) {
        names.add(utf8(ClipCurvesModel::length_text(view_, each)));
        if (view_.length == each) {
            now = names.size();
        }
    }
    (void)length_.offer(names, now);
}

void ClipCurves::paint(juce::Graphics& g)
{
    if (source_ && !view_.chosen) {
        g.setFont(parts::font());
        g.setColour(parts::to_juce(look::muted));
        g.drawText("Select a clip of this track to draw its curve.", getLocalBounds(),
                   juce::Justification::topLeft, true);
    }
}

std::vector<PaintedPart> ClipCurves::painted_parts() const
{
    if (source_ && !view_.chosen) {
        return {{.role = "text",
                 .name = "Clip curve",
                 .value = "Select a clip of this track to draw its curve.",
                 .bounds = getLocalBounds()}};
    }
    return {};
}

void ClipCurves::resized()
{
    auto area = getLocalBounds();
    auto row = area.removeFromTop(row_height).withTrimmedBottom(4);
    const auto put = [&row](juce::Component& part, int width) {
        part.setBounds(row.removeFromLeft(std::min(width, row.getWidth())));
        row.removeFromLeft(gap);
    };
    if (!source_ && view_.below) {
        for (juce::TextButton& button : below_) {
            button.setBounds(row.removeFromLeft(std::min(below_width, row.getWidth())));
        }
        row.removeFromLeft(gap);
    }
    if (shows_controller() || shows_note()) {
        put(which_row_, shows_note() ? 120 : which_width);
    } else if (!source_) {
        // Where it is narrow, the name gives way.
        const int rest = (view_.on_timeline ? 0 : 124 + gap) + 126 + gap + length_width + gap + 48;
        put(which_row_, std::clamp(row.getWidth() - rest - gap, 120, which_width));
        if (!view_.on_timeline) {
            put(automation_, 124);
        }
        put(modulation_, 126);
    }
    if (!shows_controller() && (!shows_note() || shows_bends())) {
        put(length_row_, length_width);
    }
    put(draw_, 48);
    curve_.setBounds(area.withTrimmedLeft(std::min(curve_left_, area.getWidth())));
}

} // namespace evenflow::app
