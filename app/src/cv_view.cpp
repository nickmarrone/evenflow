// SPDX-License-Identifier: AGPL-3.0-or-later

#include "cv_view.hpp"

#include "keyboard_focus.hpp"
#include "painted_parts.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>
#include <evenflow/app/patch_cable.hpp>

#include <algorithm>
#include <map>
#include <utility>

namespace evenflow::app {

namespace {

using Input = CvPatchModel::Input;
using Output = CvPatchModel::Output;
using Signal = CvPatchModel::Signal;

constexpr int refreshes_per_second = 30;
constexpr int left_width = 136;
constexpr int right_width = 176;
constexpr int gap = 6;
constexpr int line_height = 26;
constexpr int heading_height = 22;
constexpr int least_side = 60; // of the strips, whatever the sides want
constexpr float others_opacity = 0.35F; // of the cables that are not the selected module's

const Output* output_of(const CvJack::What& what) { return std::get_if<Output>(&what); }
const Input* input_of(const CvJack::What& what) { return std::get_if<Input>(&what); }

std::string jack_name(const Output& output) { return output.name.empty() ? "Out" : output.name; }

} // namespace

// The strips, which scroll, and where a strip that is dragged would go.
class CvView::Rack final : public juce::Component {
public:
    explicit Rack(CvView& view) : view_(view) { setInterceptsMouseClicks(false, true); }
    void show_place(const std::optional<RackPlace>& place)
    {
        if (place != place_) {
            place_ = place;
            repaint();
        }
    }
    [[nodiscard]] const std::optional<RackPlace>& place() const noexcept { return place_; }
    void paint(juce::Graphics& g) override
    {
        if (view_.strips_.empty()) {
            g.setColour(parts::to_juce(look::muted));
            g.setFont(parts::font());
            g.drawText("No CV modules here yet. Add one with + CV module.",
                       getLocalBounds().withHeight(view_.middle_.getHeight()),
                       juce::Justification::centred, true);
        }
    }
    void paintOverChildren(juce::Graphics& g) override
    {
        if (!place_) {
            return;
        }
        const RackPlan& plan = view_.plan_;
        g.setColour(parts::to_juce(look::live));
        if (place_->row >= plan.rows.size()) { // a new row
            g.fillRect(0, std::max(0, std::min(plan.height, getHeight() - 3)), getWidth(), 3);
            return;
        }
        const auto& row = plan.rows[place_->row];
        const int x = row.empty() ? 0
                      : place_->before < row.size()
                          ? row[place_->before].area.x - module_gap
                          : row.back().area.right() + 1;
        g.fillRect(std::max(0, x + 1), row.empty() ? 0 : row.front().area.y, 4, plan.row_height);
    }

private:
    CvView& view_;
    std::optional<RackPlace> place_;
};

// The cables, over everything in the tab. They let the mouse through.
class CvView::Cables final : public juce::Component, public PaintsParts {
public:
    explicit Cables(const CvView& view) : view_(view) { setInterceptsMouseClicks(false, false); }
    void paint(juce::Graphics& g) override
    {
        std::size_t number = 0;
        for (const Hung& hung : view_.hung_) {
            const auto from = view_.place_of(*hung.from);
            const auto to = view_.place_of(*hung.to);
            const bool in_hand = view_.drag_ && view_.drag_->moves == hung.cable.id;
            ++number;
            if (!from || !to || in_hand) {
                continue;
            }
            const bool own = !view_.selected_ || hung.cable.from.card == view_.selected_
                             || hung.cable.to.card == view_.selected_;
            paint_cable(g, *from, *to, hung.kind, hung.cable.signal, number,
                        own ? 0.9F : others_opacity);
            if (hung.cable.mono && own) {
                paint_mono(g, *from, *to, number);
            }
        }
        if (!view_.drag_) {
            return;
        }
        const Drag& drag = *view_.drag_;
        const auto kind = view_.kind_of(drag.from);
        const Signal signal = output_of(drag.from) != nullptr ? output_of(drag.from)->signal
                                                              : Signal::cv;
        for (const CvJack* const jack : view_.jacks()) {
            if (jack->what().index() == drag.from.index() && same(jack->what(), drag.from)) {
                if (const auto from = view_.place_of(*jack)) {
                    paint_cable(g, *from, drag.at, kind, signal, 0, 1.0F);
                }
                break;
            }
        }
        CvJack::paint_plug(g,
                           juce::Rectangle<int>(CvJack::size, CvJack::size).withCentre(drag.at)
                               .toFloat(),
                           signal, {.text = {}, .kind = kind});
        g.setColour(parts::to_juce(look::ink));
        const auto area = hint_area();
        g.fillRoundedRectangle(area.toFloat(), 3.0F);
        g.setColour(parts::to_juce(look::ink_on_light));
        g.setFont(parts::font());
        g.drawText(view_.on_letting_go(), area, juce::Justification::centred, true);
    }
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> parts;
        std::size_t number = 0;
        for (const Hung& hung : view_.hung_) {
            const auto from = view_.place_of(*hung.from);
            const auto to = view_.place_of(*hung.to);
            ++number;
            if (from && to && hung.cable.mono) {
                parts.push_back({.role = "cable",
                                 .name = hung.to->getTitle(),
                                 .value = "mono",
                                 .bounds = mono_area(*from, *to, number)});
            }
        }
        if (view_.drag_) {
            parts.push_back({.role = "hint",
                             .name = "Cable",
                             .value = view_.on_letting_go(),
                             .bounds = hint_area()});
        }
        return parts;
    }
    [[nodiscard]] static bool same(const CvJack::What& a, const CvJack::What& b)
    {
        if (output_of(a) != nullptr && output_of(b) != nullptr) {
            return output_of(a)->from == output_of(b)->from;
        }
        return input_of(a) != nullptr && input_of(b) != nullptr
               && input_of(a)->to == input_of(b)->to;
    }

private:
    // Beside the pointer, and all of it on the tab.
    [[nodiscard]] juce::Rectangle<int> hint_area() const
    {
        const int wide =
            juce::roundToInt(parts::width_of(view_.on_letting_go(), parts::font())) + 16;
        return juce::Rectangle<int>(wide, 22)
            .withPosition(view_.drag_->at + juce::Point<int>(16, 14))
            .constrainedWithin(getLocalBounds());
    }
    // Where the cable hangs lowest, more or less, and on the tab.
    [[nodiscard]] juce::Rectangle<int> mono_area(juce::Point<int> from, juce::Point<int> to,
                                                 std::size_t number) const
    {
        const auto points =
            hanging_cable({static_cast<double>(from.x), static_cast<double>(from.y)},
                          {static_cast<double>(to.x), static_cast<double>(to.y)}, number);
        // The middle of a cubic curve.
        const auto middle = [&points](double CablePoint::*way) {
            return juce::roundToInt(
                (points[0].*way + 3.0 * (points[1].*way + points[2].*way) + points[3].*way) / 8.0);
        };
        return juce::Rectangle<int>(38, 16)
            .withCentre({middle(&CablePoint::x), middle(&CablePoint::y)})
            .constrainedWithin(getLocalBounds());
    }
    void paint_mono(juce::Graphics& g, juce::Point<int> from, juce::Point<int> to,
                    std::size_t number) const
    {
        const auto area = mono_area(from, to, number);
        g.setColour(parts::to_juce(look::ink));
        g.fillRoundedRectangle(area.toFloat(), 3.0F);
        g.setColour(parts::to_juce(look::ink_on_light));
        g.setFont(parts::font(12.0F));
        g.drawText("mono", area, juce::Justification::centred, false);
    }
    void paint_cable(juce::Graphics& g, juce::Point<int> from, juce::Point<int> to,
                     look::Source kind, Signal signal, std::size_t number, float opacity) const
    {
        auto points = hanging_cable({static_cast<double>(from.x), static_cast<double>(from.y)},
                                    {static_cast<double>(to.x), static_cast<double>(to.y)}, number);
        // None hangs below the tab.
        for (CablePoint& point : points) {
            point.y = std::min(point.y, static_cast<double>(getHeight()) + 20.0);
        }
        const auto at = [&points](std::size_t n) {
            return juce::Point<double>(points[n].x, points[n].y).toFloat();
        };
        juce::Path path;
        path.startNewSubPath(at(0));
        path.cubicTo(at(1), at(2), at(3));
        const float wide = signal == Signal::notes ? 7.0F : 4.0F;
        const auto stroke = [&](const engine::Colour& colour, float width) {
            g.setColour(parts::to_juce(colour).withAlpha(opacity));
            g.strokePath(path, juce::PathStrokeType(width, juce::PathStrokeType::curved,
                                                    juce::PathStrokeType::rounded));
        };
        stroke(look::well, wide + 3.0F);
        stroke(look::source_colour(kind), wide);
        if (signal == Signal::notes) {
            stroke(look::ink, 1.6F);
        }
    }

