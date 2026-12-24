// SPDX-License-Identifier: AGPL-3.0-or-later

#include "take_rows.hpp"

#include "colour_menu.hpp"
#include "keyboard_focus.hpp"
#include "painted_parts.hpp"
#include "part_keys.hpp"
#include "parts.hpp"
#include "timeline_painter.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <utility>

namespace evenflow::app {

using engine::Tick;
using engine::TrackId;

namespace {

constexpr int edge_reach = 4;
constexpr int stripe = 4; // of the track's colour

} // namespace

// ---- One head ----------------------------------------------------------------------------

class TakeRows::Head final : public juce::Component, public PaintsParts {
public:
    Head(TakeRows& owner, TrackId track, std::size_t row) : owner_(owner), track_(track), row_(row)
    {
        listen_.setTooltip("Plays this row in place of the track's clips");
        listen_.onClick = [this] {
            owner_.model_.switch_listening(track_, row_);
            show_state();
        };
        use_.setTooltip("Puts the take, or the part of it that is selected, on the track");
        use_.onClick = [this] { owner_.with_.say(owner_.model_.use_row(track_, row_)); };
        for (juce::TextButton* const button : {&listen_, &use_}) {
            keep_focus_away(*button);
            addAndMakeVisible(*button);
        }
    }

    void show_state()
    {
        const juce::String name = utf8(owner_.model_.name(track_, row_));
        const juce::String track = owner_.with_.name_of(track_);
        const juce::Colour colour = owner_.with_.colour_of(track_);
        listen_.setToggleState(owner_.model_.listens(track_, row_), juce::dontSendNotification);
        if (name != name_ || track != track_name_ || colour != colour_) {
            name_ = name;
            track_name_ = track;
            colour_ = colour;
            setTitle(track + ", " + name);
            listen_.setTitle("Listen: " + track + ", " + name);
            use_.setTitle("Use: " + track + ", " + name);
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(parts::to_juce(look::bar));
        g.setColour(colour_);
        g.fillRect(getLocalBounds().withWidth(stripe));
        g.setColour(parts::to_juce(look::muted));
        g.fillRect(12, 9, 1, 8);
        g.fillRect(12, 17, 6, 1);
        g.setColour(parts::to_juce(look::ink));
        g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
        g.drawText(name_, name_bounds(), juce::Justification::centredLeft, true);
    }
    std::vector<PaintedPart> painted_parts() const override
    {
        return {{.role = "take row", .name = name_, .value = track_name_,
                 .bounds = name_bounds(), .colour = colour_}};
    }

    void resized() override
    {
        use_.setBounds(getWidth() - 54, 5, 46, 24);
        listen_.setBounds(getWidth() - 114, 5, 56, 24);
        if (editor_) {
            editor_->setBounds(name_bounds());
        }
    }

    void mouseMove(const juce::MouseEvent& event) override
    {
        setMouseCursor(on_edge(event) ? juce::MouseCursor::UpDownResizeCursor
                                      : juce::MouseCursor::NormalCursor);
    }
    void mouseDown(const juce::MouseEvent& event) override
    {
        resizes_ = on_edge(event) && !event.mods.isPopupMenu();
        height_ = getHeight();
        if (event.mods.isPopupMenu()) {
            owner_.open_menu(track_, row_, *this, std::nullopt);
        } else if (!resizes_) {
            owner_.focus_on(track_, row_);
        }
    }
    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (resizes_) {
            owner_.with_.set_taller(std::clamp(height_ + event.getDistanceFromDragStartY(),
                                               start_height, most_height)
                                    - start_height);
        }
    }
    void mouseUp(const juce::MouseEvent&) override { resizes_ = false; }
    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        if (!on_edge(event)) {
            rename();
        }
    }

