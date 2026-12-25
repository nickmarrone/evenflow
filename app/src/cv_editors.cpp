// SPDX-License-Identifier: AGPL-3.0-or-later

#include "cv_editors.hpp"

#include "choice_box.hpp"
#include "keyboard_focus.hpp"
#include "painted_parts.hpp"
#include "part_keys.hpp"
#include "name_field.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>
#include <evenflow/app/pitch_names.hpp>
#include <evenflow/app/segment_drawing.hpp>
#include <evenflow/engine/gate_sequencer.hpp>
#include <evenflow/engine/keyframes.hpp>
#include <evenflow/engine/segments.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <utility>
#include <vector>

namespace evenflow::app {

namespace {

constexpr int usual_width = 540;
constexpr float node_size = 9.0F;

juce::String percent(double part)
{
    return juce::String(juce::roundToInt(part * 100.0)) + "%";
}

juce::String volts(double value)
{
    return juce::String(value, 1) + " V";
}

juce::Colour colour_of(look::Source kind)
{
    return parts::to_juce(look::source_colour(kind));
}

// What the three have in common.
template <class Kind>
class Drawn : public CvStrip::Picture,
              public PaintsParts,
              public HasFocusWithin,
              public juce::SettableTooltipClient {
public:
    Drawn(CvEditor editor, std::initializer_list<const char*> roles)
        : editor_(std::move(editor)), keys_(*this, *this, roles, 2)
    {
        setMouseClickGrabsKeyboardFocus(false);
    }
    void show(const CvPatchModel::Card& card) override
    {
        on_ = card.on;
        if (const Kind* const now = module(); now != nullptr && !(shown_ && *shown_ == *now)) {
            shown_ = *now;
            changed();
        }
        repaint();
    }
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key.isKeyCode(juce::KeyPress::deleteKey)
            || key.isKeyCode(juce::KeyPress::backspaceKey)) {
            return remove();
        }
        return keys_.key_pressed(key);
    }
    [[nodiscard]] std::optional<juce::Rectangle<int>> focus_within() const override
    {
        return keys_.bounds();
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return handler_for_parts(*this, [this] { return keys_.told(); });
    }

protected:
    [[nodiscard]] const Kind* module() const
    {
        const engine::Modulator* const now = editor_.modulation.modulator(editor_.module);
        return now != nullptr ? std::get_if<Kind>(&now->kind) : nullptr;
    }
    // `what` changes it, or says why it cannot.
    template <class What>
    void change(const char* name, What&& what, Gesture gesture = {})
    {
        editor_.done(editor_.modulation.change_module(
            editor_.module, name,
            [&what](engine::ModulatorKind& kind) -> std::string {
                Kind* const module = std::get_if<Kind>(&kind);
                return module != nullptr ? what(*module) : std::string();
            },
            gesture));
        if (const Kind* const now = module()) { // at once, and not with the next refresh
            shown_ = *now;
            changed();
        }
        repaint();
    }
    virtual void changed() {}
    // What Delete does.
    virtual bool remove() { return false; }
    [[nodiscard]] juce::Colour colour(look::Source kind) const
    {
        return on_ ? colour_of(kind) : parts::to_juce(look::muted);
    }
    [[nodiscard]] bool gate_is_on(std::size_t output) const
    {
        return editor_.modulation.volts(engine::ModuleOutput{editor_.module, output}).value_or(0.0)
               > 1.0;
    }

    CvEditor editor_;
    std::optional<Kind> shown_;
    bool on_ = true;
    PartKeys keys_;
};

// ---- Segments ---------------------------------------------------------------------------

class SegmentCurve final : public Drawn<engine::Segments> {
public:
    using S = engine::Segments;