    const CvView& view_;
};

// ---- The sides and the tools ---------------------------------------------------------------

void CvView::Side::show(std::vector<CvJack::What> jacks, const std::function<void(CvJack&)>& wire)
{
    const auto texts = [](const CvJack::What& what) -> std::pair<std::string, std::string> {
        if (const Output* const output = output_of(what)) {
            return {output->group, jack_name(*output)};
        }
        const Input* const input = input_of(what);
        return input != nullptr ? std::pair(input->group, input->name)
                                : std::pair(std::string(), std::string("+ a control\u2026"));
    };
    const bool same = std::ranges::equal(jacks, jacks_, {}, texts,
                                         [&](const auto& jack) { return texts(jack->what()); });
    if (same) {
        for (std::size_t n = 0; n < jacks.size(); ++n) {
            jacks_[n]->put(std::move(jacks[n]));
        }
        return;
    }
    jacks_.clear();
    lines_.clear();
    std::string group;
    height_ = 6;
    for (CvJack::What& what : jacks) {
        const auto [of, name] = texts(what);
        if (of != group && !of.empty()) {
            group = of;
            lines_.push_back({.text = utf8(of), .y = height_, .heading = true});
            height_ += heading_height;
        }
        const std::string title = of.empty() ? std::string("A control") : of + ": " + name;
        jacks_.push_back(std::make_unique<CvJack>(std::move(what), utf8(title)));
        addAndMakeVisible(*jacks_.back());
        wire(*jacks_.back());
        lines_.push_back({.text = utf8(name), .y = height_});
        height_ += line_height;
    }
    height_ += 4;
    resized();
    repaint();
}

void CvView::Side::resized()
{
    std::size_t jack = 0;
    for (const Line& line : lines_) {
        if (!line.heading && jack < jacks_.size()) {
            jacks_[jack++]->setBounds(at_left_ ? getWidth() - CvJack::size - 4 : 4,
                                      line.y + (line_height - CvJack::size) / 2, CvJack::size,
                                      CvJack::size);
        }
    }
}

void CvView::Side::paint(juce::Graphics& g)
{
    parts::paint_shape(g, getLocalBounds().toFloat(), look::card(look::CardState::on).card, 4.0F);
    const auto align =
        at_left_ ? juce::Justification::centredRight : juce::Justification::centredLeft;
    for (const Line& line : lines_) {
        g.setColour(parts::to_juce(line.heading ? look::ink : look::muted));
        g.setFont(parts::font(look::usual_text, line.heading ? parts::Weight::semi_bold
                                                             : parts::Weight::regular));
        auto area = juce::Rectangle<int>(8, line.y, getWidth() - 16,
                                         line.heading ? heading_height : line_height);
        if (!line.heading) {
            area = at_left_ ? area.withTrimmedRight(CvJack::size) : area.withTrimmedLeft(CvJack::size);
        }
        g.drawText(line.text, area, line.heading ? juce::Justification::centredLeft : align, true);
    }
}

class CvView::Tools::Tag final : public juce::Button {
public:
    explicit Tag(CvView& view) : juce::Button("Tag")
    {
        keep_focus_away(*this);
        onClick = [this, &view] { view.go_to(module_); };
    }
    void show(const CvPatchModel::Card& card, look::Source kind)
    {
        module_ = card.id;
        setTitle("Go to " + utf8(card.name));
        setTooltip("Shows " + utf8(card.name));
        if (kind != kind_ || utf8(card.tag) != getButtonText()) {
            kind_ = kind;
            setButtonText(utf8(card.tag));
            repaint();
        }
    }
    void paintButton(juce::Graphics& g, bool over, bool) override
    {
        const auto area = getLocalBounds().toFloat();
        TagChip::paint(g, area, kind_, getButtonText());
        if (over) {
            g.setColour(parts::to_juce(look::ink));
            g.drawRoundedRectangle(area.reduced(0.75F), 3.0F, 1.5F);
        }
    }

private:
    engine::ModulatorId module_{};
    look::Source kind_ = look::Source::note;
};

