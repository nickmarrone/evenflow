// SPDX-License-Identifier: AGPL-3.0-or-later

#include "open_stack.hpp"

#include "keyboard_focus.hpp"
#include "meter_bar.hpp"
#include "modulated_control.hpp"
#include "parts.hpp"
#include "preset_menu.hpp"
#include "source_tags.hpp"
#include "track_text.hpp"
#include "typing.hpp"
#include "value_slider.hpp"

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/look.hpp>
#include <evenflow/app/meter_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/pitch_names.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace evenflow::app {

namespace {

constexpr int gap = 6;
constexpr int path_height = 34;
constexpr int title_height = 22;
constexpr int layer_height = 32;
constexpr int macros_width = 226;
constexpr float corner = 4.0F;

void set_up_button(juce::Component& parent, juce::Button& button, const juce::String& tooltip,
                   const juce::String& title = {})
{
    if (title.isNotEmpty()) {
        button.setTitle(title); // what a screen reader calls one whose text is a sign
    }
    button.setTooltip(tooltip);
    keep_focus_away(button);
    parent.addAndMakeVisible(button);
}

void set_up_slider(juce::Component& parent, ValueSlider& slider, const juce::String& title,
                   const juce::String& tooltip, int number_width)
{
    slider.setTitle(title);
    slider.setTooltip(tooltip);
    slider.setSliderStyle(juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle(number_width > 0 ? juce::Slider::TextBoxRight : juce::Slider::NoTextBox,
                           false, number_width, number_width > 0 ? 24 : 0);
    slider.setScrollWheelEnabled(false); // it scrolls the list
    slider.set_tells_now(true);
    keep_focus_away(slider);
    parent.addAndMakeVisible(slider);
}

// The tag beside a control and the button over it; the control itself shows its value now.
void set_up_modulation(juce::Component& parent, ModulatedControl& control, const juce::String& title,
                       std::function<void()> on_map)
{
    parent.addChildComponent(control.tag);
    parent.addChildComponent(control.map);
    control.map.setTitle(title);
    control.map.setTooltip("Modulates this with the Source picked");
    control.map.onClick = std::move(on_map);
    keep_focus_away(control.map);
}

engine::Colour colour_of(const ChainModel::LayerView& layer)
{
    return layer.colour.value_or(look::meter);
}

int text_width(const juce::String& text, const juce::Font& font)
{
    return juce::roundToInt(std::ceil(parts::width_of(text, font)));
}

void paint_title(juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area)
{
    g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    g.setColour(parts::to_juce(look::ink));
    g.drawText(text, area, juce::Justification::centredLeft, true);
}

void paint_label(juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area)
{
    g.setFont(parts::font());
    g.setColour(parts::to_juce(look::muted));
    g.drawText(text, area, juce::Justification::centredLeft, true);
}

void set_up_viewport(juce::Component& parent, juce::Viewport& viewport, juce::Component& list)
{
    viewport.setViewedComponent(&list, false);
    viewport.setScrollBarsShown(true, false);
    viewport.setScrollBarThickness(8);
    keep_focus_away(viewport);
    parent.addAndMakeVisible(viewport);
}

} // namespace

// ---- The path ------------------------------------------------------------------------

class OpenStack::PathBar final : public juce::Component, public PaintsParts {
public:
    explicit PathBar(const Desk& desk) : desk_(desk)
    {
        setTitle("Path");
        set_up_button(*this, out_, "Shows the chain that holds this Stack");
        out_.onClick = [this] { go_to(outer_); };
        set_up_slider(*this, selector_, "Layer Selector",
                      "Plays the Layers whose selector zone this is in; double-click for 0", 36);
        selector_.setRange(0.0, engine::StackDevice::max_selector, 1.0);
        selector_.onValueChange = [this] {
            desk_.done(desk_.chain.set_layer_selector(target_, stack_, selector_.getValue(),
                                                      selector_.gesture()));
        };
        set_up_modulation(*this, modulated_, "Map Layer Selector",
                          [this] { desk_.done(desk_.modulation.click_layer_selector(stack_)); });
        set_up_button(*this, presets_,
                      "Loads a preset, and saves the settings as one or as the default");
        presets_.onClick = [this] {
            show_presets(presets_, *this, desk_.presets, desk_.presets.of(stack_), desk_.done);
        };
        set_up_button(*this, spread_,
                      "Spread selector zones: gives each Layer an equal part of the range, in order");
        spread_.onClick = [this] { desk_.done(desk_.chain.spread_selector_zones(target_, stack_)); };
        set_up_button(*this, add_layer_, "Adds an empty Layer to this Stack, beside the others");
        add_layer_.onClick = [this] { desk_.done(desk_.chain.add_layer(target_, stack_)); };
        set_up_button(*this, add_macro_, "Adds a Macro to this Stack, after its others");
        add_macro_.onClick = [this] { desk_.done(desk_.modulation.add_macro(stack_)); };
    }

