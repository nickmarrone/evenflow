// SPDX-License-Identifier: AGPL-3.0-or-later

#include "perform_view.hpp"

#include "control_menu.hpp"
#include "keyboard_focus.hpp"
#include "modulated_control.hpp"
#include "parts.hpp"
#include "value_slider.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 30;
constexpr int side = 8;
constexpr int gap = 6;
constexpr int row_gap = 4;
constexpr int least_tile = 46; // the height of a control's
constexpr int most_tile = 72;
constexpr int least_device = 84;
constexpr int most_device = 112;
constexpr int device_width = 130; // at least
constexpr int usual_devices = 6;  // which fewer are as wide as
constexpr int wide = 1700;        // the window's width, from which there are more in a row
constexpr float name_size = 16.0F;
constexpr float value_size = 18.0F;
constexpr int groove_height = 8;
constexpr int release_width = 72;

juce::String utf8(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str());
}

void paint_tile(juce::Graphics& g, const juce::Component& of, bool over)
{
    g.setColour(parts::to_juce(over ? look::mix(look::panel, look::field, 0.5) : look::panel));
    g.fillRoundedRectangle(of.getLocalBounds().toFloat(), 2.0F);
    g.setColour(parts::to_juce(look::edge));
    g.drawRoundedRectangle(of.getLocalBounds().toFloat().reduced(0.5F), 2.0F, 1.0F);
}

} // namespace

// ---- One control ----------------------------------------------------------------------

// Its name and its value, over how far it is along its range. All of it is the control: a
// drag anywhere moves it, and a click on a switch or a list changes that.
class PerformView::ControlTile final : public juce::Component {
public:
    ControlTile(PerformView& view, const PerformModel::Control& control)
        : destination(control.destination), view_(view)
    {
        if (control.is_switch || !control.choices.empty()) {
            press_ = std::make_unique<Press>(*this);
            press_->onClick = [this] { pressed(); };
            addAndMakeVisible(*press_);
        } else {
            drag_ = std::make_unique<Drag>(*this, control.control);
            drag_->setSliderStyle(juce::Slider::LinearHorizontal);
            drag_->setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
            drag_->setPopupDisplayEnabled(false, false, nullptr); // it says its value itself
            drag_->onValueChange = [this] {
                view_.say(view_.model_.set(destination, drag_->getValue(), drag_->gesture()));
                show_value();
            };
            addAndMakeVisible(*drag_);
        }
        addChildComponent(tag_);
        map_.onClick = [this] { view_.say(view_.model_.map(destination)); };
        addChildComponent(map_);
        show(control);
    }

    const engine::ModulationDestination destination;
    // The tile can go on as that of this.
    [[nodiscard]] bool fits(const PerformModel::Control& control) const
    {
        return control.destination == destination
               && (press_ != nullptr) == (control.is_switch || !control.choices.empty())
               && (press_ != nullptr
                   || (drag_->model().spec().max == control.control.max
                       && drag_->model().spec().min == control.control.min
                       && drag_->model().spec().default_value == control.control.default_value
                       && drag_->model().spec().unit == control.control.unit));
    }

    void show(const PerformModel::Control& control)
    {
        control_ = control;
        const juce::String name = utf8(control.name);
        face().setTitle(name);
        if (auto* const tip = dynamic_cast<juce::SettableTooltipClient*>(&face())) {
            tip->setTooltip(utf8(control.full_name)
                            + (drag_ ? "; double-click for the default" : ""));
        }
        map_.setTitle("Map " + name);
        const bool waited = map_.isVisible();
        map_.offer(control.mappable);
        if (map_.isVisible() != waited) {
            face().repaint();
        }
        HasControlMenu::tell(face(), {.destination = destination});
        if (drag_) {
            drag_->follow(control.value);
            (void)show_modulation(*drag_, now_, control.modulation, [this](double value) {
                return drag_->getTextFromValue(value);
            });
        }
        const bool moved = tag_.show(control.modulation);
        show_value();
        if (moved || name != name_ || held_ != control.modulation.held) {
            name_ = name;
            held_ = control.modulation.held;
            resized();
            face().repaint();
        }
    }