    explicit SegmentCurve(CvEditor editor)
        : Drawn(std::move(editor), {"segment", "segment end", "loop"})
    {
        setTitle(utf8(editor_.name) + " curve");
        setTooltip("Drag a point: up for its level, aside for its time. Drag the name of a "
                   "segment to move it, and across the line over the names for a loop");
    }
    [[nodiscard]] int least_width() const override
    {
        const S* const now = module();
        const auto count = now != nullptr ? static_cast<int>(now->segments.size()) : 1;
        return std::max(usual_width,
                        count * static_cast<int>(SegmentDrawing::least_width) + 2 * edge);
    }
    [[nodiscard]] std::vector<Button> buttons() override
    {
        const auto flag = [this](const char* name, const char* tip, S::Setting setting,
                                 bool S::*is) {
            const S* const now = module();
            return Button{.name = name, .tip = tip, .on = now != nullptr && now->*is,
                          .press = [this, setting, is] {
                              if (const S* const at = module()) {
                                  editor_.done(editor_.modulation.set_setting(
                                      editor_.module, setting, at->*is ? 0.0 : 1.0));
                              }
                          }};
        };
        return {{.name = "+ Segment",
                 .tip = "Adds a segment after the one picked",
                 .on = {},
                 .press = [this] { add(); }},
                flag("Steps", "Each gate moves it on by one segment", S::steps, &S::by_steps),
                flag("Loop", "Goes round the segments under the yellow line while the gate is on",
                     S::looped, &S::loop),
                flag("For ever", "The loop goes on without a gate", S::ever, &S::for_ever),
                flag("From zero", "A gate starts it from 0 V, and not from where it is", S::zero,
                     &S::from_zero)};
    }
    void show_voltages() override
    {
        std::optional<std::size_t> now;
        for (std::size_t n = 0; shown_ && n < shown_->segments.size() && !now; ++n) {
            if (gate_is_on(S::gate + n)) {
                now = n;
            }
        }
        if (now != runs_) {
            runs_ = now;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        g.setColour(parts::to_juce(look::well));
        g.fillRoundedRectangle(getLocalBounds().toFloat(), 2.0F);
        if (!shown_) {
            return;
        }
        const S& tool = *shown_;
        const auto plot = plot_area();
        const SegmentDrawing drawn = drawing();
        const auto x_of = [&](double x) { return plot.getX() + static_cast<float>(x); };
        const auto y_of = [&](double at) {
            return plot.getY() + static_cast<float>(drawn.y_of(at));
        };
        if (runs_ && *runs_ < drawn.pieces().size()) {
            const auto& piece = drawn.pieces()[*runs_];
            g.setColour(parts::to_juce(look::field));
            g.fillRect(juce::Rectangle<float>::leftTopRightBottom(
                x_of(piece.left), plot.getY(), x_of(piece.right), plot.getBottom()));
        }
        g.setColour(parts::to_juce(look::line));
        g.drawHorizontalLine(juce::roundToInt(y_of(0.0)), plot.getX(), plot.getRight());
        for (const auto& piece : drawn.pieces()) {
            g.drawVerticalLine(juce::roundToInt(x_of(piece.right)), plot.getY(), plot.getBottom());
        }
        g.setColour(parts::to_juce(look::muted));
        g.setFont(parts::font(look::smallest_text));
        for (const double at : {drawn.scale().low, 0.0, drawn.scale().high}) {
            g.drawText(volts(at).replace(".0", ""),
                       juce::Rectangle<float>(0.0F, y_of(at) - 7.0F, static_cast<float>(edge) - 4.0F,
                                              14.0F),
                       juce::Justification::centredRight, false);
        }

        juce::Path line;
        line.startNewSubPath(x_of(0.0), y_of(drawn.volts_at(0.0)));
        for (std::size_t n = 0; n < drawn.pieces().size(); ++n) {
            const auto& piece = drawn.pieces()[n];
            for (double x = piece.left + 1.0; x < piece.right; x += 2.0) {
                line.lineTo(x_of(x), y_of(drawn.volts_at(x)));
            }
            line.lineTo(x_of(piece.right), y_of(piece.to));
        }
        g.setColour(colour(look::Source::envelope));
        g.strokePath(line, juce::PathStrokeType(2.0F));
        g.setColour(parts::to_juce(look::ink));
        for (const auto& piece : drawn.pieces()) {
            g.fillEllipse(juce::Rectangle<float>(node_size, node_size)
                              .withCentre({x_of(piece.right), y_of(piece.to)}));
        }

        if (tool.loop) {
            g.setColour(parts::to_juce(look::live));
            g.fillRect(loop_area(drawn).toFloat().withSizeKeepingCentre(
                static_cast<float>(loop_area(drawn).getWidth()), 3.0F));
        }
        const std::size_t picked = editor_.patch.picked(editor_.module);
        g.setFont(parts::font());
        for (std::size_t n = 0; n < drawn.pieces().size(); ++n) {
            const auto area = label_of(drawn, n).toFloat().reduced(1.0F, 0.0F);
            g.setColour(parts::to_juce(n == picked ? look::ink : look::field));
            g.fillRoundedRectangle(area, 2.0F);
            g.setColour(parts::to_juce(n == picked ? look::ink_on_light : look::ink));
            const juce::String number(n + 1);
            const juce::String all = number + " " + kind_name(tool.segments[n].kind);
            g.drawText(parts::width_of(all, parts::font()) < area.getWidth() - 6.0F ? all : number,
                       area.reduced(3.0F, 0.0F), juce::Justification::centredLeft, false);
        }
    }

    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> all;
        if (!shown_) {
            return all;
        }
        const SegmentDrawing drawn = drawing();
        const std::size_t picked = editor_.patch.picked(editor_.module);
        const auto plot = plot_area();
        for (std::size_t n = 0; n < drawn.pieces().size(); ++n) {
            const S::Segment& segment = shown_->segments[n];
            all.push_back({.role = "segment",
                           .name = juce::String("Segment ") + juce::String(n + 1),
                           .value = kind_name(segment.kind),
                           .bounds = label_of(drawn, n),
                           .selected = n == picked,
                           .on = n == runs_});
            const auto& piece = drawn.pieces()[n];
            all.push_back(
                {.role = "segment end",
                 .name = juce::String("End of segment ") + juce::String(n + 1),
                 .value = volts(segment.level),
                 .bounds = juce::Rectangle<int>(12, 12).withCentre(
                     {juce::roundToInt(plot.getX() + static_cast<float>(piece.right)),
                      juce::roundToInt(plot.getY() + static_cast<float>(drawn.y_of(piece.to)))}),
                 .selected = n == picked});
        }
        all.push_back({.role = "loop",
                       .name = "Loop",
                       .value = juce::String(shown_->loop_first) + " to "
                                + juce::String(shown_->loop_last),
                       .bounds = loop_area(drawn),
                       .on = shown_->loop});
        return all;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (!shown_ || event.mods.isPopupMenu()) {
            return;
        }
        start_ = drawing();
        original_ = *shown_;
        gesture_ = Gesture::start();
        const auto plot = plot_area();
        const auto x = static_cast<double>(event.position.x - plot.getX());
        const std::size_t at = start_->segment_at(x);
        if (event.position.y >= static_cast<float>(getHeight() - names_height)) {
            hold_ = Hold::name;
            held_ = at;
        } else if (event.position.y >= static_cast<float>(getHeight() - names_height - loop_height)) {
            hold_ = Hold::loop;
            held_ = at;
            return;
        } else if (const auto end = start_->end_at(
                           x, static_cast<double>(event.position.y - plot.getY()))) {
            hold_ = Hold::end;
            held_ = *end;
            const auto& piece = start_->pieces()[held_];
            off_ = {static_cast<float>(piece.right - x),
                    static_cast<float>(start_->y_of(piece.to))
                        - (event.position.y - plot.getY())};
        } else {
            hold_ = Hold::none;
            held_ = at;
        }
        pick(held_);
    }
    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!start_ || (!drags_ && event.getDistanceFromDragStart() < 2)) {
            return;
        }
        drags_ = true;
        const auto plot = plot_area();
        const auto x = static_cast<double>(event.position.x - plot.getX());
        switch (hold_) {
        case Hold::none: break;
        case Hold::end:
            change("Change Segment", [&](S& tool) {
                tool = start_->with_end_at(held_, x + static_cast<double>(off_.x),
                                           static_cast<double>(event.position.y - plot.getY()
                                                               + off_.y));
                return std::string();
            }, gesture_);
            break;
        case Hold::name: {
            const std::size_t to = start_->segment_at(x);
            change("Move Segment", [&](S& tool) {
                tool = original_;
                tool.move(held_, to);
                return std::string();
            }, gesture_);
            pick(to);
            break;
        }
        case Hold::loop: {
            const std::size_t to = start_->segment_at(x);
            change("Change Loop", [&](S& tool) {
                tool.loop = true;
                tool.loop_first = static_cast<int>(std::min(held_, to)) + 1;
                tool.loop_last = static_cast<int>(std::max(held_, to)) + 1;
                return std::string();
            }, gesture_);
            break;
        }
        }
    }
    void mouseUp(const juce::MouseEvent&) override
    {
        start_.reset(); // and with it the scale
        drags_ = false;
        hold_ = Hold::none;
        repaint();
    }