    void show(const ChainModel::View& view)
    {
        target_ = view.target;
        stack_ = view.stack->id;
        outer_ = view.path.size() < 2 ? engine::LayerId{} : view.path[view.path.size() - 2].layer;
        bool changed = steps_.size() != view.path.size();
        if (changed) {
            steps_.clear();
            for (std::size_t n = 0; n < view.path.size(); ++n) {
                auto step = std::make_unique<Step>(n + 1 == view.path.size());
                step->onClick = [this, n] { go_to(steps_[n]->layer); };
                addAndMakeVisible(*step);
                steps_.push_back(std::move(step));
            }
        }
        for (std::size_t n = 0; n < steps_.size(); ++n) {
            changed = steps_[n]->show(view.path[n]) || changed;
        }
        selector_.follow(view.stack->selector_modulation.shown(view.stack->selector));
        if (modulated_.show(selector_, view.stack->selector_modulation,
                            [this](double value) { return selector_.getTextFromValue(value); },
                            desk_.modulation.mapping())
            || changed) {
            resized();
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        g.setColour(parts::to_juce(look::panel));
        g.fillRoundedRectangle(getLocalBounds().toFloat(), corner);
        paint_label(g, "Layer Selector", selector_label_);
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        juce::String text;
        juce::Rectangle<int> bounds;
        for (const auto& step : steps_) {
            text += (text.isEmpty() ? "" : " > ") + step->text();
            bounds = bounds.getUnion(step->getBounds());
        }
        return {{.role = "text", .name = "Caption", .value = text, .bounds = bounds}};
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(gap, 5);
        out_.setBounds(area.removeFromLeft(44));
        area.removeFromLeft(gap);
        const auto put = [&](juce::Component& button, int width) {
            button.setBounds(area.removeFromRight(width));
            area.removeFromRight(gap);
        };
        put(add_macro_, 64);
        put(add_layer_, 60);
        put(spread_, 94);
        put(presets_, 64);

        // The steps have what they want, or a share of what is left beside the selector.
        constexpr int selector_least = 260;
        int wanted = 0;
        for (const auto& step : steps_) {
            wanted += step->wanted_width();
        }
        const int room = std::max(0, area.getWidth() - selector_least);
        for (const auto& step : steps_) {
            step->setBounds(area.removeFromLeft(
                wanted <= room ? step->wanted_width() : step->wanted_width() * room / wanted));
        }
        area.removeFromLeft(3 * gap);
        selector_label_ = area.removeFromLeft(text_width("Layer Selector", parts::font()) + gap);
        modulated_.place(selector_, area.withWidth(std::min(area.getWidth(), 300)));
    }

private:
    // One step of the way in: the track, or a Stack with the Layer of it that leads on.
    class Step final : public juce::Button {
    public:
        explicit Step(bool last) : juce::Button({}), last_(last)
        {
            setTooltip(last ? "The chain that is shown" : "Goes back out to this chain");
            keep_focus_away(*this);
        }
        engine::LayerId layer{};

        bool show(const ChainModel::PathStep& step)
        {
            layer = step.layer;
            const juce::String stack = utf8(step.stack);
            const juce::String name = utf8(step.stack.empty() ? step.name : step.layer_name);
            if (stack == stack_ && name == name_) {
                return false;
            }
            stack_ = stack;
            name_ = name;
            setTitle(utf8(step.name));
            repaint();
            return true;
        }
        [[nodiscard]] juce::String text() const
        {
            return stack_.isEmpty() ? name_ : stack_ + " > " + name_;
        }
        [[nodiscard]] int wanted_width() const
        {
            return gap + text_width(name_, name_font())
                   + (stack_.isEmpty() ? 0 : text_width(stack_, parts::font()) + 2 * arrow_width);
        }

    private:
        static constexpr int arrow_width = 18;

        [[nodiscard]] juce::Font name_font() const
        {
            return parts::font(look::usual_text,
                               last_ ? parts::Weight::semi_bold : parts::Weight::regular);
        }
        static void paint_arrow(juce::Graphics& g, juce::Rectangle<int> area)
        {
            const auto centre = area.toFloat().getCentre();
            juce::Path arrow;
            arrow.startNewSubPath(centre.translated(-2.5F, -5.0F));
            arrow.lineTo(centre.translated(2.5F, 0.0F));
            arrow.lineTo(centre.translated(-2.5F, 5.0F));
            g.setColour(parts::to_juce(look::muted));
            g.strokePath(arrow, juce::PathStrokeType(1.6F));
        }

        void paintButton(juce::Graphics& g, bool over, bool) override
        {
            auto area = getLocalBounds();
            g.setColour(parts::to_juce(over && !last_ ? look::live : look::ink));
            if (stack_.isNotEmpty()) {
                paint_arrow(g, area.removeFromLeft(arrow_width));
                g.setColour(parts::to_juce(over && !last_ ? look::live : look::ink));
                g.setFont(parts::font());
                const int names = area.getWidth() - arrow_width - gap;
                const int stack = text_width(stack_, parts::font());
                const int name = text_width(name_, name_font());
                g.drawText(stack_,
                           area.removeFromLeft(stack + name <= names
                                                   ? stack
                                                   : names * stack / std::max(1, stack + name)),
                           juce::Justification::centredLeft, true);
                paint_arrow(g, area.removeFromLeft(arrow_width));
                g.setColour(parts::to_juce(over && !last_ ? look::live : look::ink));
            }
            g.setFont(name_font());
            g.drawText(name_, area, juce::Justification::centredLeft, true);
        }

        juce::String stack_;
        juce::String name_;
        bool last_;
    };

    void go_to(engine::LayerId layer)
    {
        desk_.chain.show_layer(layer);
        desk_.done({});
    }

    const Desk& desk_;
    ChainModel::Target target_;
    engine::DeviceId stack_{};
    engine::LayerId outer_{};
    juce::TextButton out_{"Out"};
    std::vector<std::unique_ptr<Step>> steps_;
    juce::Rectangle<int> selector_label_;
    ValueSlider selector_{ChainModel::selector_control()};
    ModulatedControl modulated_;
    juce::TextButton presets_{"Presets"};
    juce::TextButton spread_{"Spread zones"};
    juce::TextButton add_layer_{"+ Layer"};
    juce::TextButton add_macro_{"+ Macro"};
};

// ---- The Layers ------------------------------------------------------------------------

// One Layer (STK-5, STK-10, STK-11): its name and colour, its strip and its meter. A click
// shows its chain.
class OpenStack::LayerRow final : public juce::Component, public PaintsParts {
public:
    // Where the parts stand in a row, for the headings over them too.
    struct Columns {
        juce::Rectangle<int> name, volume, pan, mute, solo, level, menu;
    };
    static Columns columns(juce::Rectangle<int> row)
    {
        Columns all;
        auto area = row.withTrimmedLeft(12).withTrimmedRight(4).reduced(0, 4);
        const auto from_right = [&](int width) {
            const auto taken = area.removeFromRight(width);
            area.removeFromRight(gap);
            return taken;
        };
        const int spare = std::max(0, area.getWidth() - 540);
        all.menu = from_right(28);
        all.level = from_right(84 + spare / 3);
        all.solo = from_right(26);
        all.mute = from_right(26);
        all.pan = from_right(74);
        all.volume = from_right(150 + spare / 3);
        all.name = area;
        return all;
    }