    void resized() override
    {
        face().setBounds(getLocalBounds());
        map_.setBounds(getLocalBounds());
        if (!tag_.isVisible()) {
            return;
        }
        const int wanted = tag_.wanted_width();
        if (held_) {
            tag_.setBounds(getWidth() - release_width - 6, getHeight() - 25, release_width, 22);
        } else if (tag_.is_jack()) {
            tag_.setBounds(getWidth() - wanted - 3, 4, wanted, 22);
        } else {
            const int named =
                juce::roundToInt(parts::width_of(name_, parts::font(name_size))) + 5;
            const int room = getWidth() - 14 - value_width();
            tag_.setBounds(9 + std::clamp(named, 0, std::max(0, room - 9 - wanted)), 4, wanted, 22);
        }
    }

private:
    class Drag final : public ValueSlider {
    public:
        Drag(ControlTile& tile, ControlSpec spec) : ValueSlider(std::move(spec)), tile_(tile) {}
        void paint(juce::Graphics& g) override { tile_.paint_face(g, isMouseOverOrDragging()); }
        void mouseEnter(const juce::MouseEvent&) override { repaint(); }
        void mouseExit(const juce::MouseEvent&) override { repaint(); }

    private:
        ControlTile& tile_;
    };
    class Press final : public WithControlMenu<juce::TextButton> {
    public:
        explicit Press(ControlTile& tile) : tile_(tile) { keep_focus_away(*this); }
        void paintButton(juce::Graphics& g, bool over, bool) override { tile_.paint_face(g, over); }

    private:
        ControlTile& tile_;
    };

    [[nodiscard]] juce::Component& face() const
    {
        return drag_ ? static_cast<juce::Component&>(*drag_)
                     : static_cast<juce::Component&>(*press_);
    }
    [[nodiscard]] juce::String value_text() const
    {
        if (drag_) {
            return drag_->getTextFromValue(drag_->getValue());
        }
        if (control_.is_switch) {
            return control_.value >= 0.5 ? "On" : "Off";
        }
        const auto at = static_cast<std::size_t>(std::max(0L, std::lround(control_.value)));
        return at < control_.choices.size() ? utf8(control_.choices[at]) : juce::String();
    }
    [[nodiscard]] int value_width() const
    {
        return juce::roundToInt(parts::width_of(
            value_text(), parts::font(value_size, parts::Weight::bold)));
    }
    void show_value()
    {
        const juce::String text = value_text();
        if (text == said_) {
            return;
        }
        said_ = text;
        if (press_) {
            press_->setButtonText(text); // which a screen reader says
            press_->setToggleState(control_.is_switch && control_.value >= 0.5,
                                   juce::dontSendNotification);
        }
        resized();
        face().repaint();
    }
    void pressed()
    {
        if (control_.is_switch) {
            set(control_.value >= 0.5 ? 0.0 : 1.0);
            return;
        }
        juce::PopupMenu menu;
        const auto now = std::lround(control_.value);
        for (std::size_t n = 0; n < control_.choices.size(); ++n) {
            menu.addItem(utf8(control_.choices[n]), true, std::cmp_equal(n, now),
                         [self = juce::Component::SafePointer<ControlTile>(this), n] {
                             if (self != nullptr) {
                                 self->set(static_cast<double>(n));
                             }
                         });
        }
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(press_.get()));
    }
    void set(double value)
    {
        view_.say(view_.model_.set(destination, value));
        view_.refresh(); // which may take this tile away
    }

    void paint_face(juce::Graphics& g, bool over) const
    {
        const bool lit = press_ && press_->getToggleState();
        paint_tile(g, *this, over);
        const bool at_the_right = held_ || (tag_.isVisible() && tag_.is_jack());
        const int middle = held_ ? 13 : 15;
        const int right = getWidth() - 9 - (at_the_right && !held_ ? tag_.getWidth() : 0);
        const auto bold = parts::font(value_size, parts::Weight::bold);
        const auto row = juce::Rectangle<int>(9, middle - 11, right - 9, 22);
        g.setColour(parts::to_juce(lit ? look::live : look::ink));
        g.setFont(bold);
        const int value = std::min(value_width() + 2, row.getWidth() * 2 / 3);
        auto words = row;
        const auto number = words.removeFromRight(value);
        if (!map_.isVisible()) { // whose sign is there
            g.drawText(value_text(), number, juce::Justification::centredRight, true);
        }
        words.removeFromRight(6);
        if (tag_.isVisible() && !at_the_right) {
            words.setRight(std::min(words.getRight(), tag_.getX() - 3));
        }
        g.setColour(parts::to_juce(look::ink));
        g.setFont(parts::font(name_size));
        g.drawText(name_, words, juce::Justification::centredLeft, true);

        const auto groove =
            juce::Rectangle<int>(9, getHeight() - 5 - groove_height,
                                 getWidth() - 18 - (held_ ? release_width + 4 : 0), groove_height)
                .toFloat();
        const auto plain = look::slider(look::Mark::none, look::Source::note).groove;
        if (press_) {
            if (control_.is_switch) { // a lamp as long as the tile
                parts::paint_shape(g, groove, plain, 2.0F);
                if (lit) {
                    g.setColour(parts::to_juce(look::live));
                    g.fillRect(groove.reduced(1.0F));
                }
            }
            return;
        }
        const double at = drag_->valueToProportionOfLength(drag_->getValue());
        const ValueSlider::Shown& mark = drag_->mark();
        if (mark.kind == look::Mark::none) {
            parts::paint_shape(g, groove, plain, 2.0F);
            g.setColour(parts::to_juce(look::ink));
            const auto inside = groove.reduced(1.0F);
            // From the middle, for what goes both ways from nothing.
            const ControlSpec& spec = drag_->model().spec();
            const double from = spec.min < 0.0 && spec.max == -spec.min ? 0.5 : 0.0;
            const auto x = [&](double part) {
                return inside.getX() + static_cast<float>(part) * inside.getWidth();
            };
            g.fillRect(juce::Rectangle<float>::leftTopRightBottom(
                x(std::min(from, at)), inside.getY(), std::max(x(std::max(from, at)), x(std::min(from, at)) + 1.0F),
                inside.getBottom()));
            return;
        }
        parts::paint_slider(g, groove.expanded(0.0F, 3.0F), look::slider(mark.kind, mark.source),
                            {.value = at, .from = mark.from, .to = mark.to});
    }

    PerformView& view_;
    PerformModel::Control control_;
    juce::String name_;
    juce::String said_;
    bool held_ = false;
    std::unique_ptr<Drag> drag_;
    std::unique_ptr<Press> press_;
    juce::Label now_; // not shown: the mark says it
    SourceTag tag_;
    MapButton map_;
};