    void rename()
    {
        const auto take = owner_.model_.take_of(track_, row_);
        if (!take) {
            owner_.with_.say("Select one of the takes in this row first.");
            return;
        }
        renamed_ = *take;
        editor_ = std::make_unique<juce::TextEditor>();
        editor_->setTitle("Name of the take");
        editor_->setText(utf8(owner_.model_.own_name(*take)), false);
        editor_->selectAll();
        editor_->onReturnKey = [this] { finish(true); };
        editor_->onEscapeKey = [this] { finish(false); };
        editor_->onFocusLost = [this] { finish(true); };
        addAndMakeVisible(*editor_);
        editor_->setBounds(name_bounds());
        editor_->grabKeyboardFocus();
    }

private:
    void finish(bool apply)
    {
        if (!editor_) {
            return;
        }
        // Taken out first: this is called from the editor's own callbacks.
        const auto editor = std::shared_ptr<juce::TextEditor>(std::move(editor_));
        const std::string name = editor->getText().trim().toStdString();
        removeChildComponent(editor.get());
        juce::MessageManager::callAsync([editor] {});
        if (apply && name != owner_.model_.own_name(renamed_)) {
            owner_.with_.say(owner_.model_.rename(renamed_, name));
            show_state();
        }
    }
    [[nodiscard]] juce::Rectangle<int> name_bounds() const
    {
        return juce::Rectangle<int>(26, 0, std::max(getWidth() - 26 - 120, 0),
                                    std::min(getHeight(), start_height))
            .reduced(0, 5);
    }
    [[nodiscard]] bool on_edge(const juce::MouseEvent& event) const
    {
        return event.y >= getHeight() - edge_reach;
    }

    TakeRows& owner_;
    TrackId track_;
    std::size_t row_;
    juce::String name_;
    juce::String track_name_;
    juce::Colour colour_;
    bool resizes_ = false;
    int height_ = 0;
    juce::TextButton listen_{"Listen"};
    juce::TextButton use_{"Use"};
    std::unique_ptr<juce::TextEditor> editor_;
    engine::ClipId renamed_{};
};

// ---- The takes of one row ----------------------------------------------------------------

class TakeRows::Strip final : public juce::Component, public PaintsParts, public HasFocusWithin {
public:
    Strip(TakeRows& owner, TrackId track, std::size_t row)
        : owner_(owner), track_(track), row_(row)
    {
        setOpaque(true);
        setWantsKeyboardFocus(true);
    }