CvView::Tools::~Tools() = default;

void CvView::Tools::show_tags(const CvPatchModel::View& now)
{
    const bool other = tags_.size() != now.cards.size();
    tags_.resize(now.cards.size());
    std::size_t n = 0;
    for (const auto& row : now.rows) {
        for (const engine::ModulatorId id : row) {
            auto& tag = tags_[n++];
            if (!tag) {
                tag = std::make_unique<Tag>(view_);
                addChildComponent(*tag);
            }
            tag->show(*now.card(id), view_.modulation_.kind_of(engine::ModulationSource{id}));
        }
    }
    if (other) {
        resized();
    }
}

CvView::Tools::Tools(CvView& view) : view_(view)
{
    setInterceptsMouseClicks(false, true);
    for (juce::TextButton* const button : {&track_, &project_, &scope_, &add_}) {
        keep_focus_away(*button);
        addAndMakeVisible(*button);
    }
    track_.setTitle("CV of the track");
    track_.setTooltip("Shows the CV modules of the selected track");
    track_.onClick = [&view] {
        view.of_project_ = false;
        view.refresh();
    };
    track_.setConnectedEdges(juce::Button::ConnectedOnRight);
    project_.setTitle("CV of the Project");
    project_.setTooltip("Shows the CV modules that belong to no track");
    project_.onClick = [&view] {
        view.of_project_ = true;
        view.refresh();
    };
    project_.setConnectedEdges(juce::Button::ConnectedOnLeft);
    scope_.setTooltip("Shows CV over time: drag a jack into it");
    scope_.setClickingTogglesState(false);
    scope_.onClick = [&view] {
        if (view.on_open_scope) {
            view.on_open_scope(!view.tools_.scope_.getToggleState());
        }
    };
    add_.setTooltip("Adds a CV module here");
    add_.onClick = [&view] { view.show_add_menu(); };
}

void CvView::Tools::resized()
{
    auto area = getLocalBounds();
    add_.setBounds(area.removeFromRight(96));
    area.removeFromRight(8);
    scope_.setBounds(area.removeFromRight(60));
    area.removeFromRight(8);
    const int each = std::clamp(area.getWidth() / 2, 0, 84);
    track_.setBounds(area.removeFromLeft(each));
    project_.setBounds(area.removeFromLeft(each));
    area.removeFromLeft(8);
    // As many as there is room for; the left panel has them all.
    for (const auto& tag : tags_) {
        tag->setVisible(area.getWidth() >= 30);
        if (tag->isVisible()) {
            tag->setBounds(area.removeFromLeft(28).withSizeKeepingCentre(28, 20));
            area.removeFromLeft(3);
        }
    }
}

// ---- The view ---------------------------------------------------------------------------------

CvView::CvView(ProjectSession& session, ModulationModel& modulation)
    : modulation_(modulation), patch_(session, modulation),
      session_(session), voltage_(session, modulation),
      head_("CV modules head", "owner", "kind"), rack_(std::make_unique<Rack>(*this)),
      cables_(std::make_unique<Cables>(*this))
{
    setWantsKeyboardFocus(true); // for the keys of Copy, Duplicate and Delete
    middle_.setViewedComponent(rack_.get(), false);
    left_scroll_.setViewedComponent(&left_, false);
    right_scroll_.setViewedComponent(&right_, false);
    for (juce::Viewport* const scroll : {&left_scroll_, &middle_, &right_scroll_}) {
        scroll->setScrollBarThickness(8);
        scroll->setWantsKeyboardFocus(false);
        addAndMakeVisible(*scroll);
    }
    left_scroll_.setScrollBarsShown(true, false);
    right_scroll_.setScrollBarsShown(true, false);
    addAndMakeVisible(*cables_);
    voltage_.on_message = [this](const std::string& message) { done(message); };
    addChildComponent(voltage_);
    refresh();
}

CvView::~CvView()
{
    stopTimer();
}

void CvView::visibilityChanged()
{
    if (isVisible()) {
        refresh();
        startTimerHz(refreshes_per_second);
    } else {
        cancel_drag();
        stopTimer();
        voltage_.close();
    }
}

void CvView::timerCallback()
{
    refresh();
}

void CvView::done(const std::string& message)
{
    if (!message.empty() && on_message) {
        on_message(message);
    }
}

ModulationModel::Target CvView::target() const
{
    const ModulationModel::View now = modulation_.view();
    return now.track && !of_project_ ? *now.track : now.project;
}

namespace {

// What takes the keyboard in there: the one with that title, or the first.
juce::Component* named_or_first(juce::Component& in, const juce::String& title)
{
    juce::Component* first = nullptr;
    const auto look = [&](const auto& self, juce::Component& at) -> juce::Component* {
        for (juce::Component* const child : at.getChildren()) {
            if (!child->isVisible() || !child->isEnabled()) {
                continue;
            }
            if (child->getWantsKeyboardFocus()) {
                if (child->getTitle() == title) {
                    return child;
                }
                first = first != nullptr ? first : child;
            }
            if (juce::Component* const found = self(self, *child)) {
                return found;
            }
        }
        return nullptr;
    };
    juce::Component* const found = look(look, in);
    return found != nullptr ? found : first;
}

} // namespace