    LayerRow(const Desk& desk, const ChainModel::Target& target, engine::LayerId of)
        : layer(of), desk_(desk), target_(target)
    {
        setWantsKeyboardFocus(true);
        setMouseClickGrabsKeyboardFocus(false);
        name_.setTitle("Layer name");
        name_.setTooltip("Click to show the Layer's chain, double-click to name it");
        name_.setEditable(false, true, false);
        name_.setBorderSize({});
        name_.addMouseListener(this, false); // a click on it is one on the row
        name_.onTextChange = [this] {
            const std::string message =
                desk_.chain.rename_layer(target_, layer, name_.getText().trim().toStdString());
            name_.setText(utf8(shown_.name), juce::dontSendNotification); // until it is
            desk_.done(message);
        };
        addAndMakeVisible(name_);

        set_up_slider(*this, volume_, "Layer volume",
                      "The Layer's volume (double-click for 0 dB)", 52);
        volume_.onValueChange = [this] {
            say(desk_.chain.set_layer_volume(target_, layer,
                                             MixerModel::volume_from_control(volume_.getValue()),
                                             volume_.gesture()));
        };
        set_up_slider(*this, pan_, "Layer pan",
                      "Where the Layer sits between left and right (double-click to centre)", 0);
        pan_.onValueChange = [this] {
            say(desk_.chain.set_layer_pan(target_, layer,
                                          MixerModel::pan_from_control(pan_.getValue()),
                                          pan_.gesture()));
        };
        set_up_button(*this, mute_, "Silences this Layer", "Mute");
        mute_.onClick = [this] {
            desk_.done(desk_.chain.set_layer_mute(
                target_, layer, shown_.mute_modulation.shown(shown_.mute ? 1.0 : 0.0) < 0.5));
        };
        set_up_button(*this, solo_,
                      "Hears this Layer, and the other soloed ones, alone in its Stack", "Solo");
        solo_.onClick = [this] {
            desk_.done(desk_.chain.set_layer_solo(target_, layer, !shown_.solo));
        };
        level_.setTitle("Layer level");
        level_.on_clear_clip = [this] {
            levels_.reset_clip();
            level_.show(levels_.view());
        };
        addAndMakeVisible(level_);
        set_up_button(*this, menu_, "Duplicates, copies, moves, colours or removes this Layer",
                      "Layer menu");
        menu_.onClick = [this] { show_menu(); };

        // Over the controls while a Source is picked to map (MOD-10).
        const auto map = [this](engine::LayerSetting setting) {
            return [this, setting] {
                desk_.done(desk_.modulation.click_layer_setting(layer, setting));
            };
        };
        set_up_modulation(*this, volume_modulation_, "Map Layer volume",
                          map(engine::LayerSetting::volume));
        set_up_modulation(*this, pan_modulation_, "Map Layer pan", map(engine::LayerSetting::pan));
        set_up_modulation(*this, mute_modulation_, "Map mute", map(engine::LayerSetting::mute));
        mute_modulation_.map.set_small(true);
        last_reading_ = juce::Time::getMillisecondCounterHiRes();
    }

    const engine::LayerId layer;

    void show(const ChainModel::LayerView& view, std::size_t position, std::size_t count)
    {
        position_ = position;
        count_ = count;
        const bool looks_new = shown_.colour != view.colour || shown_.shown != view.shown;
        shown_ = view;
        if (!name_.isBeingEdited()) {
            name_.setText(utf8(view.name), juce::dontSendNotification);
        }
        name_.setFont(parts::font(look::usual_text,
                                  view.shown ? parts::Weight::semi_bold : parts::Weight::regular));
        const ControlModulation volume = view.volume_modulation.in_units(
            [](double db) { return MixerModel::control_from_volume(db); });
        const ControlModulation pan = view.pan_modulation.in_units(
            [](double at) { return MixerModel::control_from_pan(at); });
        volume_.follow(volume.shown(MixerModel::control_from_volume(view.volume_db)));
        pan_.follow(pan.shown(MixerModel::control_from_pan(view.pan)));

        const bool mapping = desk_.modulation.mapping();
        bool moved = volume_modulation_.show(
            volume_, volume, [this](double db) { return volume_.getTextFromValue(db); }, mapping);
        moved = pan_modulation_.show(
                    pan_, pan, [this](double at) { return pan_.getTextFromValue(at); }, mapping)
                || moved;
        // Mute shows whether it is on now, and by its colour that something moves it.
        const ControlModulation& muted = view.mute_modulation;
        mute_.setToggleState(muted.now ? *muted.now >= 0.5 : view.mute, juce::dontSendNotification);
        mute_.setColour(juce::TextButton::buttonColourId,
                        parts::to_juce(muted.any() ? look::mix(look::field, look::meter, 0.4)
                                                   : look::field));
        solo_.setToggleState(view.solo, juce::dontSendNotification);
        mute_modulation_.map.offer(mapping);
        mute_.set_destination(muted.destination);
        moved = mute_modulation_.tag.show(muted) || moved;
        if (moved) {
            resized();
        }

        const double now = juce::Time::getMillisecondCounterHiRes();
        levels_.update(desk_.chain.layer_level(layer), (now - last_reading_) / 1000.0);
        last_reading_ = now;
        level_.show(levels_.view());
        if (looks_new) {
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(1.0F);
        g.setColour(parts::to_juce(look::ground));
        g.fillRoundedRectangle(area, 3.0F);
        g.setColour(parts::to_juce(colour_of(shown_)));
        g.fillRect(stripe());
        if (shown_.shown) {
            parts::paint_shape(g, area, look::selection);
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> told;
        if (shown_.shown) {
            told.push_back({.role = "marker", .name = "Selected", .value = {},
                            .bounds = getLocalBounds()});
        }
        if (shown_.colour) {
            told.push_back({.role = "marker", .name = "Colour", .value = {}, .bounds = stripe(),
                            .colour = parts::to_juce(*shown_.colour)});
        }
        if (shown_.mute_modulation.any()) {
            const auto& now = shown_.mute_modulation.now;
            told.push_back({.role = "marker", .name = "Layer mute now",
                            .value = !now ? "~" : *now >= 0.5 ? "muted" : "heard",
                            .bounds = mute_.getBounds()});
        }
        return told;
    }

    void resized() override
    {
        Columns at = columns(getLocalBounds());
        name_.setBounds(at.name);
        volume_modulation_.place(volume_, at.volume);
        pan_modulation_.place(pan_, at.pan);
        mute_.setBounds(at.mute);
        solo_.setBounds(at.solo);
        mute_modulation_.map.setBounds(at.mute.getUnion(at.solo));
        if (mute_modulation_.tag.isVisible()) { // of the mute, after both
            mute_modulation_.tag.setBounds(
                at.level.removeFromLeft(mute_modulation_.tag.wanted_width()));
        }
        level_.setBounds(at.level.reduced(0, 4));
        menu_.setBounds(at.menu);
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu()) {
            show_menu();
        } else {
            go_to();
        }
    }
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key != juce::KeyPress::returnKey) {
            return false;
        }
        go_to();
        return true;
    }

private:
    void go_to()
    {
        if (!shown_.shown) {
            desk_.chain.show_layer(layer);
            desk_.done({});
        }
    }
    [[nodiscard]] juce::Rectangle<int> stripe() const
    {
        return getLocalBounds().reduced(2).removeFromLeft(4);
    }

    void say(const std::string& message)
    {
        if (message != said_) {
            said_ = message;
            desk_.done(message);
        }
    }