private:
    static constexpr int edge = 34;
    static constexpr int names_height = 22;
    static constexpr int loop_height = 9;
    enum class Hold { none, end, name, loop };

    static juce::String kind_name(engine::SegmentKind kind)
    {
        return kind == engine::SegmentKind::ramp   ? "Ramp"
               : kind == engine::SegmentKind::hold ? "Hold"
                                                   : "Wait";
    }
    [[nodiscard]] juce::Rectangle<float> plot_area() const
    {
        return getLocalBounds()
            .toFloat()
            .withTrimmedLeft(static_cast<float>(edge))
            .withTrimmedRight(8.0F)
            .withTrimmedTop(8.0F)
            .withTrimmedBottom(static_cast<float>(names_height + loop_height) + 4.0F);
    }
    // While the mouse drags, to the scale it had when that began.
    [[nodiscard]] SegmentDrawing drawing() const
    {
        const auto plot = plot_area();
        return {*shown_,
                [this](const engine::LfoCycle& length) {
                    return editor_.modulation.seconds_of(length);
                },
                static_cast<double>(std::max(1.0F, plot.getWidth())),
                static_cast<double>(std::max(1.0F, plot.getHeight())),
                start_ && hold_ == Hold::end ? std::optional(start_->scale()) : std::nullopt};
    }
    [[nodiscard]] juce::Rectangle<int> label_of(const SegmentDrawing& drawn, std::size_t n) const
    {
        const auto& piece = drawn.pieces()[n];
        const float x = plot_area().getX();
        return juce::Rectangle<int>::leftTopRightBottom(
            juce::roundToInt(x + static_cast<float>(piece.left)), getHeight() - names_height,
            juce::roundToInt(x + static_cast<float>(piece.right)), getHeight() - 2);
    }
    [[nodiscard]] juce::Rectangle<int> loop_area(const SegmentDrawing& drawn) const
    {
        const std::size_t last = drawn.pieces().size() - 1;
        const auto first = std::min(static_cast<std::size_t>(shown_->loop_first) - 1, last);
        const auto end = std::min(static_cast<std::size_t>(shown_->loop_last) - 1, last);
        return label_of(drawn, first)
            .getUnion(label_of(drawn, end))
            .withY(getHeight() - names_height - loop_height)
            .withHeight(loop_height);
    }
    void pick(std::size_t segment)
    {
        if (segment != editor_.patch.picked(editor_.module)) {
            editor_.patch.pick(editor_.module, segment);
            repaint();
            editor_.on_pick();
        }
    }
    void add()
    {
        const std::size_t after = editor_.patch.picked(editor_.module);
        change("Add Segment", [after](S& tool) {
            S::Segment made = tool.segments.at(after);
            made.id = 0;
            return tool.insert(after + 1, made) ? std::string()
                                                : std::string("There is no room for another.");
        });
        pick(after + 1);
    }
    bool remove() override
    {
        const std::size_t at = editor_.patch.picked(editor_.module);
        change("Remove Segment", [at](S& tool) {
            return tool.remove(at) ? std::string() : std::string("The last segment stays.");
        });
        editor_.on_pick();
        return true;
    }

    std::optional<SegmentDrawing> start_; // as it was when the mouse was pressed
    S original_;
    Gesture gesture_;
    Hold hold_ = Hold::none;
    std::size_t held_ = 0;
    juce::Point<float> off_;
    bool drags_ = false;
    std::optional<std::size_t> runs_;
};