    void show_state()
    {
        setTitle("Takes: " + owner_.with_.name_of(track_) + ", "
                 + utf8(owner_.model_.name(track_, row_)));
        auto takes = in_sight();
        const auto selected = selected_here();
        const bool listens = owner_.model_.listens(track_, row_);
        const bool reads = std::ranges::any_of(takes, [this](const TakesModel::TakeView& take) {
            return !take.clip.midi && !take.clip.offline
                   && !owner_.with_.timeline.sound_complete(take.clip.id);
        });
        if (takes != seen_ || selected != seen_selected_ || listens != listens_ || reads) {
            seen_ = std::move(takes);
            seen_selected_ = selected;
            listens_ = listens;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(parts::to_juce(look::ground));
        g.setColour(parts::to_juce(look::line));
        for (const timeline_layout::Mark& mark : owner_.with_.marks()) {
            g.fillRect(static_cast<float>(mark.x), 0.0F, 1.0F, static_cast<float>(getHeight()));
        }
        const engine::Colour track = from_juce(owner_.with_.colour_of(track_));
        for (const TakesModel::TakeView& take : in_sight()) {
            paint_take(g, take, take.clip.colour.value_or(track));
        }
        if (const auto selected = selected_here()) {
            g.setColour(parts::to_juce(look::ink));
            g.drawRect(span_of(selected->from, selected->to).withY(0.0F).withHeight(
                           static_cast<float>(getHeight())),
                       2.0F);
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> parts;
        const juce::String row = utf8(owner_.model_.name(track_, row_));
        const auto selected = selected_here();
        const auto span = [this](Tick from, Tick to) {
            return owner_.with_.position_text(from) + " to " + owner_.with_.position_text(to);
        };
        for (const TakesModel::TakeView& take : in_sight()) {
            juce::StringArray says{take.clip.midi ? "notes" : "audio"};
            if (take.clip.offline) {
                says.add("missing");
            }
            if (take.broken_off) {
                says.add("broken off");
            }
            says.add(span(take.clip.start, take.clip.end));
            for (const engine::TickSpan& used : take.used) {
                says.add("used " + span(used.from, used.to));
            }
            if (take.used.empty()) {
                says.add("not used");
            }
            if (owner_.model_.listens(track_, row_)) {
                says.add("listened to");
            }
            parts.push_back({.role = "take", .name = row, .value = says.joinIntoString(", "),
                             .bounds = span_of(take.clip.start, take.clip.end)
                                           .getSmallestIntegerContainer()
                                           .getIntersection(getLocalBounds()),
                             .colour = take.clip.colour
                                           ? parts::to_juce(*take.clip.colour)
                                           : owner_.with_.colour_of(track_),
                             .selected = selected && selected->from < take.clip.end
                                         && selected->to > take.clip.start,
                             .on = take.clip.plays});
        }
        if (selected) {
            parts.push_back({.role = "time selection", .name = "Part of a take",
                             .value = span(selected->from, selected->to),
                             .bounds = span_of(selected->from, selected->to)
                                           .getSmallestIntegerContainer()
                                           .getIntersection(getLocalBounds())});
        }
        return parts;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        grabKeyboardFocus();
        const auto selected = selected_here();
        if (event.getNumberOfClicks() == 1) {
            before_ = selected; // the first click of two selects the whole take
        }
        holds_ = !event.mods.isPopupMenu();
        dragged_ = false;
        pressed_ = tick_at(event.x);
        const bool in = selected && pressed_ >= selected->from && pressed_ < selected->to;
        if (!holds_) {
            if (!in) {
                select_at(pressed_);
            }
            show_state();
            owner_.open_menu(track_, row_, *this, std::nullopt);
            return;
        }
        beginDragAutoRepeat(40); // so that it goes on past the edges
    }
    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!holds_ || (!dragged_ && event.getDistanceFromDragStart() < 3)) {
            return;
        }
        dragged_ = true;
        if (event.x < 0 || event.x > getWidth()) {
            owner_.with_.go_along(event.x < 0 ? std::max(event.x, -60)
                                              : std::min(event.x - getWidth(), 60));
        }
        const auto edge = [&](Tick tick) {
            return event.mods.isAltDown() ? tick : owner_.with_.snapped(tick);
        };
        owner_.model_.select(track_, row_, edge(pressed_), edge(tick_at(event.x)));
        show_state();
    }
    void mouseUp(const juce::MouseEvent&) override
    {
        if (!std::exchange(holds_, false)) {
            return;
        }
        if (!dragged_) {
            select_at(pressed_);
        } else if (owner_.with_.uses() && owner_.model_.selected()) {
            owner_.with_.say(owner_.model_.use());
        }
        show_state();
    }
    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        const Tick at = tick_at(event.x);
        if (event.mods.isPopupMenu()) {
            return;
        }
        if (before_ && at >= before_->from && at < before_->to) {
            owner_.model_.select(track_, row_, before_->from, before_->to);
        } else {
            select_at(at);
        }
        holds_ = false; // the button is still down
        if (owner_.model_.selected()) {
            owner_.with_.say(owner_.model_.use());
        }
        show_state();
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        TakesModel& model = owner_.model_;
        const auto selected = selected_here();
        if (is_menu_key(key)) {
            if (!selected) {
                model.select_next(track_, row_, true, owner_.with_.position());
            }
            show_state();
            owner_.open_menu(track_, row_, *this, focus_within());
            return true;
        }
        if (key == juce::KeyPress::escapeKey && selected) {
            model.clear_selection();
            tell();
            return true;
        }
        if (key.isKeyCode(juce::KeyPress::returnKey) && !key.getModifiers().isCommandDown()) {
            owner_.with_.say(model.use_row(track_, row_));
            tell();
            return true;
        }
        const auto way = arrow_of(key);
        const auto mods = key.getModifiers();
        if (!way || mods.isCommandDown()) {
            return false;
        }
        if (way->y != 0) {
            const std::size_t rows = model.rows(track_);
            if (way->y < 0 ? row_ + 1 >= rows : row_ == 0) {
                return true;
            }
            const std::size_t to = way->y < 0 ? row_ + 1 : row_ - 1; // the lowest is the first
            if (selected) {
                model.select(track_, to, selected->from, selected->to);
            } else {
                model.select_next(track_, to, true, owner_.with_.position());
            }
            owner_.focus_on(track_, to);
            return true;
        }
        if (mods.isShiftDown()) {
            if (!selected) {
                const Tick at = owner_.with_.snapped(owner_.with_.position());
                model.select(track_, row_, at, at + owner_.with_.step());
            } else {
                Tick from = selected->from;
                Tick to = selected->to;
                Tick& edge = alt_held(key) ? from : to;
                const Tick step = owner_.with_.step();
                // To a line first, from a place between two.
                const Tick line = owner_.with_.snapped(edge);
                edge = line != edge && (line > edge) == (way->x > 0) ? line
                                                                    : edge + way->x * step;
                if (from < to) {
                    model.select(track_, row_, from, to);
                }
            }
        } else {
            model.select_next(track_, row_, way->x > 0, owner_.with_.position());
        }
        if (const auto now = selected_here()) {
            owner_.with_.show(alt_held(key) || !mods.isShiftDown() ? now->from : now->to);
        }
        tell();
        return true;
    }
    [[nodiscard]] std::optional<juce::Rectangle<int>> focus_within() const override
    {
        const auto selected = selected_here();
        const auto area = selected ? span_of(selected->from, selected->to)
                                         .getSmallestIntegerContainer()
                                         .getIntersection(getLocalBounds())
                                   : juce::Rectangle<int>();
        return area.isEmpty() ? getLocalBounds() : area;
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return handler_for_parts(*this, [this] {
            const auto parts = painted_parts();
            juce::StringArray says{getTitle()};
            if (const auto selected = selected_here()) {
                says.add("selected " + owner_.with_.position_text(selected->from) + " to "
                         + owner_.with_.position_text(selected->to));
            }
            for (const PaintedPart& part : parts) {
                if (part.role == "take" && part.selected) {
                    says.add(part.value);
                }
            }
            return says.joinIntoString(", ");
        });
    }
    void tell()
    {
        show_state();
        key_mouse::keys_went();
        if (auto* const handler = getAccessibilityHandler()) {
            handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
        }
    }