// ---- One Device -----------------------------------------------------------------------

class PerformView::DeviceBox final : public juce::Component {
public:
    DeviceBox(PerformView& view, const PerformModel::DeviceTile& device)
        : id(device.id), view_(view)
    {
        power_.onClick = [this] {
            view_.say(view_.model_.set_device_on(id, !power_.getToggleState()));
            view_.refresh();
        };
        freeze_.onClick = [this] {
            view_.say(view_.model_.set_frozen(id, !freeze_.getToggleState()));
            view_.refresh();
        };
        clear_.onClick = [this] { view_.say(view_.model_.clear_sound(id)); };
        freeze_.setTooltip("Holds what sounds in it");
        clear_.setTooltip("Ends what sounds in this Device alone");
        for (juce::Button* const button : std::initializer_list<juce::Button*>{&power_, &freeze_, &clear_}) {
            button->setMouseClickGrabsKeyboardFocus(false);
            addChildComponent(*button);
        }
        show(device);
    }

    const engine::DeviceId id;

    void show(const PerformModel::DeviceTile& device)
    {
        if (device == shown_) {
            return;
        }
        shown_ = device;
        const juce::String name = utf8(device.name);
        setTitle(name + " in Perform");
        power_.setTitle(name + " on");
        power_.setVisible(device.on.has_value());
        power_.setToggleState(device.on.value_or(false), juce::dontSendNotification);
        freeze_.setTitle(name + " Freeze");
        freeze_.setVisible(device.frozen.has_value());
        freeze_.setToggleState(device.frozen.value_or(false), juce::dontSendNotification);
        clear_.setTitle(name + " Clear");
        clear_.setButtonText(device.frozen ? "Clear" : "Clear sound");
        clear_.setVisible(device.holds_sound);
        resized();
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        paint_tile(g, *this, false);
        const bool off = shown_.on == false;
        auto words = getLocalBounds().withTrimmedLeft(shown_.on ? 46 : 9).withTrimmedRight(6);
        g.setColour(parts::to_juce(off ? look::muted : look::ink));
        g.setFont(parts::font(17.0F, parts::Weight::semi_bold));
        g.drawText(utf8(shown_.name), words.withY(off ? 4 : 11).withHeight(22),
                   juce::Justification::centredLeft, true);
        if (off) {
            g.setFont(parts::font(14.0F));
            g.drawText("Off", words.withY(24).withHeight(18), juce::Justification::centredLeft);
        }
    }