// ---- Keyframes --------------------------------------------------------------------------

class KeyframeLanes final : public Drawn<engine::Keyframes> {
public:
    using K = engine::Keyframes;

    explicit KeyframeLanes(CvEditor editor)
        : Drawn(std::move(editor), {"keyframe", "level", "position"})
    {
        setTitle(utf8(editor_.name) + " keyframes");
        setTooltip("Drag a keyframe along the line, with Ctrl a copy of it, and in a lane the "
                   "level it has there. Double-click the line for a new one. A drag anywhere else "
                   "moves Position");
    }
    [[nodiscard]] int least_width() const override { return 440; }
    [[nodiscard]] std::vector<Button> buttons() override
    {
        return {{.name = "Add keyframe",
                 .tip = "Keeps the levels as they are now at Position",
                 .on = {},
                 .press =
                     [this] {
                         change("Add Keyframe", [](K& tool) {
                             return tool.add() ? std::string()
                                               : std::string("There is a keyframe there already.");
                         });
                     }},
                {.name = "+ Channel",
                 .tip = "Adds a channel",
                 .on = {},
                 .press = [this] { editor_.done(editor_.patch.add_part(editor_.module)); }}};
    }
    void show_voltages() override
    {
        const auto now = editor_.modulation.modulation_of(position_setting()).now;
        if (now != now_) {
            now_ = now;
            repaint();
        }
    }
    void paint(juce::Graphics& g) override
    {
        g.setColour(parts::to_juce(look::well));
        g.fillRoundedRectangle(getLocalBounds().toFloat(), 2.0F);
        if (!shown_) {
            return;
        }
        K tool = *shown_;
        const float trying = tool.trying ? 0.4F : 1.0F; // the keyframes are not heard then
        tool.trying = false;
        const auto lanes = lanes_area();
        const std::size_t count = tool.channels.size();
        g.setColour(parts::to_juce(look::line));
        for (std::size_t n = 1; n <= count; ++n) {
            g.drawHorizontalLine(juce::roundToInt(lane(n - 1).getBottom()), lanes.getX(),
                                 lanes.getRight());
        }
        for (const K::Keyframe& each : tool.keyframes) {
            g.drawVerticalLine(juce::roundToInt(x_of(each.position)), lanes.getY(),
                               lanes.getBottom());
        }
        std::vector<juce::Path> lines(count);
        for (float x = x_of(0.0); x <= x_of(1.0); x += 2.0F) {
            const auto levels = tool.levels_at(position_at(x));
            for (std::size_t n = 0; n < count; ++n) {
                const float y = y_of(n, levels[n]);
                lines[n].isEmpty() ? lines[n].startNewSubPath(x, y) : lines[n].lineTo(x, y);
            }
        }
        g.setColour(colour(look::Source::envelope).withMultipliedAlpha(trying));
        for (const juce::Path& line : lines) {
            g.strokePath(line, juce::PathStrokeType(1.8F));
        }
        g.setColour(parts::to_juce(look::ink));
        for (const K::Keyframe& each : tool.keyframes) {
            for (std::size_t n = 0; n < count; ++n) {
                g.fillEllipse(juce::Rectangle<float>(5.0F, 5.0F)
                                  .withCentre({x_of(each.position), y_of(n, each.levels[n])}));
            }
        }
        // The line of the keyframes.
        const auto below = line_area();
        g.setColour(parts::to_juce(look::edge));
        g.drawRoundedRectangle(below.reduced(0.5F, 7.5F), 2.0F, 1.0F);
        const auto on = tool.keyframe_at(tool.position);
        for (std::size_t n = 0; n < tool.keyframes.size(); ++n) {
            juce::Path diamond;
            diamond.addRectangle(juce::Rectangle<float>(10.0F, 10.0F).withCentre({}));
            diamond.applyTransform(
                juce::AffineTransform::rotation(juce::MathConstants<float>::pi / 4.0F)
                    .translated(x_of(tool.keyframes[n].position), below.getCentreY()));
            g.setColour(n == on ? parts::to_juce(look::ink) : colour(look::Source::envelope));
            g.fillPath(diamond);
        }
        g.setColour(parts::to_juce(look::live));
        const float at = x_of(std::clamp(now_.value_or(tool.position), 0.0, 1.0));
        g.fillRect(at - 1.0F, lanes.getY(), 2.0F, below.getBottom() - lanes.getY());
    }
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> all;
        if (!shown_) {
            return all;
        }
        const auto on = shown_->keyframe_at(shown_->position);
        const auto around = [](float x, float y, int size) {
            return juce::Rectangle<int>(size, size).withCentre(
                {juce::roundToInt(x), juce::roundToInt(y)});
        };
        for (std::size_t n = 0; n < shown_->keyframes.size(); ++n) {
            const K::Keyframe& each = shown_->keyframes[n];
            const juce::String name = "Keyframe " + juce::String(n + 1);
            all.push_back({.role = "keyframe",
                           .name = name,
                           .value = percent(each.position),
                           .bounds = around(x_of(each.position), line_area().getCentreY(), 14),
                           .selected = n == on});
            for (std::size_t c = 0; c < shown_->channels.size(); ++c) {
                all.push_back({.role = "level",
                               .name = name + " of channel " + juce::String(c + 1),
                               .value = percent(each.levels[c]),
                               .bounds = around(x_of(each.position), y_of(c, each.levels[c]), 10),
                               .selected = n == on});
            }
        }
        if (!on) {
            all.push_back({.role = "position",
                           .name = "Position",
                           .value = percent(shown_->position),
                           .bounds = around(x_of(shown_->position), line_area().getCentreY(), 14)});
        }
        return all;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (!shown_ || event.mods.isPopupMenu()) {
            return;
        }
        gesture_ = Gesture::start();
        original_ = *shown_;
        held_ = keyframe_near(event.position.x);
        channel_.reset();
        if (!line_area().contains(event.position) && held_) {
            for (std::size_t n = 0; n < shown_->channels.size(); ++n) {
                if (lane(n).contains(event.position)) {
                    channel_ = n;
                }
            }
            off_ = channel_ ? y_of(*channel_, original_.keyframes[*held_].levels[*channel_])
                                  - event.position.y
                            : 0.0F;
        } else {
            off_ = held_ ? x_of(original_.keyframes[*held_].position) - event.position.x : 0.0F;
        }
        // Position goes there, or onto the keyframe.
        const double to = held_ ? original_.keyframes[*held_].position
                                : position_at(event.position.x);
        change("Change Position", [to](K& tool) {
            tool.move_to(to);
            return std::string();
        }, gesture_);
    }
    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!shown_ || !original_.channels.size()
            || (!drags_ && event.getDistanceFromDragStart() < 2)) {
            return;
        }
        drags_ = true;
        if (held_ && channel_) {
            const double level = level_at(*channel_, event.position.y + off_);
            change("Change Keyframe", [&](K& tool) {
                tool = original_;
                tool.move_to(tool.keyframes[*held_].position);
                tool.turn(*channel_, level);
                return std::string();
            }, gesture_);
        } else if (held_) {
            const double to = position_at(event.position.x + off_);
            const bool copy = event.mods.isCtrlDown() || event.mods.isCommandDown();
            change(copy ? "Copy Keyframe" : "Move Keyframe", [&](K& tool) {
                K moved = original_;
                if (copy ? moved.copy(*held_, to) : moved.move(*held_, to)) {
                    moved.move_to(to);
                    tool = std::move(moved);
                }
                return std::string(); // over another one it waits
            }, gesture_);
        } else {
            change("Change Position", [&](K& tool) {
                tool.move_to(position_at(event.position.x));
                return std::string();
            }, gesture_);
        }
    }
    void mouseUp(const juce::MouseEvent&) override
    {
        drags_ = false;
        held_.reset();
        channel_.reset();
    }
    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        if (shown_ && line_area().contains(event.position) && !keyframe_near(event.position.x)) {
            change("Add Keyframe", [&](K& tool) {
                tool.move_to(position_at(event.position.x));
                (void)tool.add();
                return std::string();
            });
        }
    }

