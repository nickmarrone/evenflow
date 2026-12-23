// SPDX-License-Identifier: AGPL-3.0-or-later

#include "patch_view.hpp"

#include "parts.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 60; // the cables follow what is scrolled
constexpr float jack_size = 18.0F;
constexpr float hole_size = 10.0F;
constexpr float plug_size = 20.0F;
constexpr float ring_size = 24.0F;
constexpr int reach = 13; // of the mouse, from the middle of a jack
constexpr int drag_from = 4;
constexpr int label_height = 26;
constexpr int label_gap = 8;
constexpr int label_ends = 50; // its plug and the sign after its name

juce::String utf8(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str());
}

juce::Rectangle<float> around(juce::Point<int> at, float size)
{
    return juce::Rectangle<float>(size, size).withCentre(at.toFloat());
}

// Where the middle of it is in `view`, if no part of the window hides it there.
std::optional<juce::Point<int>> in_sight(const juce::Component& part, juce::Point<int> at,
                                         const juce::Component& view)
{
    if (!part.isShowing() || part.getTopLevelComponent() != view.getTopLevelComponent()) {
        return std::nullopt;
    }
    const juce::Component* const root = view.getParentComponent();
    const juce::Component* inside = &part;
    juce::Point<int> here = at;
    while (inside != root) {
        if (inside == nullptr || !inside->getLocalBounds().contains(here)) {
            return std::nullopt;
        }
        here = inside->getParentComponent() != nullptr
                   ? inside->getParentComponent()->getLocalPoint(inside, here)
                   : here;
        inside = inside->getParentComponent();
    }
    return view.getLocalPoint(root, here);
}

void paint_jack(juce::Graphics& g, juce::Point<int> at)
{
    g.setColour(parts::to_juce(look::nickel));
    g.fillEllipse(around(at, jack_size));
    g.setColour(parts::to_juce(look::well));
    g.fillEllipse(around(at, hole_size));
}

void paint_ring(juce::Graphics& g, juce::Point<int> at, look::Source kind)
{
    g.setColour(parts::to_juce(look::source_colour(kind)));
    g.drawEllipse(around(at, ring_size).reduced(1.0F), 2.0F);
}

void paint_plug(juce::Graphics& g, juce::Point<int> at, look::Source kind, const juce::String& tag,
                int more = 0)
{
    g.setColour(parts::to_juce(look::well));
    g.fillEllipse(around(at, ring_size));
    g.setColour(parts::to_juce(look::source_colour(kind)));
    g.fillEllipse(around(at, plug_size));
    g.setColour(parts::to_juce(look::ink_on_light));
    g.setFont(parts::font(look::smallest_text, parts::Weight::bold));
    g.drawText(tag, around(at, ring_size), juce::Justification::centred, false);
    if (more > 0) {
        const auto count = juce::Rectangle<float>(16.0F, 13.0F)
                               .withCentre(at.toFloat().translated(9.0F, -9.0F));
        g.setColour(parts::to_juce(look::ink));
        g.fillRoundedRectangle(count, 3.0F);
        g.setColour(parts::to_juce(look::ink_on_light));
        g.drawText("+" + juce::String(more), count, juce::Justification::centred, false);
    }
}

} // namespace

PatchView::PatchView(ModulationModel& model, LeftPanel& sources) : model_(model), sources_(sources)
{
    setTitle("Patch view");
    setVisible(false);
}

PatchView::~PatchView()
{
    stopTimer();
}

void PatchView::show(bool on, bool all, int opacity)
{
    all_ = all;
    opacity_ = opacity;
    if (!on) {
        drag_.reset();
        stopTimer();
        drawn_ = {};
        if (isVisible() && label_room) {
            (void)label_room(0);
        }
    }
    setVisible(on);
    if (on) {
        refresh();
        repaint();
        startTimerHz(refreshes_per_second);
    }
}

bool PatchView::cancel_drag()
{
    if (!drag_) {
        return false;
    }
    drag_.reset();
    repaint();
    return true;
}

void PatchView::timerCallback()
{
    refresh();
}

void PatchView::refresh()
{
    const auto selected = model_.selected();
    juce::String tag;
    for (const auto& jack : sources_.jacks()) {
        if (selected == jack.source) {
            tag = utf8(jack.tag);
        }
    }
    if (tag != selected_tag_ && on_selected) {
        selected_tag_ = tag;
        on_selected(tag);
    }
    Drawn now = drawn();
    if (now != drawn_) {
        drawn_ = std::move(now);
        repaint();
    }
}