    void show_menu()
    {
        const juce::Component::SafePointer<LayerRow> self(this);
        const auto act = [self](auto edit) {
            return [self, edit] {
                if (self != nullptr) {
                    self->desk_.done(edit(*self));
                }
            };
        };
        const auto colour = [&act](std::optional<engine::Colour> to) {
            return act([to](LayerRow& row) {
                return row.desk_.chain.set_layer_colour(row.target_, row.layer, to);
            });
        };
        const auto move = [&act](std::size_t to) {
            return act([to](LayerRow& row) {
                return row.desk_.chain.move_layer(row.target_, row.layer, to);
            });
        };
        juce::PopupMenu menu;
        menu.addItem("Duplicate", act([](LayerRow& row) {
                         return row.desk_.chain.duplicate_layer(row.target_, row.layer);
                     }));
        menu.addItem("Copy", act([](LayerRow& row) { return row.desk_.copy_layer(row.layer); }));
        menu.addItem("Move earlier", position_ > 0, false, move(position_ - 1));
        menu.addItem("Move later", position_ + 1 < count_, false, move(position_ + 1));
        juce::PopupMenu colours;
        colours.addItem("Default", true, !shown_.colour.has_value(), colour(std::nullopt));
        for (const NamedColour& named : colour_choices()) {
            juce::PopupMenu::Item item(juce::String(named.name));
            item.setColour(parts::to_juce(named.colour))
                .setTicked(shown_.colour == named.colour)
                .setAction(colour(named.colour));
            colours.addItem(item);
        }
        menu.addSubMenu("Colour", colours);
        menu.addSeparator();
        menu.addItem("Remove", act([](LayerRow& row) {
                         return row.desk_.chain.remove_layer(row.target_, row.layer);
                     }));
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&menu_));
    }

    const Desk& desk_;
    ChainModel::Target target_;
    ChainModel::LayerView shown_;
    std::size_t position_ = 0;
    std::size_t count_ = 0;
    TypingLabel name_;
    ValueSlider volume_{MixerModel::volume_control()};
    ValueSlider pan_{MixerModel::pan_control()};
    WithControlMenu<juce::TextButton> mute_{"M"};
    juce::TextButton solo_{"S"};
    MeterBar level_;
    MeterModel levels_;
    double last_reading_ = 0.0;
    juce::TextButton menu_{"..."};
    ModulatedControl volume_modulation_;
    ModulatedControl pan_modulation_;
    ModulatedControl mute_modulation_;
    std::string said_;
};

class OpenStack::LayerList final : public juce::Component {
public:
    explicit LayerList(const Desk& desk) : desk_(desk)
    {
        setTitle("Layers");
        set_up_viewport(*this, viewport_, list_);
    }

    [[nodiscard]] int wanted_height() const
    {
        return title_height + static_cast<int>(rows_.size()) * layer_height;
    }

    // True when it has other rows now.
    bool show(const ChainModel::View& view)
    {
        const auto& layers = view.stack->layers;
        const bool changed =
            view.stack->id != stack_
            || !std::ranges::equal(rows_, layers, {}, [](const auto& row) { return row->layer; },
                                   &ChainModel::LayerView::id);
        if (changed) {
            stack_ = view.stack->id;
            rows_.clear();
            for (std::size_t n = 0; n < layers.size(); ++n) {
                LayerRow& row = *rows_.emplace_back(
                    std::make_unique<LayerRow>(desk_, view.target, layers[n].id));
                row.setTitle("Layer " + juce::String(n + 1));
                list_.addAndMakeVisible(row);
            }
            resized();
        }
        for (std::size_t n = 0; n < layers.size(); ++n) {
            rows_[n]->show(layers[n], n, layers.size());
            if (layers[n].shown && (changed || layers[n].id != selected_)) {
                selected_ = layers[n].id;
                reveal_selected();
            }
        }
        return changed;
    }

    void paint(juce::Graphics& g) override
    {
        auto head = getLocalBounds().removeFromTop(title_height);
        paint_title(g, "Layers", head.withTrimmedLeft(8).withWidth(80));
        const auto at = LayerRow::columns(head.withWidth(list_.getWidth()));
        paint_label(g, "Volume", head.withX(at.volume.getX()).withWidth(at.volume.getWidth()));
        paint_label(g, "Pan", head.withX(at.pan.getX()).withWidth(at.pan.getWidth()));
    }

    void resized() override
    {
        viewport_.setBounds(getLocalBounds().withTrimmedTop(title_height));
        const int height = static_cast<int>(rows_.size()) * layer_height;
        const bool scrolls = height > viewport_.getHeight();
        list_.setSize(viewport_.getWidth() - (scrolls ? viewport_.getScrollBarThickness() + 2 : 0),
                      height);
        auto area = list_.getLocalBounds();
        for (const auto& row : rows_) {
            row->setBounds(area.removeFromTop(layer_height).reduced(0, 1));
        }
        reveal_selected();
        repaint();
    }

private:
    void reveal_selected()
    {
        const auto at =
            std::ranges::find(rows_, selected_, [](const auto& row) { return row->layer; });
        if (at == rows_.end()) {
            return;
        }
        const int top = static_cast<int>(at - rows_.begin()) * layer_height;
        const int seen = viewport_.getViewPositionY();
        if (top < seen) {
            viewport_.setViewPosition(0, top);
        } else if (top + layer_height > seen + viewport_.getHeight()) {
            viewport_.setViewPosition(0, top + layer_height - viewport_.getHeight());
        }
    }

    const Desk& desk_;
    juce::Component list_;
    juce::Viewport viewport_;
    std::vector<std::unique_ptr<LayerRow>> rows_;
    engine::DeviceId stack_{};
    engine::LayerId selected_{};
};

// ---- Their zones -----------------------------------------------------------------------

// The zones of all the Layers over one keyboard, or over a ruler of velocities or of the
// Layer Selector (STK-20 to STK-22, UI-33). Those of the Layer shown have handles: its ends
// are dragged along the lower half, its fades along the upper. They can be typed as well.
class OpenStack::Zones final : public juce::Component, public PaintsParts {
public:
    static constexpr int least_height = 88;

    explicit Zones(const Desk& desk) : desk_(desk)
    {
        setTitle("Zones");
        const std::array<const char*, 3> kinds{
            "Shows which keys each Layer plays", "Shows which velocities each Layer plays",
            "Shows the part of the Layer Selector's range that each Layer plays in"};
        for (std::size_t n = 0; n < kind_buttons_.size(); ++n) {
            juce::TextButton& button = kind_buttons_[n];
            set_up_button(*this, button, kinds[n]);
            button.setConnectedEdges((n > 0 ? juce::Button::ConnectedOnLeft : 0)
                                     | (n + 1 < kind_buttons_.size() ? juce::Button::ConnectedOnRight
                                                                     : 0));
            button.onClick = [this, n] {
                wanted_ = static_cast<ZoneKind>(n);
                show_kind(wanted_);
            };
        }
        const std::array<const char*, 4> tooltips{
            "The lowest that the Layer plays (double-click for all)",
            "The highest that the Layer plays (double-click for all)",
            "How far above the lowest notes reach their own velocity, and sound its own level",
            "How far below the highest notes start to lose their velocity, and sound its level"};
        for (std::size_t n = 0; n < fields_.size(); ++n) {
            ValueSlider& field = fields_[n];
            field.setSliderStyle(juce::Slider::LinearBar);
            field.setScrollWheelEnabled(false);
            field.setTitle(names[n]);
            field.setTooltip(tooltips[n]);
            keep_focus_away(field);
            field.onDragStart = [this] { pressed_zone_ = zone(); };
            field.onValueChange = [this, n] {
                const Gesture gesture = fields_[n].gesture();
                set(gesture == Gesture{} ? zone() : pressed_zone_, zone_parts[n],
                    fields_[n].getValue(), gesture);
            };
            addAndMakeVisible(field);
        }
        show_kind(ZoneKind::keys);
    }