private:
    [[nodiscard]] engine::ModulatorSettingDestination position_setting() const
    {
        return {.modulator = editor_.module, .setting = K::place};
    }
    [[nodiscard]] juce::Rectangle<float> line_area() const
    {
        return getLocalBounds().toFloat().removeFromBottom(34.0F).reduced(4.0F, 0.0F);
    }
    [[nodiscard]] juce::Rectangle<float> lanes_area() const
    {
        return getLocalBounds().toFloat().withTrimmedBottom(34.0F).reduced(4.0F, 0.0F);
    }
    [[nodiscard]] juce::Rectangle<float> lane(std::size_t n) const
    {
        const auto all = lanes_area();
        const float high = all.getHeight() / static_cast<float>(shown_->channels.size());
        return all.withY(all.getY() + high * static_cast<float>(n)).withHeight(high);
    }
    [[nodiscard]] float x_of(double position) const
    {
        const auto all = lanes_area().reduced(8.0F, 0.0F);
        return all.getX() + static_cast<float>(position) * all.getWidth();
    }
    [[nodiscard]] double position_at(float x) const
    {
        const auto all = lanes_area().reduced(8.0F, 0.0F);
        return std::clamp(static_cast<double>((x - all.getX()) / std::max(1.0F, all.getWidth())),
                          0.0, 1.0);
    }
    [[nodiscard]] float y_of(std::size_t channel, double level) const
    {
        const auto area = lane(channel).reduced(0.0F, 4.0F);
        return area.getBottom() - static_cast<float>(level) * area.getHeight();
    }
    [[nodiscard]] double level_at(std::size_t channel, float y) const
    {
        const auto area = lane(channel).reduced(0.0F, 4.0F);
        const auto level =
            static_cast<double>((area.getBottom() - y) / std::max(1.0F, area.getHeight()));
        return std::clamp(std::round(level * 100.0) / 100.0, 0.0, 1.0);
    }
    [[nodiscard]] std::optional<std::size_t> keyframe_near(float x) const
    {
        std::optional<std::size_t> found;
        float best = 9.0F;
        for (std::size_t n = 0; n < shown_->keyframes.size(); ++n) {
            const float away = std::abs(x_of(shown_->keyframes[n].position) - x);
            if (away <= best) {
                best = away;
                found = n;
            }
        }
        return found;
    }
    bool remove() override
    {
        change("Remove Keyframe", [](K& tool) {
            const auto on = tool.keyframe_at(tool.position);
            if (!on) {
                return std::string("Position is on no keyframe.");
            }
            tool.remove(*on);
            return std::string();
        });
        return true;
    }

    K original_;
    Gesture gesture_;
    std::optional<std::size_t> held_;    // a keyframe
    std::optional<std::size_t> channel_; // whose level it is that moves
    float off_ = 0.0F;
    bool drags_ = false;
    std::optional<double> now_; // where Position is with what CV adds
};