PatchView::Drawn PatchView::drawn() const
{
    Drawn now;
    for (LeftPanel::SourceJack jack : sources_.jacks()) {
        jack.at = getLocalPoint(&sources_, jack.at);
        now.sources.push_back(std::move(jack));
    }
    for (const SourceTag* const tag : SourceTag::all()) {
        const auto& destination = tag->modulation().destination;
        if (!destination || !(tag->is_jack() || tag->held())) {
            continue;
        }
        const bool held = tag->held();
        const auto at = in_sight(
            *tag, held ? juce::Point<int>(2, tag->getHeight() / 2) : tag->getLocalBounds().getCentre(),
            *this);
        if (!at) {
            continue;
        }
        const auto& from = tag->modulation().sources;
        now.jacks.push_back({.destination = *destination,
                             .at = *at,
                             .kind = from.empty() ? look::Source::note : from.front().kind,
                             .tag = from.empty() ? juce::String() : utf8(from.front().tag),
                             .more = std::max(0, static_cast<int>(from.size()) - 1),
                             .held = held});
    }

    const auto selected = model_.selected();
    std::vector<Cable> away;
    std::vector<std::pair<juce::Point<int>, const Cable*>> ends;
    const std::vector<Cable> cables = model_.cables();
    for (const Cable& cable : cables) {
        const auto from = std::ranges::find(now.sources, cable.source, &LeftPanel::SourceJack::source);
        if (from == now.sources.end() || !(all_ || selected == cable.source)) {
            continue;
        }
        const auto to = std::ranges::find(now.jacks, cable.destination, &Jack::destination);
        if (to == now.jacks.end()) {
            away.push_back(cable);
            continue;
        }
        now.cables.push_back({.from = from->at,
                              .to = to->at,
                              .kind = cable.kind,
                              .strong = all_ && selected == cable.source,
                              .name = utf8(cable.tag + " to "
                                           + model_.destination_name(cable.destination))});
    }
    now.labels = labels_for(away);
    for (const Label& label : now.labels) {
        const auto from = std::ranges::find(now.sources, label.source, &LeftPanel::SourceJack::source);
        if (from != now.sources.end()) {
            now.cables.push_back({.from = from->at,
                                  .to = {label.bounds.getX() + reach, label.bounds.getCentreY()},
                                  .kind = label.kind,
                                  .strong = all_ && selected == from->source,
                                  .name = label.tag + " to " + label.name});
        }
    }
    return now;
}

std::vector<PatchView::Label> PatchView::labels_for(const std::vector<Cable>& away) const
{
    std::vector<Label> labels;
    int wanted = 0;
    for (const Cable& cable : away) {
        const juce::String name = utf8(model_.destination_name(cable.destination));
        const int width = juce::roundToInt(parts::width_of(name, parts::font())) + label_ends;
        labels.push_back({.bounds = {wanted, 0, width, label_height},
                          .source = cable.source,
                          .kind = cable.kind,
                          .tag = utf8(cable.tag),
                          .name = name,
                          .to = {cable.destination}});
        wanted += width + label_gap;
    }
    const auto room = label_room ? label_room(wanted) : juce::Rectangle<int>();
    // Those that do not fit are one at the end, with their number.
    const int more_width = juce::roundToInt(parts::width_of("99 more", parts::font())) + label_ends;
    std::size_t fit = labels.size();
    while (fit > 0 && labels[fit - 1].bounds.getRight()
                          > room.getWidth() - (fit < labels.size() ? more_width + label_gap : 0)) {
        --fit;
    }
    if (fit < labels.size()) {
        Label rest = labels[fit];
        rest.name = juce::String(labels.size() - fit) + " more";
        rest.bounds.setWidth(more_width);
        for (std::size_t n = fit + 1; n < labels.size(); ++n) {
            rest.to.push_back(labels[n].to.front());
        }
        labels.resize(fit);
        if (rest.bounds.getRight() <= room.getWidth()) {
            labels.push_back(std::move(rest));
        }
    }
    for (Label& label : labels) {
        label.bounds.translate(room.getX(), room.getCentreY() - label_height / 2);
    }
    return labels;
}

// ---- The mouse ------------------------------------------------------------------------

const PatchView::Jack* PatchView::jack_at(juce::Point<int> at) const
{
    for (const Jack& jack : drawn_.jacks) {
        if (!jack.held && jack.at.getDistanceFrom(at) <= reach) {
            return &jack;
        }
    }
    return nullptr;
}

const LeftPanel::SourceJack* PatchView::source_at(juce::Point<int> at) const
{
    for (const auto& jack : drawn_.sources) {
        if (jack.in_sight && jack.at.getDistanceFrom(at) <= reach) {
            return &jack;
        }
    }
    return nullptr;
}