    void show(const ChainModel::View& view)
    {
        target_ = view.target;
        const auto& stack = *view.stack;
        const auto at = std::ranges::find(stack.layers, true, &ChainModel::LayerView::shown);
        if (at == stack.layers.end()) {
            return;
        }
        const auto selected = static_cast<std::size_t>(at - stack.layers.begin());
        const double selector = stack.selector_modulation.now.value_or(stack.selector);
        const bool same = selected == selected_ && selector == selector_
                          && std::ranges::equal(layers_, stack.layers, [](const auto& a, const auto& b) {
                                 return a.id == b.id && a.name == b.name && a.colour == b.colour
                                        && a.zones == b.zones && a.selector_zone == b.selector_zone;
                             });
        if (!same) {
            layers_ = stack.layers;
            selected_ = selected;
            selector_ = selector;
            repaint();
        }
        // The Layers of an Effect Stack take no notes: they have the selector's zone alone.
        kind_buttons_[0].setEnabled(stack.has_note_zones);
        kind_buttons_[1].setEnabled(stack.has_note_zones);
        const ZoneKind kind = stack.has_note_zones ? wanted_ : ZoneKind::selector;
        if (kind != kind_) {
            show_kind(kind);
        }
        follow();
    }

    void resized() override
    {
        auto head = getLocalBounds().removeFromTop(26);
        title_area_ = head.removeFromLeft(46).withTrimmedLeft(8).withWidth(46);
        head.removeFromLeft(12);
        for (juce::TextButton& button : kind_buttons_) {
            button.setBounds(head.removeFromLeft(
                text_width(button.getButtonText(), parts::font()) + 18));
        }
        const int spare = [&] {
            int wanted = 0;
            for (const char* const name : names) {
                wanted += label_width(name) + field_width;
            }
            return std::max(0, head.getWidth() - wanted);
        }();
        for (std::size_t n = 0; n < fields_.size(); ++n) {
            head.removeFromLeft(std::min(14, spare / 4));
            label_areas_[n] = head.removeFromLeft(label_width(names[n]));
            fields_[n].setBounds(head.removeFromLeft(field_width));
        }
        auto area = getLocalBounds().withTrimmedTop(30).reduced(8, 0);
        // What the ruler's marks are called, where there is room for it.
        numbers_ = area.getHeight() >= 84 ? area.removeFromBottom(16) : juce::Rectangle<int>();
        ruler_ = area.removeFromBottom(std::clamp(area.getHeight() / 3, 18, 30));
        area.removeFromBottom(4);
        lanes_ = area;
    }