void CvView::refresh()
{
    const ModulationModel::View now = modulation_.view();
    const bool project = of_project_ || !now.track;
    const ModulationModel::Target target = project ? now.project : *now.track;
    if (target != shown_) {
        shown_ = target;
        drag_.reset();
        selected_.reset();
        middle_.setViewPosition(0, 0);
    }
    tools_.track_.setButtonText(now.track ? utf8(now.track_name) : juce::String("Track"));
    tools_.track_.setEnabled(now.track.has_value());
    tools_.track_.setToggleState(!project, juce::dontSendNotification);
    tools_.project_.setToggleState(project, juce::dontSendNotification);
    head_.show(project ? juce::String("Project") : utf8(now.track_name), "CV modules");

    view_ = patch_.view(target);
    tools_.show_tags(view_);
    if (selected_ && view_.card(*selected_) == nullptr) {
        selected_.reset();
    }
    // A click in the left panel leads to the strip.
    if (now.selected != followed_) {
        followed_ = now.selected;
        const auto* const output =
            followed_ ? std::get_if<engine::ModuleOutput>(&*followed_) : nullptr;
        if (output != nullptr && view_.card(output->module) != nullptr) {
            selected_ = output->module;
        }
    }
    // What has the keyboard may be made anew with its strip or its setting.
    juce::Component::SafePointer<juce::Component> focus(
        juce::Component::getCurrentlyFocusedComponent());
    std::optional<engine::ModulatorId> focus_in;
    juce::String focus_name;
    if (focus != nullptr) {
        const auto holds = [&focus](const auto& strip) { return strip->isParentOf(focus); };
        if (const auto at = std::ranges::find_if(strips_, holds); at != strips_.end()) {
            focus_in = (*at)->id();
            focus_name = focus->getTitle();
        }
    }
    // The strips that still fit their modules stay, so that the keyboard stays where it is.
    std::vector<std::unique_ptr<CvStrip>> strips;
    bool changed = strips_.size() != view_.cards.size();
    for (const auto& row : view_.rows) {
        for (const engine::ModulatorId id : row) {
            const CvPatchModel::Card& card = *view_.card(id);
            const bool folded = folded_.contains(id);
            const auto old = std::ranges::find_if(strips_, [&](const auto& strip) {
                return strip != nullptr && strip->fits(card, folded);
            });
            if (old != strips_.end()) {
                strips.push_back(std::move(*old));
            } else {
                strips.push_back(
                    std::make_unique<CvStrip>(modulation_, patch_, target, card, folded));
                wire(*strips.back());
                rack_->addAndMakeVisible(*strips.back());
                changed = true;
            }
        }
    }
    hung_.clear();
    strips_ = std::move(strips);
    for (const auto& strip : strips_) {
        strip->show(*view_.card(strip->id()), selected_ == strip->id());
        strip->show_goes_to(goes_to_.contains(strip->id()));
        strip->show_voltages();
    }
    const auto jacks_of = [](const auto& all) {
        return std::vector<CvJack::What>(all.begin(), all.end());
    };
    const int before = left_.wanted_height() * 10000 + right_.wanted_height();
    left_.show(jacks_of(view_.comes_in), [this](CvJack& jack) { wire(jack); });
    auto driven = jacks_of(view_.driven);
    driven.emplace_back(CvJack::AnyControl{});
    right_.show(std::move(driven), [this](CvJack& jack) { wire(jack); });
    if (changed) {
        rack_->repaint();
    }
    lay_out_rack();
    if (before != left_.wanted_height() * 10000 + right_.wanted_height()) {
        resized();
    }
    if (focus_in && focus == nullptr) {
        const auto at = std::ranges::find(strips_, *focus_in, [](const auto& strip) {
            return strip->id();
        });
        juce::Component* const next =
            at != strips_.end() ? named_or_first(**at, focus_name) : nullptr;
        if (next != nullptr) {
            next->grabKeyboardFocus();
        }
    }
    show_plugs();
    cables_->repaint();
}

void CvView::lay_out_rack()
{
    std::vector<std::vector<ModuleContent>> rows;
    std::size_t place = 0;
    for (const auto& row : view_.rows) {
        std::vector<ModuleContent>& contents = rows.emplace_back();
        for (std::size_t n = 0; n < row.size(); ++n) {
            contents.push_back(strips_[place++]->content());
        }
    }
    // The scroll bar at the bottom takes nothing away from a strip.
    plan_ = rack_plan(rows, std::max(1, middle_.getHeight() - middle_.getScrollBarThickness()));
    place = 0;
    for (const auto& row : plan_.rows) {
        for (const RackPlan::Strip& strip : row) {
            CvStrip& shown = *strips_[place++];
            const juce::Rectangle<int> area(strip.area.x, strip.area.y, strip.area.width,
                                            strip.area.height);
            if (shown.getBounds() != area || !shown.laid_out()) {
                shown.setBounds(area);
                shown.lay_out(strip.plan);
            }
        }
    }
    const int bar = middle_.getScrollBarThickness();
    rack_->setSize(std::max(plan_.width, middle_.getWidth() - bar),
                   std::max(plan_.height, middle_.getHeight() - bar));
}

void CvView::resized()
{
    auto area = getLocalBounds().reduced(gap, 4);
    const auto side = [&](juce::Viewport& scroll, Side& content, juce::Rectangle<int> at) {
        scroll.setBounds(at);
        const int bar = content.wanted_height() > at.getHeight() ? scroll.getScrollBarThickness() : 0;
        content.setSize(at.getWidth() - bar, std::max(at.getHeight(), content.wanted_height()));
    };
    const int sides = std::max(0, area.getWidth() - least_side);
    side(left_scroll_, left_, area.removeFromLeft(std::min(left_width, sides / 2)));
    area.removeFromLeft(gap);
    side(right_scroll_, right_, area.removeFromRight(std::min(right_width, sides / 2)));
    area.removeFromRight(gap);
    middle_.setBounds(area);
    cables_->setBounds(getLocalBounds());
    lay_out_rack();
    voltage_.setBounds(getLocalBounds()
                           .withSizeKeepingCentre(std::min(getWidth(), VoltagePanel::width),
                                                  std::min(getHeight(), VoltagePanel::height)));
}

void CvView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
}

// ---- Jacks and cables -------------------------------------------------------------------------

std::vector<CvJack*> CvView::jacks() const
{
    std::vector<CvJack*> all;
    const auto add = [&all](const auto& jacks) {
        for (const auto& jack : jacks) {
            all.push_back(jack.get());
        }
    };
    add(left_.jacks());
    for (const auto& strip : strips_) {
        add(strip->jacks());
    }
    add(right_.jacks());
    return all;
}

look::Source CvView::kind_of(const CvJack::What& what) const
{
    const Output* const output = output_of(what);
    if (output == nullptr) {
        return look::Source::note;
    }
    if (const auto* const source = std::get_if<engine::ModulationSource>(&output->from)) {
        return modulation_.kind_of(*source);
    }
    const auto* const module =
        std::get_if<engine::ModulatorId>(&std::get<engine::NotesSource>(output->from));
    return module != nullptr ? modulation_.kind_of(engine::ModulationSource{*module})
                             : look::Source::note;
}