const PatchView::Label* PatchView::label_at(juce::Point<int> at) const
{
    for (const Label& label : drawn_.labels) {
        if (label.bounds.contains(at)) {
            return &label;
        }
    }
    return nullptr;
}

SourceTag* PatchView::tag_of(const engine::ModulationDestination& destination) const
{
    for (SourceTag* const tag : SourceTag::all()) {
        if (tag->is_jack() && tag->modulation().destination == destination
            && in_sight(*tag, tag->getLocalBounds().getCentre(), *this)) {
            return tag;
        }
    }
    return nullptr;
}

bool PatchView::hitTest(int x, int y)
{
    // While a Source waits, a click maps it, and the frames say where (UI-93).
    const juce::Point<int> at(x, y);
    return !model_.mapping()
           && (jack_at(at) != nullptr || source_at(at) != nullptr || label_at(at) != nullptr);
}

void PatchView::mouseDown(const juce::MouseEvent& event)
{
    drag_.reset();
    if (event.mods.isPopupMenu()) {
        return;
    }
    const auto at = event.getPosition();
    if (const auto* const source = source_at(at)) {
        drag_ = Drag{.source = source->source, .at = at};
    } else if (const Jack* const jack = jack_at(at)) {
        drag_ = Drag{.destination = jack->destination, .at = at};
        for (Cable& cable : model_.cables()) {
            if (cable.destination == jack->destination) {
                drag_->off.push_back(std::move(cable));
            }
        }
    }
}

void PatchView::mouseDrag(const juce::MouseEvent& event)
{
    if (!drag_) {
        return;
    }
    drag_->moved = drag_->moved || event.getDistanceFromDragStart() >= drag_from;
    drag_->at = event.getPosition();
    repaint();
}

void PatchView::mouseUp(const juce::MouseEvent& event)
{
    const std::optional<Drag> drag = std::exchange(drag_, std::nullopt);
    repaint();
    if (event.mods.isPopupMenu()) {
        return;
    }
    if (drag && drag->moved) {
        refresh(); // for what has moved since the last time
        drop(*drag);
    } else if (drag && drag->source) {
        model_.select(*drag->source);
    } else if (drag && !drag->off.empty()) {
        if (SourceTag* const tag = tag_of(*drag->destination)) {
            tag->triggerClick(); // lists them, as without Patch view
        }
    } else if (const Label* const label = label_at(event.getPosition()); label != nullptr && on_go) {
        if (label->to.size() == 1) {
            const engine::ModulationDestination to = label->to.front();
            on_go(to);
            return;
        }
        juce::PopupMenu menu;
        const juce::Component::SafePointer<PatchView> self(this);
        for (const engine::ModulationDestination& to : label->to) {
            menu.addItem(utf8(model_.destination_name(to)), [self, to] {
                if (self != nullptr) {
                    self->on_go(to);
                }
            });
        }
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(
            localAreaToGlobal(label->bounds)));
    }
}

void PatchView::mouseWheelMove(const juce::MouseEvent& event,
                               const juce::MouseWheelDetails& wheel)
{
    // To what lies under the jack, which may scroll.
    if (const Jack* const jack = jack_at(event.getPosition())) {
        if (SourceTag* const tag = tag_of(jack->destination)) {
            tag->mouseWheelMove(event.getEventRelativeTo(tag), wheel);
        }
    } else if (source_at(event.getPosition()) != nullptr) {
        sources_.scroll(event.getEventRelativeTo(&sources_), wheel);
    }
}

bool PatchView::can_go(const Jack& jack) const
{
    if (!drag_ || jack.held) {
        return false;
    }
    if (drag_->source) {
        return model_.refusal(*drag_->source, jack.destination).empty();
    }
    return std::ranges::any_of(drag_->off, [&](const Cable& cable) {
        return cable.destination != jack.destination
               && model_.move_refusal(cable.amount, jack.destination).empty();
    });
}

bool PatchView::can_go(const LeftPanel::SourceJack& jack) const
{
    return drag_ && drag_->destination && drag_->off.empty()
           && model_.refusal(jack.source, *drag_->destination).empty();
}