    void paint(juce::Graphics& g) override
    {
        paint_title(g, "Zones", title_area_);
        for (std::size_t n = 0; n < fields_.size(); ++n) {
            paint_label(g, names[n], label_areas_[n]);
        }
        for (std::size_t n = 0; n < layers_.size(); ++n) {
            paint_zone(g, n);
        }
        paint_ruler(g);
        if (kind_ == ZoneKind::selector) { // where it is now, through all of them
            g.setColour(parts::to_juce(look::live));
            g.fillRect(juce::Rectangle<float>(
                x_of_value(selector_), static_cast<float>(lanes_.getY()), std::max(2.0F, step()),
                static_cast<float>(ruler_.getBottom() - lanes_.getY())));
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> told;
        if (layers_.empty()) {
            return told;
        }
        for (std::size_t n = 0; n < zone_parts.size(); ++n) {
            told.push_back({.role = "marker",
                            .name = juce::String(names[n]) + " handle",
                            .value = fields_[n].model().display(
                                ChainModel::zone_value(zone(), zone_parts[n])),
                            .bounds = handle_bounds(zone_parts[n]),
                            .colour = parts::to_juce(look::ink),
                            .on = dragged_ == zone_parts[n]});
        }
        for (std::size_t n = 0; n < layers_.size(); ++n) {
            const engine::NoteZone& its = ChainModel::zone_of(layers_[n], kind_);
            const auto shown = [&](std::size_t part) {
                return juce::String(
                    fields_[part].model().display(ChainModel::zone_value(its, zone_parts[part])));
            };
            told.push_back({.role = "block",
                            .name = utf8(layers_[n].name),
                            .value = shown(0) + " to " + shown(1),
                            .bounds = lane(n).withLeft(juce::roundToInt(x_of(its, ZonePart::low)))
                                          .withRight(juce::roundToInt(x_of(its, ZonePart::high))),
                            .colour = parts::to_juce(colour_of(layers_[n])),
                            .on = n == selected_});
        }
        return told;
    }

    void mouseMove(const juce::MouseEvent& event) override
    {
        setMouseCursor(handle_at(event.getPosition()) ? juce::MouseCursor::LeftRightResizeCursor
                                                      : juce::MouseCursor::NormalCursor);
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        dragged_ = handle_at(event.getPosition());
        if (dragged_) {
            gesture_ = Gesture::start();
            pressed_zone_ = zone();
            pressed_x_ = x_of(zone(), *dragged_);
            repaint();
            return;
        }
        // One of another Layer: that is shown.
        for (std::size_t n = 0; n < layers_.size(); ++n) {
            const engine::NoteZone& its = ChainModel::zone_of(layers_[n], kind_);
            const auto x = static_cast<float>(event.x);
            if (n != selected_ && lane(n).contains(event.getPosition())
                && x >= x_of(its, ZonePart::low) && x <= x_of(its, ZonePart::high)) {
                desk_.chain.show_layer(layers_[n].id);
                desk_.done({});
                return;
            }
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!dragged_) {
            return;
        }
        const float x = pressed_x_ + static_cast<float>(event.getDistanceFromDragStartX());
        // The line between two values that is nearest: a value lies above the one it begins
        // at, and below the one it ends at.
        const double line =
            lowest() + std::round(static_cast<double>((x - static_cast<float>(lanes_.getX())) / step()));
        double value = 0.0;
        switch (*dragged_) {
        case ZonePart::low: value = line; break;
        case ZonePart::high: value = line - 1.0; break;
        case ZonePart::fade_low: value = line - pressed_zone_.low; break;
        case ZonePart::fade_high: value = pressed_zone_.high + 1.0 - line; break;
        }
        set(pressed_zone_, *dragged_, value, gesture_);
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        dragged_.reset();
        repaint();
    }

private:
    static constexpr std::array<ZonePart, 4> zone_parts{ZonePart::low, ZonePart::high,
                                                        ZonePart::fade_low, ZonePart::fade_high};
    static constexpr std::array<const char*, 4> names{"Lowest", "Highest", "Fade in", "Fade out"};
    static constexpr int field_width = 36;
    static constexpr int handle_width = 10; // to take hold of

    static int label_width(const juce::String& name)
    {
        return text_width(name, parts::font()) + 5;
    }

    [[nodiscard]] const engine::NoteZone& zone() const
    {
        static const ChainModel::LayerView none;
        return ChainModel::zone_of(selected_ < layers_.size() ? layers_[selected_] : none, kind_);
    }

    void show_kind(ZoneKind kind)
    {
        kind_ = kind;
        for (std::size_t n = 0; n < kind_buttons_.size(); ++n) {
            kind_buttons_[n].setToggleState(n == static_cast<std::size_t>(kind),
                                            juce::dontSendNotification);
        }
        for (std::size_t n = 0; n < fields_.size(); ++n) {
            const ControlSpec control = ChainModel::zone_control(kind, zone_parts[n]);
            fields_[n].set_spec(control);
            fields_[n].setRange(control.min, control.max, 1.0);
        }
        follow();
        repaint();
    }

    void follow()
    {
        for (std::size_t n = 0; n < fields_.size(); ++n) {
            fields_[n].follow(ChainModel::zone_value(zone(), zone_parts[n]));
        }
    }

    // Moves a part of `from`, the zone when the drag began, so that fades cut on the way
    // come back.
    void set(const engine::NoteZone& from, ZonePart part, double value, Gesture gesture)
    {
        if (selected_ < layers_.size()) {
            desk_.done(desk_.chain.set_layer_zone(
                target_, layers_[selected_].id, kind_,
                ChainModel::with_zone_part(from, kind_, part, value), gesture));
        }
    }

    // ---- Where things are ----

    // A lane for each Layer, from the top; that of the Layer shown is always high enough for
    // its handles.
    [[nodiscard]] juce::Rectangle<int> lane(std::size_t n) const
    {
        const auto count = static_cast<int>(layers_.size());
        const int each = std::min(22, lanes_.getHeight() / std::max(1, count));
        const int tall = std::min(std::max(each, 20), lanes_.getHeight());
        const int other =
            count < 2 ? 0 : std::min(each, (lanes_.getHeight() - tall) / (count - 1));
        const auto place = static_cast<int>(n);
        const auto shown = static_cast<int>(selected_);
        const int top = place * other + (place > shown ? tall - other : 0);
        return lanes_.withTop(lanes_.getY() + top).withHeight(place == shown ? tall : other)
            .reduced(0, other >= 8 || place == shown ? 1 : 0);
    }
    [[nodiscard]] double lowest() const
    {
        return kind_ == ZoneKind::velocities ? engine::NoteZones::lowest_velocity : 0.0;
    }
    [[nodiscard]] float step() const // how wide one value is
    {
        return static_cast<float>(lanes_.getWidth())
               / static_cast<float>(engine::MidiNote::max_pitch + 1 - lowest());
    }
    [[nodiscard]] float x_of_value(double value) const // where it begins
    {
        return static_cast<float>(lanes_.getX()) + static_cast<float>(value - lowest()) * step();
    }
    [[nodiscard]] float x_of(const engine::NoteZone& of, ZonePart part) const
    {
        switch (part) {
        case ZonePart::low: return x_of_value(of.low);
        case ZonePart::high: return x_of_value(of.high + 1);
        case ZonePart::fade_low: return x_of_value(of.low + of.fade_low);
        case ZonePart::fade_high: return x_of_value(of.high + 1 - of.fade_high);
        }
        return 0.0F;
    }

    [[nodiscard]] juce::Rectangle<int> handle_bounds(ZonePart part) const
    {
        auto half = lane(selected_);
        half = part == ZonePart::low || part == ZonePart::high
                   ? half.removeFromBottom(half.getHeight() / 2)
                   : half.removeFromTop(half.getHeight() / 2);
        return half.withWidth(handle_width)
            .withX(juce::roundToInt(x_of(zone(), part)) - handle_width / 2);
    }

    [[nodiscard]] std::optional<ZonePart> handle_at(juce::Point<int> at) const
    {
        const auto area = lane(selected_);
        if (layers_.empty() || !area.expanded(handle_width / 2, 0).contains(at)) {
            return std::nullopt;
        }
        const bool upper = at.y < area.getCentreY();
        const ZonePart left = upper ? ZonePart::fade_low : ZonePart::low;
        const ZonePart right = upper ? ZonePart::fade_high : ZonePart::high;
        const float to_left = std::abs(static_cast<float>(at.x) - x_of(zone(), left));
        const float to_right = std::abs(static_cast<float>(at.x) - x_of(zone(), right));
        if (std::min(to_left, to_right) > static_cast<float>(handle_width)) {
            return std::nullopt;
        }
        return to_left <= to_right ? left : right;
    }

    // ---- What is drawn ----

    // As high as the part of the velocity that the zone passes on.
    void paint_zone(juce::Graphics& g, std::size_t n) const
    {
        const ChainModel::LayerView& layer = layers_[n];
        const engine::NoteZone& its = ChainModel::zone_of(layer, kind_);
        const auto area = lane(n).toFloat();
        const float from = x_of(its, ZonePart::low);
        const float to = x_of(its, ZonePart::high);
        const float rise = x_of(its, ZonePart::fade_low);
        const float fall = x_of(its, ZonePart::fade_high);
        juce::Path shape;
        shape.startNewSubPath(from, area.getBottom());
        if (rise <= fall) {
            shape.lineTo(rise, area.getY());
            shape.lineTo(fall, area.getY());
        } else { // they cross, and what each leaves is taken together
            constexpr int steps = 24;
            for (int at = 1; at < steps; ++at) {
                const float x = from + (to - from) * static_cast<float>(at) / steps;
                const float up = std::min(1.0F, (x - from) / std::max(1.0F, rise - from));
                const float down = std::min(1.0F, (to - x) / std::max(1.0F, to - fall));
                shape.lineTo(x, area.getBottom() - up * down * area.getHeight());
            }
        }
        shape.lineTo(to, area.getBottom());
        shape.closeSubPath();

        const bool shown = n == selected_;
        const engine::Colour colour = colour_of(layer);
        const engine::Colour fill = shown ? colour : look::mix(look::ground, colour, 0.2);
        g.setColour(parts::to_juce(fill));
        g.fillPath(shape);
        g.setColour(parts::to_juce(colour));
        g.strokePath(shape, juce::PathStrokeType(1.0F));
        if (area.getHeight() >= 13.0F) {
            const auto words = juce::Rectangle<float>::leftTopRightBottom(
                                   std::min(rise, fall), area.getY(), to, area.getBottom())
                                   .withTrimmedLeft(9.0F)
                                   .withTrimmedRight(6.0F);
            g.setFont(parts::font(look::smallest_text,
                                  shown ? parts::Weight::semi_bold : parts::Weight::regular));
            g.setColour(parts::to_juce(shown ? look::text_on(fill) : look::ink));
            g.drawText(utf8(layer.name), words, juce::Justification::centredLeft, true);
        }
        if (!shown) {
            return;
        }
        for (const ZonePart part : zone_parts) {
            const bool end = part == ZonePart::low || part == ZonePart::high;
            const auto bar =
                handle_bounds(part).toFloat().withSizeKeepingCentre(end ? 5.0F : 4.0F,
                                                                    area.getHeight() / 2.0F - 1.0F);
            g.setColour(parts::to_juce(look::well)); // it stands out from the zone's colour
            g.fillRoundedRectangle(bar.expanded(1.0F), 2.0F);
            g.setColour(parts::to_juce(dragged_ == part ? look::live : look::ink));
            g.fillRoundedRectangle(bar, 1.5F);
        }
    }

    // A keyboard, or lines at every 16 velocities or values of the selector.
    void paint_ruler(juce::Graphics& g) const
    {
        const auto area = ruler_.toFloat();
        const bool keys = kind_ == ZoneKind::keys;
        g.setColour(parts::to_juce(keys ? look::ink : look::well));
        g.fillRect(area);
        g.setFont(parts::font(look::smallest_text));
        const auto number = [&](int value, const juce::String& text) {
            if (!numbers_.isEmpty()) {
                const auto x = juce::roundToInt(x_of_value(value));
                g.setColour(parts::to_juce(look::muted));
                g.drawText(text, numbers_.withX(x).withWidth(40), juce::Justification::centredLeft,
                           false);
            }
        };
        if (!keys) {
            for (int value = 0; value <= engine::MidiNote::max_pitch; value += 16) {
                g.setColour(parts::to_juce(look::edge));
                g.fillRect(x_of_value(std::max<double>(value, lowest())), area.getY(), 1.0F,
                           area.getHeight());
                number(static_cast<int>(std::max<double>(value, lowest())),
                       juce::String(static_cast<int>(std::max<double>(value, lowest()))));
            }
            return;
        }
        for (int key = 0; key <= engine::MidiNote::max_pitch; ++key) {
            const int in_octave = key % 12;
            const float x = x_of_value(key);
            g.setColour(parts::to_juce(look::well));
            const bool black = in_octave == 1 || in_octave == 3 || in_octave == 6 || in_octave == 8
                               || in_octave == 10;
            if (black) {
                g.fillRect(x, area.getY(), step(), area.getHeight() * 0.6F);
                g.fillRect(x + step() / 2.0F, area.getY(), 1.0F, area.getHeight());
            } else if (in_octave == 0 || in_octave == 5) { // two white keys side by side
                g.fillRect(x, area.getY(), 1.0F, area.getHeight());
            }
            if (key % 24 == 0) {
                number(key, juce::String(pitch_name(key)));
            }
        }
    }

    const Desk& desk_;
    ChainModel::Target target_;
    std::vector<ChainModel::LayerView> layers_;
    std::size_t selected_ = 0;
    double selector_ = 0.0;
    ZoneKind kind_ = ZoneKind::keys;
    ZoneKind wanted_ = ZoneKind::keys; // the one chosen, for a Stack that has it
    std::array<juce::TextButton, 3> kind_buttons_{
        juce::TextButton{"Keys"}, juce::TextButton{"Velocity"}, juce::TextButton{"Selector"}};
    std::array<ValueSlider, 4> fields_{ValueSlider{ControlSpec{}}, ValueSlider{ControlSpec{}},
                                       ValueSlider{ControlSpec{}}, ValueSlider{ControlSpec{}}};
    std::array<juce::Rectangle<int>, 4> label_areas_;
    juce::Rectangle<int> title_area_;
    juce::Rectangle<int> lanes_;
    juce::Rectangle<int> ruler_;
    juce::Rectangle<int> numbers_;
    std::optional<ZonePart> dragged_;
    Gesture gesture_;
    engine::NoteZone pressed_zone_;
    float pressed_x_ = 0.0F;
};

// ---- The Macros ------------------------------------------------------------------------

// One Macro: its tag, which leads to its settings, and its value (MAC-1).
class OpenStack::MacroRow final : public juce::Component {
public:
    static constexpr int height = 32;