void CvView::show_plugs()
{
    const std::vector<CvJack*> all = jacks();
    const auto with = [&all](const auto& same) -> CvJack* {
        const auto found = std::ranges::find_if(all, same);
        return found != all.end() ? *found : nullptr;
    };
    std::map<const CvJack*, std::pair<int, look::Source>> into;
    std::map<const CvJack*, look::Source> out_of;
    std::map<const CvJack*, juce::String> tags;
    for (const CvPatchModel::Cable& cable : view_.cables) {
        const Output& from = cable.from.card
                                 ? view_.card(*cable.from.card)->outputs[cable.from.jack]
                                 : view_.comes_in[cable.from.jack];
        const Input& to = cable.to.card ? view_.card(*cable.to.card)->inputs[cable.to.jack]
                                        : view_.driven[cable.to.jack];
        CvJack* const begins = with([&from](const CvJack* jack) {
            return jack->output() != nullptr && jack->output()->from == from.from;
        });
        CvJack* const ends = with([&to](const CvJack* jack) {
            return jack->input() != nullptr && jack->input()->to == to.to;
        });
        const look::Source kind = kind_of(from);
        juce::String tag;
        if (cable.from.card) {
            tag = utf8(view_.card(*cable.from.card)->tag);
        } else if (const auto* const source = std::get_if<engine::ModulationSource>(&from.from);
                   source != nullptr && std::holds_alternative<engine::ModuleOutput>(*source)) {
            tag = utf8(modulation_.tag_of(*source));
        } else {
            tag = utf8("\u25b8"); // the transport, launches and notes
        }
        if (begins != nullptr) {
            out_of[begins] = kind;
            tags.emplace(begins, tag);
        }
        if (ends != nullptr) {
            const auto [place, first] = into.try_emplace(ends, 0, kind);
            ++place->second.first;
            if (first) {
                tags[ends] = tag;
            } else {
                tags[ends] = juce::String(place->second.first);
            }
        }
        if (begins != nullptr && ends != nullptr) {
            hung_.push_back({.cable = cable, .from = begins, .to = ends, .kind = kind});
        }
    }
    for (CvJack* const jack : all) {
        const auto tag = tags.find(jack);
        const auto in = into.find(jack);
        const auto out = out_of.find(jack);
        const auto* const source =
            jack->output() != nullptr
                ? std::get_if<engine::ModulationSource>(&jack->output()->from)
                : nullptr;
        jack->show_armed(source != nullptr
                         && session_.recorder().armed_voltage(*source) != nullptr);
        jack->show(CvJack::Plug{.text = tag != tags.end() ? tag->second : juce::String(),
                                .kind = in != into.end()      ? in->second.second
                                        : out != out_of.end() ? out->second
                                                              : look::Source::note});
    }
    offer_jacks();
}

std::optional<juce::Point<int>> CvView::place_of(const CvJack& jack) const
{
    // In sight, if every part of the view that it is in shows its middle.
    juce::Point<int> here = jack.getLocalBounds().getCentre();
    for (const juce::Component* part = &jack; part != this; part = part->getParentComponent()) {
        if (part == nullptr || !part->getLocalBounds().contains(here)) {
            return std::nullopt;
        }
        here = here + part->getPosition();
    }
    return here;
}

CvJack* CvView::jack_at(juce::Point<int> at) const
{
    for (CvJack* const jack : jacks()) {
        const auto middle = place_of(*jack);
        if (middle && middle->getDistanceFrom(at) <= CvJack::size / 2 + 2) {
            return jack;
        }
    }
    return nullptr;
}

bool CvView::fits(const Output& output, const Input& input) const
{
    const auto [from, to] = CvPatchModel::joined(output, input);
    return patch_.refusal(from, to).empty();
}

bool CvView::takes(const CvJack::What& there) const
{
    if (!drag_) {
        return false;
    }
    const Output* const output = output_of(drag_->from);
    if (output == nullptr) { // pulled from a free input, back to an output
        return output_of(there) != nullptr && input_of(drag_->from) != nullptr
               && fits(*output_of(there), *input_of(drag_->from));
    }
    if (std::holds_alternative<CvJack::AnyControl>(there)) {
        return !drag_->moves && std::holds_alternative<engine::ModulationSource>(output->from);
    }
    return input_of(there) != nullptr && fits(*output, *input_of(there));
}

void CvView::offer_jacks()
{
    for (CvJack* const jack : jacks()) {
        const bool source = drag_ && Cables::same(jack->what(), drag_->from);
        jack->show(!drag_ || source      ? CvJack::Offer::none
                   : takes(jack->what()) ? CvJack::Offer::takes
                                         : CvJack::Offer::refuses,
                   drag_ ? kind_of(drag_->from) : look::Source::note);
    }
}

void CvView::wire(CvJack& jack)
{
    jack.on_drag = [this](CvJack& from, const juce::MouseEvent& event) { drag(from, event); };
    jack.on_drop = [this](CvJack&, const juce::MouseEvent&) { drop(); };
    jack.onClick = [this, &jack] { show_jack_menu(jack); };
}

void CvView::drag(CvJack& jack, const juce::MouseEvent& event)
{
    if (!drag_) {
        drag_ = Drag{.from = jack.what()};
        // The last cable that went into an input comes out of it.
        const auto last = std::find_if(hung_.rbegin(), hung_.rend(), [&jack](const Hung& hung) {
            return hung.to == &jack;
        });
        if (last != hung_.rend()) {
            drag_->from = last->from->what();
            drag_->moves = last->cable.id;
        }
        offer_jacks();
    }
    drag_->at = event.getEventRelativeTo(this).getPosition();
    if (on_offer_scope) {
        on_offer_scope(for_scope().has_value());
    }
    cables_->repaint();
}

std::optional<engine::ScopeSignal> CvView::for_scope() const
{
    if (!drag_ || !is_over_scope || !is_over_scope(drag_->at)) {
        return std::nullopt;
    }
    if (drag_->moves) { // what arrives there, after its strength
        if (const auto* const amount = std::get_if<engine::AmountId>(&*drag_->moves)) {
            return *amount;
        }
    }
    const Output* const output = output_of(drag_->from);
    const auto* const source =
        output != nullptr ? std::get_if<engine::ModulationSource>(&output->from) : nullptr;
    return source != nullptr ? std::optional<engine::ScopeSignal>(*source) : std::nullopt;
}