private:
    [[nodiscard]] std::optional<TakesModel::Selected> selected_here() const
    {
        const auto& selected = owner_.model_.selected();
        return selected && selected->track == track_ && selected->row == row_ ? selected
                                                                               : std::nullopt;
    }
    [[nodiscard]] Tick tick_at(int x) const
    {
        return std::max<Tick>(std::llround(owner_.with_.sight().tick_at(x)), 0);
    }
    void select_at(Tick tick)
    {
        const auto there = owner_.model_.takes(track_, row_, tick, tick + 1);
        if (there.empty()) {
            owner_.model_.clear_selection();
        } else {
            owner_.model_.select(there.front().clip.id);
        }
    }
    [[nodiscard]] std::vector<TakesModel::TakeView> in_sight() const
    {
        const timeline_layout::Sight sight = owner_.with_.sight();
        return owner_.model_.takes(track_, row_, static_cast<Tick>(sight.first),
                                   static_cast<Tick>(sight.tick_at(getWidth())) + 1);
    }
    [[nodiscard]] juce::Rectangle<float> span_of(Tick from, Tick to) const
    {
        const timeline_layout::Sight sight = owner_.with_.sight();
        const double left = std::max(sight.x_of(static_cast<double>(from)), -1.0e6);
        const double right = std::min(sight.x_of(static_cast<double>(to)), 1.0e6);
        return {static_cast<float>(left), 2.0F,
                static_cast<float>(std::max<double>(right - left - 1.0,
                                                    timeline_layout::least_clip_width)),
                static_cast<float>(getHeight() - 4)};
    }

    void paint_take(juce::Graphics& g, const TakesModel::TakeView& take, engine::Colour own) const
    {
        const auto area = span_of(take.clip.start, take.clip.end);
        const bool solid = owner_.model_.listens(track_, row_);
        parts::paint_shape(g, area,
                           {.fill = solid ? own : look::ground,
                            .outline = take.clip.offline ? look::warning : own,
                            .line_width = 1.0F,
                            .dashed = take.broken_off},
                           2.0F);
        const auto inside = area.reduced(1.0F, 4.0F);
        const auto contents = [&](engine::Colour colour) {
            if (!take.clip.offline) {
                g.setColour(parts::to_juce(colour));
                parts::paint_clip_contents(g, inside, owner_.with_.timeline, take.clip,
                                           owner_.with_.sight());
            }
        };
        contents(solid ? look::text_on(own) : look::edge);
        for (const engine::TickSpan& used : take.used) {
            const auto part = span_of(used.from, used.to).getIntersection(area);
            if (part.isEmpty()) {
                continue;
            }
            if (!solid) {
                parts::paint_shape(g, part,
                                   {.fill = look::mix(look::ground, own, 0.25), .outline = own,
                                    .line_width = 1.5F},
                                   0.0F);
                const juce::Graphics::ScopedSaveState saved(g);
                g.reduceClipRegion(part.getSmallestIntegerContainer());
                contents(own);
            }
            g.setColour(parts::to_juce(solid ? look::text_on(own) : own));
            g.fillRect(part.withHeight(4.0F));
        }
    }
    [[nodiscard]] static engine::Colour from_juce(juce::Colour colour)
    {
        return {colour.getRed(), colour.getGreen(), colour.getBlue()};
    }

    TakeRows& owner_;
    TrackId track_;
    std::size_t row_;
    std::vector<TakesModel::TakeView> seen_;
    std::optional<TakesModel::Selected> seen_selected_;
    bool listens_ = false;
    bool holds_ = false; // the mouse does
    bool dragged_ = false;
    Tick pressed_ = 0;
    std::optional<TakesModel::Selected> before_; // a double-click
};