// ---- The Gate Sequencer -----------------------------------------------------------------

class GateRows final : public Drawn<engine::GateSequencer> {
public:
    using G = engine::GateSequencer;

    explicit GateRows(CvEditor editor) : Drawn(std::move(editor), {"step"})
    {
        setTitle(utf8(editor_.name) + " gates");
        setTooltip("Drag across the steps to put them on or off, or to draw what is chosen above");
    }
    [[nodiscard]] int least_width() const override
    {
        return std::max(usual_width + rows_width, rows_width + 24 * most_steps());
    }
    [[nodiscard]] std::size_t output_rows() const override
    {
        const G* const now = module();
        return now != nullptr ? now->rows.size() : 0;
    }
    [[nodiscard]] std::vector<Button> buttons() override
    {
        std::vector<Button> all{
            {.name = "+ Row",
             .tip = "Adds a row of gates",
             .on = {},
             .press = [this] { editor_.done(editor_.patch.add_part(editor_.module)); }}};
        for (const auto& [draws, name, title, tip] :
             {std::tuple{Draws::gates, "Gates", "Draw gates", "A stroke puts steps on or off"},
              std::tuple{Draws::ties, "Ties", "Draw ties", "A stroke lets the gates stay on over the next step"},
              std::tuple{Draws::length, "Length", "Draw length", "Draws how much of its step a gate is on"},
              std::tuple{Draws::velocity, "Velocity", "Draw velocity", "Draws the velocity of the gates"},
              std::tuple{Draws::chance, "Chance", "Draw chance", "Draws how often a gate comes"},
              std::tuple{Draws::repeats, "Repeats", "Draw repeats", "Draws how many gates there are in a step"}}) {
            all.push_back({.name = name, .tip = tip, .on = draws_ == draws, .press = [this, draws] {
                               draws_ = draws;
                               repaint();
                           }, .title = title});
        }
        return all;
    }
    void show_voltages() override
    {
        std::array<std::optional<std::size_t>, G::max_rows> now;
        for (std::size_t n = 0; n < now.size(); ++n) {
            now[n] = editor_.modulation.gate_step(editor_.module, n);
        }
        if (now != at_) {
            at_ = now;
            repaint();
        }
    }
    void resized() override
    {
        for (std::size_t n = 0; n < boxes_.size(); ++n) {
            auto area = row_area(n).withWidth(rows_width - 6).withTrimmedLeft(2);
            // The name goes over the boxes where there is room, else it is in the names of its outputs.
            const bool named = area.getHeight() >= 42;
            boxes_[n].name->setVisible(named);
            area = area.withSizeKeepingCentre(area.getWidth(),
                                              std::min(named ? 42 : 24, area.getHeight()));
            if (named) {
                boxes_[n].name->setBounds(area.removeFromTop(18).withTrimmedLeft(2));
            }
            boxes_[n].steps->setBounds(area.removeFromLeft(area.getWidth() / 2 - 2));
            boxes_[n].note->setBounds(area.withTrimmedLeft(4));
        }
    }
    void paint(juce::Graphics& g) override
    {
        if (!shown_) {
            return;
        }
        const juce::Colour lit = colour(look::Source::sequencer);
        for (std::size_t r = 0; r < shown_->rows.size(); ++r) {
            const G::Row& row = shown_->rows[r];
            for (std::size_t n = 0; n < row.steps.size(); ++n) {
                const G::Step& step = row.steps[n];
                const auto cell = step_area(r, n).toFloat().reduced(1.0F);
                g.setColour(parts::to_juce(n % 4 == 0 ? look::field : look::well));
                g.fillRoundedRectangle(cell, 2.0F);
                g.setColour(parts::to_juce(look::edge));
                g.drawRoundedRectangle(cell.reduced(0.5F), 2.0F, 1.0F);
                if (at_[r] == n) {
                    g.setColour(parts::to_juce(look::ink));
                    g.drawRoundedRectangle(cell.reduced(1.0F), 2.0F, 2.0F);
                }
                const auto inside = cell.reduced(2.0F);
                if (draws_ == Draws::gates || draws_ == Draws::ties) {
                    if (!step.on) {
                        continue;
                    }
                    // As long as its gates, as strong as its chance, as high as its velocity.
                    const juce::Colour bar =
                        at_[r] == n && on_ ? parts::to_juce(look::live) : lit;
                    g.setColour(bar.withMultipliedAlpha(static_cast<float>(0.35 + 0.65 * step.chance)));
                    const auto part = inside.withTrimmedTop(
                        inside.getHeight() * (0.6F - 0.6F * static_cast<float>(step.velocity) / 127.0F));
                    const float each = part.getWidth() / static_cast<float>(step.repeats);
                    for (int at = 0; at < step.repeats; ++at) {
                        const bool last = at + 1 == step.repeats;
                        const float wide = last && step.tied
                                               ? each + 4.0F
                                               : std::max(1.5F, each * static_cast<float>(step.length));
                        g.fillRect(part.getX() + each * static_cast<float>(at), part.getY(), wide,
                                   part.getHeight());
                    }
                } else {
                    g.setColour(step.on ? lit : parts::to_juce(look::muted).withMultipliedAlpha(0.5F));
                    g.fillRect(inside.withTop(value_y(r, step)));
                }
            }
        }
    }
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> all;
        for (std::size_t r = 0; shown_ && r < shown_->rows.size(); ++r) {
            for (std::size_t n = 0; n < shown_->rows[r].steps.size(); ++n) {
                const G::Step& step = shown_->rows[r].steps[n];
                auto bounds = step_area(r, n);
                if (draws_ != Draws::gates && draws_ != Draws::ties) {
                    // Its upper edge is what there is to drag.
                    const int y = juce::roundToInt(value_y(r, step));
                    bounds = bounds.withY(y - 3).withHeight(6);
                }
                all.push_back({.role = "step",
                               .name = "Row " + juce::String(r + 1) + " step " + juce::String(n + 1),
                               .value = told(step),
                               .bounds = bounds,
                               .selected = at_[r] == n,
                               .on = step.on});
            }
        }
        return all;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        const auto at = step_at(event.position);
        if (!at || event.mods.isPopupMenu()) {
            return;
        }
        gesture_ = Gesture::start();
        last_ = event.position;
        row_ = at->first;
        const G::Step& step = shown_->rows[at->first].steps[at->second];
        puts_ = draws_ == Draws::ties ? !step.tied : !step.on;
        if (draws_ == Draws::gates || draws_ == Draws::ties) {
            draw(event.position);
        }
    }
    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (last_) {
            draw(event.position);
        }
    }
    void mouseUp(const juce::MouseEvent&) override { last_.reset(); }