juce::String CvView::on_letting_go() const
{
    if (is_over_scope && is_over_scope(drag_->at)) {
        return for_scope() ? "Shows it in the Scope" : "The Scope shows CV, and no notes";
    }
    const CvJack* const jack = jack_at(drag_->at);
    if (jack == nullptr) {
        return drag_->moves ? "Removes the cable" : "Drag it to a jack with a ring";
    }
    if (Cables::same(jack->what(), drag_->from)) {
        return "Does nothing";
    }
    const Output* output = output_of(drag_->from);
    if (std::holds_alternative<CvJack::AnyControl>(jack->what())) {
        return takes(jack->what()) ? "Then click the control that it moves" : "Does nothing";
    }
    const Input* input = input_of(output != nullptr ? jack->what() : drag_->from);
    output = output != nullptr ? output : output_of(jack->what());
    if (output == nullptr || input == nullptr) {
        return "A cable goes from an output to an input";
    }
    const auto [from, to] = CvPatchModel::joined(*output, *input);
    if (const std::string why = patch_.refusal(from, to); !why.empty()) {
        return utf8(why);
    }
    const bool back = std::ranges::any_of(hung_, [&](const Hung& hung) {
        return drag_->moves == hung.cable.id && hung.to == jack;
    });
    if (back) {
        return "Leaves the cable where it is";
    }
    const bool taken = std::ranges::any_of(hung_, [&](const Hung& hung) {
        return hung.to->input() != nullptr && hung.to->input()->to == input->to;
    });
    return juce::String(drag_->moves ? "Moves the cable to " : "Patches ")
           + (drag_->moves ? juce::String() : utf8(jack_name(*output)) + " to ")
           + utf8(input->name) + (taken ? ", added to what is there" : "")
           + (input->rounds ? ", to the nearest semitone" : "");
}

bool CvView::cancel_drag()
{
    const bool any = std::exchange(drag_, std::nullopt).has_value();
    if (any) {
        if (on_offer_scope) {
            on_offer_scope(false);
        }
        offer_jacks();
        cables_->repaint();
    }
    return any;
}

void CvView::drop()
{
    if (!drag_) {
        return; // Esc put it back
    }
    const auto shown = for_scope();
    const bool over_scope = is_over_scope && is_over_scope(drag_->at);
    if (on_offer_scope) {
        on_offer_scope(false);
    }
    if (over_scope) { // what is patched stays as it is
        drag_.reset();
        if (shown && on_scope) {
            on_scope(*shown);
        }
        refresh_soon();
        return;
    }
    const Drag drag = *drag_;
    CvJack* const jack = jack_at(drag.at);
    const bool fits_there = jack != nullptr && takes(jack->what());
    drag_.reset();
    const CvJack::What there = jack != nullptr ? jack->what() : CvJack::What{};
    const Output* const output = output_of(drag.from);
    if (jack == nullptr) {
        if (drag.moves) {
            done(patch_.unplug(*drag.moves));
        }
    } else if (std::holds_alternative<CvJack::AnyControl>(there)) {
        if (fits_there) {
            modulation_.start_mapping(std::get<engine::ModulationSource>(output->from));
        }
    } else if (output != nullptr && input_of(there) != nullptr) {
        const auto [from, to] = CvPatchModel::joined(*output, *input_of(there));
        if (!drag.moves) {
            done(patch_.patch(from, to));
        } else {
            // Back where it was it stays as it is.
            const auto was = std::ranges::find_if(hung_, [&](const Hung& hung) {
                return hung.cable.id == *drag.moves;
            });
            if (was == hung_.end() || was->to != jack) {
                done(patch_.move(*drag.moves, *output, *input_of(there)));
            }
        }
    } else if (output == nullptr && output_of(there) != nullptr
               && input_of(drag.from) != nullptr) {
        const auto [from, to] = CvPatchModel::joined(*output_of(there), *input_of(drag.from));
        done(patch_.patch(from, to));
    }
    refresh_soon();
}

std::string CvView::name_of(const CvPatchModel::End& end, bool output) const
{
    if (end.card) {
        const CvPatchModel::Card& card = *view_.card(*end.card);
        const std::string& jack =
            output ? card.outputs[end.jack].name : card.inputs[end.jack].name;
        return card.tag + " " + card.title + (jack.empty() ? "" : " " + jack);
    }
    if (output) {
        const Output& from = view_.comes_in[end.jack];
        return from.group + ": " + from.name;
    }
    const Input& to = view_.driven[end.jack];
    return to.group + ": " + to.name;
}

// ---- Menus --------------------------------------------------------------------------------------