// ---- All of them -------------------------------------------------------------------------

struct TakeRows::Row {
    TrackId track{};
    std::size_t row = 0;
    std::unique_ptr<Head> head;
    std::unique_ptr<Strip> strip;
};

TakeRows::TakeRows(TakesModel& model, Surroundings surroundings)
    : model_(model), with_(std::move(surroundings))
{
}

TakeRows::~TakeRows() = default;

int TakeRows::height() const
{
    return std::clamp(start_height + with_.taller(), start_height, most_height);
}

int TakeRows::room_under(TrackId track) const
{
    return model_.open(track) ? static_cast<int>(model_.rows(track)) * (height() + gap) : 0;
}

std::vector<std::pair<TrackId, std::size_t>> TakeRows::open_rows() const
{
    std::vector<std::pair<TrackId, std::size_t>> all;
    for (const TrackId track : tracks_) {
        for (std::size_t row = model_.open(track) ? model_.rows(track) : 0; row-- > 0;) {
            all.emplace_back(track, row);
        }
    }
    return all;
}

void TakeRows::place(const std::vector<Place>& places, juce::Component& heads,
                     juce::Component& strips)
{
    tracks_.clear();
    std::ranges::transform(places, std::back_inserter(tracks_), &Place::track);
    const auto wanted = open_rows();
    // Those closed go, but not under their own click.
    const auto keep_until_later = [](auto part) {
        if (auto* const parent = part->getParentComponent()) {
            parent->removeChildComponent(part.get());
        }
        juce::MessageManager::callAsync([kept = std::shared_ptr(std::move(part))] {});
    };
    std::erase_if(rows_, [&](std::unique_ptr<Row>& row) {
        if (std::ranges::find(wanted, std::pair{row->track, row->row}) != wanted.end()) {
            return false;
        }
        keep_until_later(std::move(row->head));
        keep_until_later(std::move(row->strip));
        return true;
    });
    std::vector<std::unique_ptr<Row>> rows;
    const int tall = height();
    for (const Place& at : places) {
        int y = 0;
        for (const auto& [track, number] : wanted) {
            if (track != at.track) {
                continue;
            }
            const auto old = std::ranges::find_if(rows_, [&, of = track, n = number](const auto& row) {
                return row != nullptr && row->track == of && row->row == n;
            });
            Row& row = *rows.emplace_back(
                old != rows_.end()
                    ? std::move(*old)
                    : std::make_unique<Row>(Row{track, number,
                                                std::make_unique<Head>(*this, track, number),
                                                std::make_unique<Strip>(*this, track, number)}));
            heads.addAndMakeVisible(*row.head);
            strips.addAndMakeVisible(*row.strip);
            row.head->setBounds(0, at.heads_y + y, heads.getWidth(), tall);
            row.strip->setBounds(0, at.strips_y + y, strips.getWidth(), tall);
            y += tall + gap;
        }
    }
    rows_ = std::move(rows);
    (void)show_state();
}

bool TakeRows::show_state()
{
    const auto wanted = open_rows();
    if (!std::ranges::equal(wanted, rows_, [](const auto& open, const auto& row) {
            return open.first == row->track && open.second == row->row;
        })) {
        return true;
    }
    for (const auto& row : rows_) {
        row->head->show_state();
        const auto* const parent = row->strip->getParentComponent();
        if (parent != nullptr && row->strip->getBounds().intersects(parent->getLocalBounds())) {
            row->strip->show_state();
        }
    }
    return false;
}