private:
    enum class Draws { gates, ties, length, velocity, chance, repeats };
    struct Boxes {
        std::unique_ptr<NameField> name;
        std::unique_ptr<ChoiceBox> steps;
        std::unique_ptr<ChoiceBox> note;
    };
    static constexpr int rows_width = 128;

    [[nodiscard]] int most_steps() const
    {
        std::size_t most = 1;
        if (const G* const now = module()) {
            for (const G::Row& row : now->rows) {
                most = std::max(most, row.steps.size());
            }
        }
        return static_cast<int>(most);
    }
    [[nodiscard]] juce::Rectangle<int> row_area(std::size_t row) const
    {
        const int high = getHeight() / static_cast<int>(std::max<std::size_t>(1, boxes_.size()));
        return {0, static_cast<int>(row) * high, getWidth(), high};
    }
    [[nodiscard]] juce::Rectangle<int> step_area(std::size_t row, std::size_t step) const
    {
        const auto area = row_area(row).withTrimmedLeft(rows_width).reduced(0, 1);
        const int most = most_steps();
        const int left = area.getWidth() * static_cast<int>(step) / most;
        const int right = area.getWidth() * (static_cast<int>(step) + 1) / most;
        return {area.getX() + left, area.getY(), right - left, area.getHeight()};
    }
    [[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>>
    step_at(juce::Point<float> at) const
    {
        for (std::size_t r = 0; shown_ && r < shown_->rows.size(); ++r) {
            for (std::size_t n = 0; n < shown_->rows[r].steps.size(); ++n) {
                if (step_area(r, n).toFloat().contains(at)) {
                    return std::pair{r, n};
                }
            }
        }
        return std::nullopt;
    }
    // From 0 to 1 of the height.
    [[nodiscard]] double part_of(const G::Step& step) const
    {
        switch (draws_) {
        case Draws::velocity: return step.velocity / 127.0;
        case Draws::chance: return step.chance;
        case Draws::repeats: return static_cast<double>(step.repeats) / G::max_repeats;
        case Draws::gates:
        case Draws::ties:
        case Draws::length: break;
        }
        return step.length;
    }
    [[nodiscard]] float value_y(std::size_t row, const G::Step& step) const
    {
        const auto area = step_area(row, 0).toFloat().reduced(3.0F);
        return area.getBottom() - static_cast<float>(part_of(step)) * area.getHeight();
    }
    [[nodiscard]] juce::String told(const G::Step& step) const
    {
        switch (draws_) {
        case Draws::gates: return step.on ? "on" : "off";
        case Draws::ties: return step.tied ? "tied" : "not tied";
        case Draws::velocity: return juce::String(step.velocity);
        case Draws::repeats: return juce::String(step.repeats);
        case Draws::length:
        case Draws::chance: break;
        }
        return percent(part_of(step));
    }
    // Each step of the row from the last point of the stroke to this one, so that a fast one
    // leaves none out.
    void draw(juce::Point<float> at)
    {
        const juce::Point<float> from = std::exchange(last_, at).value_or(at);
        const auto across = juce::Range<float>::between(from.x, at.x);
        const auto area = step_area(row_, 0).toFloat().reduced(3.0F);
        change(name_of(draws_), [&](G& tool) {
            if (row_ >= tool.rows.size()) {
                return std::string();
            }
            for (std::size_t n = 0; n < tool.rows[row_].steps.size(); ++n) {
                const auto cell = step_area(row_, n).toFloat();
                if (cell.getRight() <= across.getStart() || cell.getX() > across.getEnd()) {
                    continue;
                }
                const float x = std::clamp(cell.getCentreX(), across.getStart(), across.getEnd());
                const float part = at.x == from.x ? 1.0F : (x - from.x) / (at.x - from.x);
                const float y = from.y + (at.y - from.y) * part;
                put(tool.rows[row_].steps[n],
                    std::clamp(static_cast<double>((area.getBottom() - y)
                                                   / std::max(1.0F, area.getHeight())),
                               0.0, 1.0));
            }
            return std::string();
        }, gesture_);
    }
    static const char* name_of(Draws draws)
    {
        switch (draws) {
        case Draws::gates: break;
        case Draws::ties: return "Tie Gates";
        case Draws::length: return "Change Gate Lengths";
        case Draws::velocity: return "Change Gate Velocities";
        case Draws::chance: return "Change Gate Chances";
        case Draws::repeats: return "Change Gate Repeats";
        }
        return "Draw Gates";
    }
    void put(G::Step& step, double part) const
    {
        const auto whole = [part](int most) {
            return std::clamp(juce::roundToInt(part * most), 1, most);
        };
        switch (draws_) {
        case Draws::gates: step.on = puts_; break;
        case Draws::ties: step.tied = puts_; break;
        case Draws::length: step.length = std::max(0.01, std::round(part * 100.0) / 100.0); break;
        case Draws::velocity: step.velocity = whole(127); break;
        case Draws::chance: step.chance = std::round(part * 100.0) / 100.0; break;
        case Draws::repeats: step.repeats = whole(G::max_repeats); break;
        }
    }
    void changed() override
    {
        const std::size_t before = boxes_.size();
        boxes_.resize(shown_->rows.size());
        for (std::size_t n = before; n < boxes_.size(); ++n) {
            const juce::String row = utf8(editor_.name) + " row " + juce::String(n + 1);
            boxes_[n].name = std::make_unique<NameField>(row + " name", [this, n](const std::string& text) {
                change("Rename Row", [n, &text](G& tool) {
                    tool.rows.at(n).name = text;
                    return std::string();
                });
            });
            addAndMakeVisible(*boxes_[n].name);
            boxes_[n].steps = make_box(row + " steps", "How many steps the row has");
            boxes_[n].note = make_box(row + " note", "The note that the row sends");
            for (int count = 1; count <= static_cast<int>(G::max_steps); ++count) {
                boxes_[n].steps->addItem(juce::String(count), count);
            }
            for (int pitch = 0; pitch < 128; ++pitch) {
                boxes_[n].note->addItem(utf8(pitch_name(pitch)), pitch + 1);
            }
            boxes_[n].steps->on_choice = [this, n] {
                const auto count = static_cast<std::size_t>(boxes_[n].steps->getSelectedId());
                change("Change Steps of Row", [n, count](G& tool) {
                    tool.rows.at(n).steps.resize(count);
                    return std::string();
                });
            };
            boxes_[n].note->on_choice = [this, n] {
                const int pitch = boxes_[n].note->getSelectedId() - 1;
                change("Change Note of Row", [n, pitch](G& tool) {
                    tool.rows.at(n).pitch = pitch;
                    return std::string();
                });
            };
        }
        for (std::size_t n = 0; n < boxes_.size(); ++n) {
            boxes_[n].steps->follow(static_cast<int>(shown_->rows[n].steps.size()));
            boxes_[n].note->follow(shown_->rows[n].pitch + 1);
            boxes_[n].name->show(shown_->rows[n].name, juce::String(n + 1));
        }
        if (before != boxes_.size()) {
            resized();
        }
    }
    std::unique_ptr<ChoiceBox> make_box(const juce::String& title, const char* tip)
    {
        auto box = std::make_unique<ChoiceBox>();
        box->setTitle(title);
        box->setTooltip(tip);
        keep_focus_away(*box);
        addAndMakeVisible(*box);
        return box;
    }

    std::array<std::optional<std::size_t>, G::max_rows> at_{}; // the step each row plays
    std::vector<Boxes> boxes_;
    Draws draws_ = Draws::gates;
    Gesture gesture_;
    std::optional<juce::Point<float>> last_;
    std::size_t row_ = 0;
    bool puts_ = true;
};

} // namespace

std::unique_ptr<CvStrip::Picture> make_cv_editor(const CvEditor& editor)
{
    const engine::Modulator* const module = editor.modulation.modulator(editor.module);
    if (module == nullptr) {
        return nullptr;
    }
    if (std::holds_alternative<engine::Segments>(module->kind)) {
        return std::make_unique<SegmentCurve>(editor);
    }
    if (std::holds_alternative<engine::Keyframes>(module->kind)) {
        return std::make_unique<KeyframeLanes>(editor);
    }
    if (std::holds_alternative<engine::GateSequencer>(module->kind)) {
        return std::make_unique<GateRows>(editor);
    }
    return nullptr;
}

} // namespace evenflow::app