void PatchView::drop(const Drag& drag)
{
    const Jack* const jack = jack_at(drag.at);
    const LeftPanel::SourceJack* const source = source_at(drag.at);
    if (drag.source) {
        if (jack != nullptr) {
            done(model_.map(*drag.source, jack->destination));
        }
    } else if (drag.off.empty()) {
        if (source != nullptr) {
            done(model_.map(source->source, *drag.destination));
        }
    } else if (jack != nullptr) {
        if (jack->destination != *drag.destination) {
            with_one_of(drag.off, [this, to = jack->destination](engine::AmountId amount) {
                done(model_.move_amount(amount, to));
            });
        }
    } else if (source == nullptr) {
        with_one_of(drag.off,
                    [this](engine::AmountId amount) { done(model_.remove_amount(amount)); });
    }
}

void PatchView::with_one_of(const std::vector<Cable>& cables,
                            std::function<void(engine::AmountId)> act)
{
    if (cables.size() == 1) {
        act(cables.front().amount);
        return;
    }
    juce::PopupMenu menu;
    menu.addSectionHeader("Which one?");
    const juce::Component::SafePointer<PatchView> self(this);
    for (const Cable& cable : cables) {
        juce::PopupMenu::Item item(utf8(cable.tag + "  " + model_.name_of(cable.source)));
        item.setColour(parts::to_juce(look::source_colour(cable.kind)))
            .setAction([self, act, amount = cable.amount] {
                if (self != nullptr) {
                    act(amount);
                }
            });
        menu.addItem(item);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withMousePosition());
}

void PatchView::done(const std::string& message)
{
    if (on_message) {
        on_message(message);
    }
}

juce::String PatchView::getTooltip()
{
    const auto at = getMouseXYRelative();
    if (const auto* const source = source_at(at)) {
        return utf8(source->tag + " " + source->name) + ". Drag to a jack to map it";
    }
    if (const Jack* const jack = jack_at(at)) {
        return utf8(model_.destination_name(jack->destination))
               + (jack->tag.isEmpty() ? juce::String(". Drag to a Source to map it")
                                      : ", moved by " + jack->tag
                                            + ". Drag the plug off to remove or move the mapping");
    }
    if (const Label* const label = label_at(at)) {
        return "Goes to " + label->name;
    }
    return {};
}

// ---- Painting -------------------------------------------------------------------------

void PatchView::paint_cable(juce::Graphics& g, juce::Point<int> from, juce::Point<int> to,
                            look::Source kind, std::size_t number, bool strong) const
{
    const auto points = hanging_cable({static_cast<double>(from.x), static_cast<double>(from.y)},
                                      {static_cast<double>(to.x), static_cast<double>(to.y)}, number);
    const auto at = [&points](std::size_t n) {
        return juce::Point<double>(points[n].x, points[n].y).toFloat();
    };
    juce::Path path;
    path.startNewSubPath(at(0));
    path.cubicTo(at(1), at(2), at(3));
    const float opacity =
        std::min(1.0F, static_cast<float>(opacity_) / 100.0F + (strong ? 0.3F : 0.0F));
    for (const auto& [colour, width] :
         {std::pair{look::well, 7.0F}, std::pair{look::source_colour(kind), 4.0F}}) {
        g.setColour(parts::to_juce(colour).withAlpha(opacity));
        g.strokePath(path, juce::PathStrokeType(width));
    }
}

void PatchView::paint_drag(juce::Graphics& g) const
{
    const auto place_of = [this](const engine::ModulationSource& source) {
        const auto found =
            std::ranges::find(drawn_.sources, source, &LeftPanel::SourceJack::source);
        return found != drawn_.sources.end() ? &*found : nullptr;
    };
    if (drag_->source) {
        if (const auto* const from = place_of(*drag_->source)) {
            paint_cable(g, from->at, drag_->at, from->kind, 0, true);
            paint_plug(g, drag_->at, from->kind, utf8(from->tag));
        }
    } else if (!drag_->off.empty()) {
        const Cable& first = drag_->off.front();
        if (const auto* const from = place_of(first.source)) {
            paint_cable(g, from->at, drag_->at, first.kind, 0, true);
        }
        paint_plug(g, drag_->at, first.kind, utf8(first.tag),
                   static_cast<int>(drag_->off.size()) - 1);
    } else {
        const auto from = std::ranges::find(drawn_.jacks, *drag_->destination, &Jack::destination);
        if (from != drawn_.jacks.end()) {
            paint_cable(g, from->at, drag_->at, look::Source::note, 0, true);
        }
        paint_plug(g, drag_->at, look::Source::note, {});
    }
}