void TakeRows::repaint_strips()
{
    for (const auto& row : rows_) {
        row->strip->repaint();
    }
}

bool TakeRows::has_focus() const
{
    return std::ranges::any_of(
        rows_, [](const auto& row) { return row->strip->hasKeyboardFocus(false); });
}

void TakeRows::focus_on(TrackId track, std::size_t row)
{
    for (const auto& each : rows_) {
        if (each->track == track && each->row == row) {
            each->strip->grabKeyboardFocus();
            each->strip->tell();
        } else {
            each->strip->show_state();
        }
    }
}

void TakeRows::open_menu(TrackId track, std::size_t row, juce::Component& at,
                         std::optional<juce::Rectangle<int>> beside)
{
    const auto take = model_.take_of(track, row);
    const auto here = std::ranges::find_if(
        rows_, [&](const auto& each) { return each->track == track && each->row == row; });
    if (here == rows_.end()) {
        return;
    }
    // What the menu is for can be gone when something in it is chosen.
    const juce::Component::SafePointer<Head> head((*here)->head.get());
    const auto say = [this, head](const std::string& refused) {
        if (head != nullptr) {
            with_.say(refused);
        }
    };
    juce::PopupMenu menu;
    menu.addItem("Use Take", take.has_value(), false,
                 [this, say, track, row] { say(model_.use_row(track, row)); });
    menu.addItem("Listen", true, model_.listens(track, row),
                 [this, track, row] { model_.switch_listening(track, row); });
    menu.addSeparator();
    menu.addItem("Rename Take...", take.has_value(), false, [head] {
        if (head != nullptr) {
            head->rename();
        }
    });
    if (take) {
        add_colour_menu(menu, model_.colour(*take),
                        [this, say, id = *take](std::optional<engine::Colour> colour) {
                            say(model_.set_colour(id, colour));
                        });
    }
    menu.addItem("Copy Take", take.has_value(), false, [this, id = take, track, row] {
        const auto& selected = model_.selected();
        if (id && !(selected && selected->track == track && selected->row == row)) {
            model_.select(*id);
        }
        with_.copy();
    });
    menu.addSeparator();
    menu.addItem("Delete Take", take.has_value(), false,
                 [this, say, id = take] { say(model_.remove(*id)); });
    menu.addItem("Delete Unused Takes", model_.can_remove_unused({track}), false,
                 [this, say, track] { say(model_.remove_unused({track})); });
    auto options = juce::PopupMenu::Options().withTargetComponent(&at);
    menu.showMenuAsync(beside ? options.withTargetScreenArea(at.localAreaToGlobal(*beside))
                              : options.withMousePosition());
}

// ---- The button --------------------------------------------------------------------------

TakesButton::TakesButton() : juce::Button({})
{
    keep_focus_away(*this);
}

void TakesButton::show(const juce::String& track, std::size_t rows, bool open)
{
    setTitle("Takes: " + track);
    if (rows != count_) {
        count_ = rows;
        setButtonText(juce::String(static_cast<int>(rows)));
        setTooltip("The takes of this track, in " + juce::String(static_cast<int>(rows))
                   + (rows == 1 ? " row" : " rows"));
        repaint();
    }
    setToggleState(open, juce::dontSendNotification);
}

int TakesButton::wanted_width() const
{
    return count_ == 0 ? 0
                       : 24
                             + juce::roundToInt(parts::width_of(
                                 getButtonText(),
                                 parts::font(look::usual_text, parts::Weight::semi_bold)));
}

void TakesButton::paintButton(juce::Graphics& g, bool over, bool)
{
    const bool on = getToggleState();
    const auto area = getLocalBounds().toFloat();
    if (on || over) {
        g.setColour(parts::to_juce(on ? look::ink : look::field));
        g.fillRoundedRectangle(area, 3.0F);
    }
    g.setColour(parts::to_juce(on ? look::ink_on_light : look::ink));
    for (int n = 0; n < 3; ++n) {
        g.fillRect(5.0F, area.getCentreY() - 6.0F + 5.0F * static_cast<float>(n), 11.0F, 2.0F);
    }
    g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    g.drawText(getButtonText(), area.withTrimmedLeft(20.0F), juce::Justification::centredLeft,
               false);
}

} // namespace evenflow::app