    void resized() override
    {
        power_.setBounds(6, 6, 32, 32);
        auto row = getLocalBounds().reduced(6).removeFromBottom(30);
        if (freeze_.isVisible()) {
            freeze_.setBounds(row.removeFromLeft((row.getWidth() - 6) / 2));
            row.removeFromLeft(6);
        }
        clear_.setBounds(row);
    }

private:
    class Power final : public juce::Button {
    public:
        Power() : juce::Button({}) { setToggleable(true); }

    private:
        void paintButton(juce::Graphics& g, bool over, bool) override
        {
            const auto area = getLocalBounds().toFloat();
            const bool on = getToggleState();
            g.setColour(parts::to_juce(on ? look::live : look::field));
            g.fillRoundedRectangle(area, 3.0F);
            if (!on || over) {
                g.setColour(parts::to_juce(over ? look::ink : look::edge));
                g.drawRoundedRectangle(area.reduced(0.5F), 3.0F, 1.0F);
            }
            const auto centre = area.getCentre().translated(0.0F, 1.0F);
            constexpr float pi = juce::MathConstants<float>::pi;
            juce::Path sign;
            sign.addCentredArc(centre.x, centre.y, 7.0F, 7.0F, 0.0F, 0.2F * pi, 1.8F * pi, true);
            sign.startNewSubPath(centre.translated(0.0F, -9.0F));
            sign.lineTo(centre.translated(0.0F, -1.0F));
            g.setColour(parts::to_juce(on ? look::ink_on_light : look::muted));
            g.strokePath(sign, juce::PathStrokeType(2.0F));
        }
    };

    PerformView& view_;
    PerformModel::DeviceTile shown_;
    Power power_;
    juce::TextButton freeze_{"Freeze"};
    juce::TextButton clear_{"Clear sound"};
};

// ---- The view -------------------------------------------------------------------------

PerformView::Tools::Tools()
{
    setInterceptsMouseClicks(false, true);
    more.setJustificationType(juce::Justification::centredRight);
    more.setInterceptsMouseClicks(false, false);
    more.setTitle("More in Perform");
    addChildComponent(more);
    clear.setTooltip("Ends what sounds in every Device of the track; its clip plays on");
    clear.setMouseClickGrabsKeyboardFocus(false);
    addChildComponent(clear);
}

void PerformView::Tools::resized()
{
    auto area = getLocalBounds();
    if (clear.isVisible()) {
        const int wanted = juce::roundToInt(parts::width_of(clear.getButtonText(), parts::font())) + 24;
        clear.setBounds(area.removeFromRight(std::min(wanted, area.getWidth())));
        area.removeFromRight(8);
    }
    more.setBounds(area);
}

PerformView::PerformView(PerformModel& model) : model_(model)
{
    tools_.clear.onClick = [this] { say(model_.clear_sound()); };
    refresh();
    startTimerHz(refreshes_per_second);
}

PerformView::~PerformView()
{
    stopTimer();
}

void PerformView::show(Shown shown)
{
    shown_ = shown;
    refresh();
}

void PerformView::say(const std::string& message) const
{
    if (!message.empty() && on_message) {
        on_message(message);
    }
}

void PerformView::timerCallback()
{
    if (isShowing()) {
        refresh();
    }
}

void PerformView::refresh()
{
    const auto track = model_.track();
    head_.show(track ? utf8(track->name) : juce::String("No track is selected"),
               track ? juce::String(track->kind) : juce::String(),
               track ? track->colour : std::nullopt);
    const juce::String clear = track ? "Clear sound of " + utf8(track->name) : juce::String("Clear sound");
    if (const bool offered = track && shown_ == Shown::devices;
        offered != tools_.clear.isVisible() || clear != tools_.clear.getButtonText()) {
        tools_.clear.setButtonText(clear);
        tools_.clear.setTitle("Clear sound of the track");
        tools_.clear.setVisible(offered);
        tools_.resized();
    }
    if (shown_ == Shown::controls) {
        show_controls();
    } else {
        show_devices();
    }
    const juce::String empty =
        !track                                             ? juce::String("Select a track to see its controls")
        : shown_ == Shown::controls && controls_.empty() ? juce::String("Nothing is shown here yet: right-click a control and choose Show in Perform")
        : shown_ == Shown::devices && devices_.empty()   ? juce::String("The track has no Devices")
                                                           : juce::String();
    if (empty != empty_) {
        empty_ = empty;
        repaint();
    }
}