    MacroRow(const Desk& desk, engine::MacroId of) : macro(of), desk_(desk)
    {
        set_up_slider(*this, value_, {}, "The Macro's value (double-click for its default)", 46);
        value_.onValueChange = [this] {
            const std::string message =
                desk_.modulation.set_macro_value(macro, value_.getValue(), value_.gesture());
            if (message != said_) {
                said_ = message;
                desk_.done(message);
            }
        };
        set_up_modulation(*this, modulated_, {},
                          [this] { desk_.done(desk_.modulation.click_macro(macro)); });
        tag_.setTooltip("Shows the Macro in the Source tab, with its name, its colour and what "
                        "it moves");
        tag_.onClick = [this] { desk_.modulation.select(macro); };
        keep_focus_away(tag_);
        addAndMakeVisible(tag_);
    }

    const engine::MacroId macro;

    void show(const ModulationModel::MacroView& view)
    {
        const juce::String name = utf8(view.name);
        if (name != name_ || view.colour != colour_) {
            name_ = name;
            colour_ = view.colour;
            tag_.setTitle("Go to " + name);
            value_.setTitle(name + " value");
            modulated_.map.setTitle("Map " + name + " value");
            repaint();
        }
        tag_.show(utf8(desk_.modulation.tag_of(macro)));
        if (view.default_value != value_.model().spec().default_value) {
            value_.set_spec(ModulationModel::macro_control(view.default_value));
        }
        const ControlModulation moved =
            view.modulation.in_units([](double value) { return 100.0 * value; });
        value_.follow(moved.shown(view.value));
        if (modulated_.show(value_, moved,
                            [this](double now) { return value_.getTextFromValue(now); },
                            desk_.modulation.mapping())) {
            resized();
        }
    }