void PatchView::paint(juce::Graphics& g)
{
    const bool dragging = drag_ && drag_->moved;
    for (const Label& label : drawn_.labels) {
        const auto area = label.bounds.toFloat();
        g.setColour(parts::to_juce(look::field));
        g.fillRoundedRectangle(area, area.getHeight() / 2.0F);
        g.setColour(parts::to_juce(look::edge));
        g.drawRoundedRectangle(area.reduced(0.5F), area.getHeight() / 2.0F, 1.0F);
        g.setColour(parts::to_juce(look::ink));
        g.setFont(parts::font());
        g.drawText(label.name, label.bounds.withTrimmedLeft(28), juce::Justification::centredLeft,
                   false);
        juce::Path sign;
        const float x = area.getRight() - 14.0F;
        sign.startNewSubPath(x, area.getCentreY() - 4.0F);
        sign.lineTo(x + 4.0F, area.getCentreY());
        sign.lineTo(x, area.getCentreY() + 4.0F);
        g.strokePath(sign, juce::PathStrokeType(1.6F));
    }
    for (const Jack& jack : drawn_.jacks) {
        if (!jack.held) {
            paint_jack(g, jack.at);
        }
    }
    for (const auto& jack : drawn_.sources) {
        if (jack.in_sight) {
            paint_jack(g, jack.at);
        }
    }
    for (std::size_t n = 0; n < drawn_.cables.size(); ++n) {
        const Hung& cable = drawn_.cables[n];
        // That of the plug in the hand hangs from the pointer.
        const bool in_hand = dragging && drag_->destination && drag_->off.size() == 1
                             && std::ranges::any_of(drawn_.jacks, [&](const Jack& jack) {
                                    return jack.destination == *drag_->destination
                                           && jack.at == cable.to;
                                });
        if (!in_hand) {
            paint_cable(g, cable.from, cable.to, cable.kind, n, cable.strong);
        }
    }
    // The plugs lie over all cables, at full strength (UI-94).
    for (const Hung& cable : drawn_.cables) {
        g.setColour(parts::to_juce(look::source_colour(cable.kind)));
        g.fillEllipse(around(cable.from, 12.0F));
    }
    for (const Jack& jack : drawn_.jacks) {
        const bool off = dragging && drag_->destination == jack.destination;
        if (jack.tag.isNotEmpty() && !jack.held && !(off && drag_->off.size() == 1)) {
            paint_plug(g, jack.at, jack.kind, jack.tag, jack.more);
        }
    }
    for (const Label& label : drawn_.labels) {
        paint_plug(g, {label.bounds.getX() + reach, label.bounds.getCentreY()}, label.kind,
                   label.tag);
    }
    if (!dragging) {
        return;
    }
    const auto kind_of = [this] {
        return !drag_->off.empty() ? drag_->off.front().kind
               : drag_->source     ? model_.kind_of(*drag_->source)
                                   : look::Source::note;
    };
    for (const Jack& jack : drawn_.jacks) {
        if (can_go(jack)) {
            paint_ring(g, jack.at, kind_of());
        }
    }
    for (const auto& jack : drawn_.sources) {
        if (jack.in_sight && can_go(jack)) {
            paint_ring(g, jack.at, jack.kind);
        }
    }
    paint_drag(g);
}

std::vector<PaintedPart> PatchView::painted_parts() const
{
    std::vector<PaintedPart> all;
    const bool dragging = drag_ && drag_->moved;
    const auto spot = [](juce::Point<int> at) {
        return juce::Rectangle<int>(24, 24).withCentre(at);
    };
    for (const auto& jack : drawn_.sources) {
        if (jack.in_sight) {
            all.push_back({.role = "jack",
                             .name = utf8(jack.tag + " " + jack.name),
                             .value = {},
                             .bounds = spot(jack.at),
                             .colour = parts::to_juce(look::source_colour(jack.kind)),
                             .selected = dragging && can_go(jack)});
        }
    }
    for (const Jack& jack : drawn_.jacks) {
        if (!jack.held) {
            all.push_back(
                {.role = "jack",
                 .name = utf8(model_.destination_name(jack.destination)),
                 .value = jack.tag + (jack.more > 0 ? " +" + juce::String(jack.more) : ""),
                 .bounds = spot(jack.at),
                 .selected = dragging && can_go(jack)});
        }
    }
    for (const Hung& cable : drawn_.cables) {
        all.push_back({.role = "cable",
                         .name = cable.name,
                         .value = cable.strong ? "strong" : "",
                         .bounds = juce::Rectangle<int>(cable.from, cable.to),
                         .colour = parts::to_juce(look::source_colour(cable.kind))});
    }
    for (const Label& label : drawn_.labels) {
        all.push_back({.role = "away",
                         .name = label.name,
                         .value = label.tag,
                         .bounds = label.bounds});
    }
    return all;
}

} // namespace evenflow::app