void CvView::show_jack_menu(CvJack& jack)
{
    const juce::Component::SafePointer<CvView> self(this);
    const auto act = [self](auto&& what) {
        return [self, what] {
            if (self != nullptr) {
                self->done(what(*self));
                self->refresh();
            }
        };
    };
    juce::PopupMenu menu;
    const Output* const output = jack.output();
    const Input* const input = jack.input();
    if (output == nullptr && input == nullptr) {
        menu.addSectionHeader("Let a cable go here, and then click a control in the window");
    }
    for (const Hung& hung : hung_) {
        if (hung.from != &jack && hung.to != &jack) {
            continue;
        }
        const bool goes = hung.from == &jack;
        const CvPatchModel::End& other = goes ? hung.cable.to : hung.cable.from;
        juce::PopupMenu cable;
        if (const auto* const amount = std::get_if<engine::AmountId>(&hung.cable.id)) {
            juce::PopupMenu strength;
            for (const int percent : {100, 75, 50, 25, 10}) {
                strength.addItem(juce::String(percent) + "%",
                                 act([id = *amount, percent](CvView& view) {
                                     return view.modulation_.set_strength(id, percent / 100.0);
                                 }));
            }
            cable.addSubMenu("Strength", strength);
            cable.addItem("Invert", act([id = *amount](CvView& view) {
                              return view.modulation_.invert(id);
                          }));
            cable.addItem("Show in Scope", act([id = *amount](CvView& view) {
                              if (view.on_scope) {
                                  view.on_scope(id);
                              }
                              return std::string();
                          }));
        }
        const Output& sends = *hung.from->output();
        const Input& takes = *hung.to->input();
        if (takes.rounds) {
            cable.addSectionHeader("Each pitch goes to the nearest semitone");
        }
        if (CvPatchModel::can_switch(sends, takes)) {
            const bool notes = std::holds_alternative<engine::NotesCableId>(hung.cable.id);
            for (const bool as_notes : {true, false}) {
                cable.addItem(as_notes ? "Carry Notes" : "Carry CV", notes != as_notes,
                              notes == as_notes,
                              act([id = hung.cable.id, sends, takes, as_notes](CvView& view) {
                                  return view.patch_.switch_to(
                                      id, sends, takes,
                                      as_notes ? CvPatchModel::Carries::either
                                                : CvPatchModel::Carries::cv);
                              }));
            }
        }
        if (other.card) {
            cable.addItem("Go to " + utf8(view_.card(*other.card)->title),
                          act([id = *other.card](CvView& view) {
                              view.go_to(id);
                              return std::string();
                          }));
        }
        cable.addItem("Remove Cable", act([id = hung.cable.id](CvView& view) {
                          return view.patch_.unplug(id);
                      }));
        menu.addSubMenu((goes ? "To " : "From ") + utf8(name_of(other, !goes)), cable);
    }
    // What it can be patched to, by module.
    juce::PopupMenu to;
    const auto offer = [&](const std::string& group, const auto& others, const auto& name) {
        juce::PopupMenu items;
        for (const auto& other : others) {
            const Output* from = output;
            const Input* into = input;
            if constexpr (std::is_same_v<std::decay_t<decltype(other)>, Output>) {
                from = &other;
            } else {
                into = &other;
            }
            if (from != nullptr && into != nullptr && fits(*from, *into)) {
                const auto ends = CvPatchModel::joined(*from, *into);
                items.addItem(utf8(name(other)), act([ends](CvView& view) {
                                  return view.patch_.patch(ends.first, ends.second);
                              }));
            }
        }
        if (items.getNumItems() > 0) {
            to.addSubMenu(utf8(group), items);
        }
    };
    for (const auto& strip : strips_) {
        const CvPatchModel::Card& card = strip->card();
        if (input != nullptr) {
            offer(card.tag + " " + card.title, card.outputs, [](const Output& of) { return jack_name(of); });
        } else if (output != nullptr) {
            std::vector<Input> inputs;
            for (const Input& of : card.inputs) {
                if (!of.setting) {
                    inputs.push_back(of);
                }
            }
            for (const CvPatchModel::Setting& setting : card.settings) {
                if (setting.shown.modulatable) {
                    inputs.push_back(
                        {.to = engine::ModulationDestination{engine::ModulatorSettingDestination{
                             .modulator = card.id, .setting = setting.index}},
                         .name = setting.shown.name,
                         .setting = setting.index});
                }
            }
            offer(card.tag + " " + card.title, inputs, [](const Input& of) { return of.name; });
        }
    }
    if (input != nullptr) {
        offer("From Outside", view_.comes_in,
              [](const Output& of) { return of.group + ": " + of.name; });
    } else if (output != nullptr) {
        offer("Outside", view_.driven, [](const Input& of) { return of.group + ": " + of.name; });
        if (const auto* const source = std::get_if<engine::ModulationSource>(&output->from)) {
            to.addItem(utf8("A Control\u2026"), act([source = *source](CvView& view) {
                           view.modulation_.start_mapping(source);
                           return std::string();
                       }));
        }
    }
    if (const auto* const source =
            output != nullptr ? std::get_if<engine::ModulationSource>(&output->from) : nullptr) {
        menu.addItem("Show in Scope", act([source = *source](CvView& view) {
                         if (view.on_scope) {
                             view.on_scope(source);
                         }
                         return std::string();
                     }));
        menu.addItem("Record Voltage...", true,
                     session_.recorder().armed_voltage(*source) != nullptr,
                     act([source = *source](CvView& view) {
                         view.voltage_.open(source, view.target());
                         return std::string();
                     }));
    }
    if (output != nullptr && output->chosen) {
        const auto& of =
            std::get<engine::ModuleOutput>(std::get<engine::ModulationSource>(output->from));
        juce::PopupMenu ranges;
        for (const auto& [range, name] : CvPatchModel::ranges()) {
            ranges.addItem(utf8(name), true, range == *output->chosen,
                           act([of, chosen = range](CvView& view) {
                               return view.modulation_.set_output_range(of.module, of.output,
                                                                        chosen);
                           }));
        }
        menu.addSubMenu("Range", ranges);
    }
    if (to.getNumItems() > 0) {
        if (menu.getNumItems() > 0) {
            menu.addSeparator();
        }
        menu.addSubMenu(input != nullptr ? "Patch From" : "Patch To", to);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&jack));
}

void CvView::refresh_soon()
{
    juce::MessageManager::callAsync([self = juce::Component::SafePointer<CvView>(this)] {
        if (self != nullptr) {
            self->refresh();
        }
    });
}

void CvView::wire(CvStrip& strip)
{
    const engine::ModulatorId id = strip.id();
    for (const auto& jack : strip.jacks()) {
        wire(*jack);
    }
    strip.on_message = [this](const std::string& message) { done(message); };
    strip.on_new_jack = [this](CvJack& jack) { wire(jack); };
    strip.on_pick = [this] { refresh_soon(); };
    strip.on_select = [this, id] {
        grabKeyboardFocus(); // the keys for Copy, Duplicate and Delete go to what was clicked last
        select(id);
    };
    strip.on_menu = [this, id](juce::Component& at) { show_module_menu(id, at); };
    strip.on_fold = [this, id] {
        if (folded_.erase(id) == 0) {
            folded_.insert(id);
        }
        refresh_soon();
    };
    strip.on_drag = [this](const juce::MouseEvent& event) {
        const auto at = event.getEventRelativeTo(rack_.get()).getPosition();
        rack_->show_place(rack_place(plan_, at.x, at.y));
    };
    strip.on_drop = [this, id](const juce::MouseEvent&) {
        const std::optional<RackPlace> place = rack_->place();
        rack_->show_place(std::nullopt);
        if (!place) {
            return;
        }
        CvPatchModel::Place to{.row = place->row};
        if (place->row < view_.rows.size() && place->before < view_.rows[place->row].size()) {
            to.before = view_.rows[place->row][place->before];
        }
        done(patch_.move_card(shown_, id, to));
    };
}