    void paint(juce::Graphics& g) override
    {
        if (colour_) {
            g.setColour(parts::to_juce(*colour_));
            g.fillRect(name_area_.withWidth(3).reduced(0, 5));
        }
        g.setFont(parts::font());
        g.setColour(parts::to_juce(look::ink));
        g.drawText(name_, name_area_.withTrimmedLeft(colour_ ? 7 : 2),
                   juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(0, 3);
        tag_.setBounds(area.removeFromLeft(30));
        area.removeFromLeft(gap - 2);
        name_area_ = area.removeFromLeft(64);
        area.removeFromLeft(4);
        modulated_.place(value_, area);
    }

private:
    class Tag final : public juce::Button {
    public:
        Tag() : juce::Button({}) {}
        void show(const juce::String& tag)
        {
            if (tag != text_) {
                text_ = tag;
                repaint();
            }
        }

    private:
        void paintButton(juce::Graphics& g, bool over, bool) override
        {
            TagChip::paint(g, getLocalBounds().toFloat(), look::Source::macro, text_);
            if (over) {
                g.setColour(parts::to_juce(look::ink));
                g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1.0F), 3.0F, 1.5F);
            }
        }
        juce::String text_;
    };

    const Desk& desk_;
    juce::String name_;
    std::optional<engine::Colour> colour_;
    juce::Rectangle<int> name_area_;
    Tag tag_;
    ValueSlider value_{ModulationModel::macro_control()};
    ModulatedControl modulated_;
    std::string said_;
};

class OpenStack::MacroList final : public juce::Component {
public:
    explicit MacroList(const Desk& desk) : desk_(desk)
    {
        setTitle("Macros");
        set_up_viewport(*this, viewport_, list_);
    }

    void show(const ChainModel::View& view)
    {
        const juce::String stack = utf8(view.stack->name);
        if (stack != stack_) {
            stack_ = stack;
            repaint();
        }
        const auto macros = desk_.modulation.macros_of(view.target.track, view.stack->id);
        if (!std::ranges::equal(rows_, macros, {}, [](const auto& row) { return row->macro; },
                                &ModulationModel::MacroView::id)) {
            rows_.clear();
            for (const ModulationModel::MacroView& macro : macros) {
                rows_.push_back(std::make_unique<MacroRow>(desk_, macro.id));
                list_.addAndMakeVisible(*rows_.back());
            }
            resized();
            repaint();
        }
        for (std::size_t n = 0; n < macros.size(); ++n) {
            rows_[n]->show(macros[n]);
        }
    }

    void paint(juce::Graphics& g) override
    {
        g.setColour(parts::to_juce(look::panel));
        g.fillRoundedRectangle(getLocalBounds().toFloat(), corner);
        auto head = getLocalBounds().removeFromTop(title_height + 2).reduced(8, 0);
        paint_title(g, "Macros", head.removeFromLeft(52));
        paint_label(g, stack_, head);
        if (rows_.empty()) {
            paint_label(g, "None. + Macro adds one.",
                        getLocalBounds().reduced(8, 0).withTop(title_height + 4).withHeight(24));
        }
    }

    void resized() override
    {
        viewport_.setBounds(getLocalBounds().withTrimmedTop(title_height + 2).withTrimmedBottom(4)
                                .withTrimmedLeft(8).withTrimmedRight(4));
        const int height = static_cast<int>(rows_.size()) * MacroRow::height;
        // Always with room for the scroll bar: the names are to stand still when it comes.
        list_.setSize(viewport_.getWidth() - viewport_.getScrollBarThickness(), height);
        auto area = list_.getLocalBounds();
        for (const auto& row : rows_) {
            row->setBounds(area.removeFromTop(MacroRow::height));
        }
    }

private:
    const Desk& desk_;
    juce::String stack_;
    juce::Component list_;
    juce::Viewport viewport_;
    std::vector<std::unique_ptr<MacroRow>> rows_;
};

// ---- All of it -------------------------------------------------------------------------

OpenStack::OpenStack(Desk desk)
    : desk_(std::move(desk)),
      path_(std::make_unique<PathBar>(desk_)),
      layers_(std::make_unique<LayerList>(desk_)),
      zones_(std::make_unique<Zones>(desk_)),
      macros_(std::make_unique<MacroList>(desk_))
{
    setInterceptsMouseClicks(false, true);
    for (juce::Component* const part :
         std::initializer_list<juce::Component*>{path_.get(), layers_.get(), zones_.get(), macros_.get()}) {
        addAndMakeVisible(part);
    }
}

OpenStack::~OpenStack() = default;

void OpenStack::show(const ChainModel::View& view)
{
    setVisible(view.stack.has_value());
    if (!view.stack) {
        return;
    }
    path_->show(view);
    if (layers_->show(view)) {
        resized(); // the zones have what the rows leave
    }
    zones_->show(view);
    macros_->show(view);
    const juce::String layer = view.path.empty() ? juce::String() : utf8(view.path.back().layer_name);
    // One without a name of its own is called "Layer 1".
    const juce::String title = (layer.startsWith("Layer ") ? "Chain of " : "Chain of the Layer ") + layer;
    if (title != chain_title_) {
        chain_title_ = title;
        repaint();
    }
}

void OpenStack::paint(juce::Graphics& g)
{
    g.setColour(parts::to_juce(look::panel));
    g.fillRoundedRectangle(left_.toFloat(), corner);
    g.setColour(parts::to_juce(look::line));
    g.fillRect(left_.withTop(zones_->getY() - 4).withHeight(1));
    paint_label(g, chain_title_, chain_title_area_);
}

std::vector<PaintedPart> OpenStack::painted_parts() const
{
    return {{.role = "text", .name = "Chain title", .value = chain_title_, .bounds = chain_title_area_}};
}

void OpenStack::resized()
{
    auto area = getLocalBounds().reduced(gap, 4);
    path_->setBounds(area.removeFromTop(path_height));
    area.removeFromTop(gap);
    left_ = area.removeFromLeft(std::clamp(area.getWidth() * 465 / 1000, 580, 650));
    area.removeFromLeft(gap);
    macros_->setBounds(area.removeFromLeft(macros_width));
    area.removeFromLeft(gap + 2);
    chain_title_area_ = area.removeFromTop(18);
    chain_ = area;

    auto left = left_.reduced(6, 2);
    const int zones = std::max(Zones::least_height, left.getHeight() - layers_->wanted_height() - 9);
    zones_->setBounds(left.removeFromBottom(zones));
    left.removeFromBottom(9);
    layers_->setBounds(left);
    repaint();
}

} // namespace evenflow::app