void PerformView::show_controls()
{
    const auto controls = model_.controls();
    devices_.clear();
    const bool same = std::ranges::equal(controls_, controls, [](const auto& tile, const auto& control) {
        return tile->fits(control);
    });
    if (!same) {
        std::vector<std::unique_ptr<ControlTile>> tiles;
        for (const PerformModel::Control& control : controls) {
            const auto old = std::ranges::find_if(controls_, [&](const auto& tile) {
                return tile != nullptr && tile->fits(control);
            });
            tiles.push_back(old != controls_.end() ? std::move(*old)
                                                   : std::make_unique<ControlTile>(*this, control));
            addAndMakeVisible(*tiles.back());
        }
        controls_ = std::move(tiles);
        resized();
    }
    for (std::size_t n = 0; n < controls.size(); ++n) {
        controls_[n]->show(controls[n]);
    }
}

void PerformView::show_devices()
{
    const auto devices = model_.devices();
    controls_.clear();
    const bool same = std::ranges::equal(devices_, devices, [](const auto& tile, const auto& device) {
        return tile->id == device.id;
    });
    if (!same) {
        std::vector<std::unique_ptr<DeviceBox>> tiles;
        for (const PerformModel::DeviceTile& device : devices) {
            const auto old = std::ranges::find_if(devices_, [&](const auto& tile) {
                return tile != nullptr && tile->id == device.id;
            });
            tiles.push_back(old != devices_.end() ? std::move(*old)
                                                  : std::make_unique<DeviceBox>(*this, device));
            addAndMakeVisible(*tiles.back());
        }
        devices_ = std::move(tiles);
        resized();
    }
    for (std::size_t n = 0; n < devices.size(); ++n) {
        devices_[n]->show(devices[n]);
    }
}

void PerformView::place(const std::vector<juce::Component*>& tiles, int across, int least_height,
                        int most_height)
{
    const auto area = getLocalBounds().reduced(side, 0).withTrimmedTop(6).withTrimmedBottom(6);
    const int rows = std::max(1, (area.getHeight() + row_gap) / (least_height + row_gap));
    // They get higher with the area, but only the rows there are.
    const int used = std::clamp((static_cast<int>(tiles.size()) + across - 1) / across, 1, rows);
    const int height = std::clamp((area.getHeight() - row_gap * (used - 1)) / used, least_height, most_height);
    const auto room = static_cast<std::size_t>(rows * across);
    for (std::size_t n = 0; n < tiles.size(); ++n) {
        const int column = static_cast<int>(n) % across;
        const int row = static_cast<int>(n) / across;
        const auto x = [&](int at) { return area.getX() + at * (area.getWidth() + gap) / across; };
        tiles[n]->setVisible(n < room);
        tiles[n]->setBounds(x(column), area.getY() + row * (height + row_gap),
                            x(column + 1) - gap - x(column), height);
    }
    const std::size_t left = tiles.size() > room ? tiles.size() - room : 0;
    tools_.more.setVisible(left > 0);
    tools_.more.setText(juce::String(left) + " more: drag this edge up", juce::dontSendNotification);
}

void PerformView::resized()
{
    std::vector<juce::Component*> tiles;
    if (shown_ == Shown::controls) {
        for (const auto& tile : controls_) {
            tiles.push_back(tile.get());
        }
        const auto* const window = getTopLevelComponent();
        place(tiles, window != nullptr && window->getWidth() >= wide ? 12 : 8, least_tile, most_tile);
    } else {
        for (const auto& tile : devices_) {
            tiles.push_back(tile.get());
        }
        const int most = std::max(1, (getWidth() - 2 * side + gap) / (device_width + gap));
        place(tiles, std::clamp(static_cast<int>(tiles.size()), std::min(usual_devices, most), most), least_device, most_device);
    }
}

void PerformView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
    if (empty_.isNotEmpty()) {
        g.setColour(parts::to_juce(look::muted));
        g.setFont(parts::font(name_size));
        g.drawText(empty_, getLocalBounds().reduced(side * 2, 0), juce::Justification::centred, true);
    }
}

} // namespace evenflow::app