void CvView::select(engine::ModulatorId module)
{
    selected_ = module;
    refresh_soon();
}

void CvView::duplicate_selected()
{
    refresh();
    if (selected_) {
        done(modulation_.duplicate_modulator(shown_, *selected_, false));
        refresh();
    }
}

void CvView::remove_selected()
{
    refresh();
    if (selected_) {
        done(modulation_.remove_modulator(shown_, *selected_));
        refresh();
    }
}

void CvView::go_to(engine::ModulatorId module)
{
    const auto shows = [&] { return view_.card(module) != nullptr; };
    refresh();
    if (!shows()) {
        of_project_ = !of_project_;
        refresh();
        if (!shows()) {
            of_project_ = !of_project_;
            refresh();
            return;
        }
    }
    folded_.erase(module);
    select(module);
    for (const auto& strip : strips_) {
        if (strip->id() == module) {
            middle_.setViewPosition(strip->getPosition());
        }
    }
}

void CvView::show_module_menu(engine::ModulatorId module, juce::Component& at)
{
    const juce::Component::SafePointer<CvView> self(this);
    const auto act = [self](auto&& what) {
        return [self, what] {
            if (self != nullptr) {
                self->done(what(*self));
                self->refresh();
            }
        };
    };
    std::size_t row = 0;
    std::size_t place = 0;
    for (std::size_t n = 0; n < view_.rows.size(); ++n) {
        const auto found = std::ranges::find(view_.rows[n], module);
        if (found != view_.rows[n].end()) {
            row = n;
            place = static_cast<std::size_t>(found - view_.rows[n].begin());
        }
    }
    if (view_.rows.empty()) {
        return;
    }
    const auto& here = view_.rows[row];
    juce::PopupMenu menu;
    if (modulation_.has_own_view(module)) {
        menu.addItem("All Settings and Mappings", act([module](CvView& view) {
                         if (view.on_details) {
                             view.on_details(module);
                         }
                         return std::string();
                     }));
        menu.addSeparator();
    }
    menu.addItem("Goes To", true, goes_to_.contains(module), act([module](CvView& view) {
                     if (view.goes_to_.erase(module) == 0) {
                         view.goes_to_.insert(module);
                     }
                     return std::string();
                 }));
    menu.addSeparator();
    const auto move = [&](const char* name, bool can, CvPatchModel::Place to) {
        menu.addItem(name, can, false, act([module, to](CvView& view) {
                         return view.patch_.move_card(view.shown_, module, to);
                     }));
    };
    move("Move Left", place > 0,
         {.row = row, .before = place > 0 ? std::optional(here[place - 1]) : std::nullopt});
    move("Move Right", place + 1 < here.size(),
         {.row = row,
          .before = place + 2 < here.size() ? std::optional(here[place + 2]) : std::nullopt});
    move("Move to the Row Above", row > 0, {.row = row > 0 ? row - 1 : 0});
    move("Move to the Row Below", row + 1 < view_.rows.size() || here.size() > 1,
         {.row = row + 1});
    menu.addSeparator();
    if (const engine::Modulator* const now = modulation_.modulator(module);
        now != nullptr && *CvPatchModel::part_name(now->kind) != '\0') {
        const juce::String part = CvPatchModel::part_name(now->kind);
        menu.addItem("Add " + part, CvPatchModel::can_add_part(now->kind), false,
                     act([module](CvView& view) { return view.patch_.add_part(module); }));
        menu.addItem("Remove Last " + part, CvPatchModel::can_remove_part(now->kind), false,
                     act([module](CvView& view) { return view.patch_.remove_part(module); }));
        menu.addSeparator();
    }
    if (const CvPatchModel::Card* const card = view_.card(module);
        card != nullptr && card->can_be_per_voice) {
        menu.addItem("Per Voice", true, card->per_voice,
                     act([module, on = !card->per_voice](CvView& view) {
                         return view.modulation_.set_per_voice(view.shown_, module, on);
                     }));
    }
    menu.addItem("Duplicate", act([module](CvView& view) {
                     return view.modulation_.duplicate_modulator(view.shown_, module, false);
                 }));
    menu.addItem("Remove", act([module](CvView& view) {
                     return view.modulation_.remove_modulator(view.shown_, module);
                 }));
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&at));
}

void CvView::show_add_menu()
{
    struct Group {
        const char* name;
        std::vector<engine::ModulatorKind> kinds;
    };
    const std::vector<Group> groups{
        {"Shapes", {engine::Lfo{}, engine::Envelope{}, engine::Segments::usual(), engine::Keyframes{}}},
        {"Gates and steps",
         {engine::StepSequencer{}, engine::GateSequencer{}, engine::DivMult{},
          engine::BernoulliGate{}, engine::Logic{}, engine::Compare{}}},
        {"Chance", {engine::RandomModulator{}, engine::Noise{}, engine::Hold{}}},
        {"Voltages",
         {engine::Attenuverter{}, engine::Vca{}, engine::Slew{}, engine::Rectifier{},
          engine::Quantizer{}}},
        {"In and out",
         {engine::Follower{}, engine::NotesToCv{}, engine::HardwareCvIn{},
          engine::HardwareCvOut{}}}};
    const juce::Component::SafePointer<CvView> self(this);
    juce::PopupMenu menu;
    for (const Group& group : groups) {
        menu.addSectionHeader(group.name);
        for (const engine::ModulatorKind& kind : group.kinds) {
            menu.addItem(std::holds_alternative<engine::StepSequencer>(kind)
                             ? "Step sequencer"
                             : engine::modulator_kind_name(kind),
                         [self, kind, target = target()] {
                if (self == nullptr) {
                    return;
                }
                self->done(self->patch_.add(target, kind));
                self->refresh();
                if (!self->view_.rows.empty()) { // it came last
                    self->go_to(self->view_.rows.back().back());
                }
            });
        }
    }
    if (modulation_.takes_clip_modulation(target())) {
        menu.addItem("Clip Modulation", modulation_.can_add_clip_modulation(target()), false,
                     [self, target = target()] {
                         if (self != nullptr) {
                             self->done(
                                 self->modulation_.add_module(target, engine::ClipModulation{}));
                             self->refresh();
                         }
                     });
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&tools_.add_));
}

} // namespace evenflow::app
