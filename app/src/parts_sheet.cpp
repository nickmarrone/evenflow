// SPDX-License-Identifier: AGPL-3.0-or-later

#include "parts_sheet.hpp"

#include "choice_box.hpp"
#include "control_cell.hpp"
#include "device_card.hpp"
#include "look_and_feel.hpp"
#include "meter_bar.hpp"
#include "parts.hpp"

#include <evenflow/app/look.hpp>

#include <cstdlib>
#include <memory>
#include <utility>
#include <vector>

namespace evenflow::app {

namespace {

constexpr int margin = 24;
constexpr int title_height = 24;
constexpr int label_height = 32;

class Sheet final : public juce::Component {
public:
    Sheet()
    {
        setTitle("Every state");
        setWantsKeyboardFocus(true);
        buttons();
        fields();
        controls();
        cards();
        setSize(1240, at_.y + margin);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(parts::to_juce(look::ground));
        for (const Text& text : texts_) {
            g.setColour(parts::to_juce(text.title ? look::ink : look::muted));
            g.setFont(text.title ? parts::font(14.0F, parts::Weight::semi_bold)
                                 : parts::font(look::smallest_text));
            g.drawFittedText(text.words, text.place, juce::Justification::topLeft, 2, 1.0F);
        }
    }

    void paintOverChildren(juce::Graphics& g) override
    {
        for (const juce::Component* const part : focused_) {
            parts::paint_focus(g, part->getBounds().toFloat());
        }
    }

private:
    struct Text {
        juce::String words;
        juce::Rectangle<int> place;
        bool title;
    };

    void start_row(const juce::String& title, int height)
    {
        row_height_ = height;
        texts_.push_back({title, {at_.x, at_.y, 200, title_height}, true});
        kind_ = title;
    }
    void end_row()
    {
        at_ = {margin, at_.y + title_height + row_height_ + label_height + 12};
    }
    void next_kind(const juce::String& title)
    {
        at_.x += margin;
        texts_.push_back({title, {at_.x, at_.y, 200, title_height}, true});
        kind_ = title;
    }

    template <class Part>
    Part& put(const juce::String& state, int width, std::unique_ptr<Part> part, bool focus = false)
    {
        Part& placed = *part;
        placed.setBounds(at_.x, at_.y + title_height, width, row_height_);
        texts_.push_back({state, {at_.x, at_.y + title_height + row_height_ + 4, width + 8, label_height}, false});
        at_.x += width + 18;
        addAndMakeVisible(placed);
        if (focus) {
            focused_.push_back(&placed);
        }
        parts_.push_back(std::move(part));
        return placed;
    }

    template <class Button>
    Button& button(const juce::String& text, const juce::String& state, int width, bool on,
                   bool in_use = true, bool focus = false)
    {
        auto made = std::make_unique<Button>(text);
        made->setTitle(kind_ + ", " + state);
        made->setClickingTogglesState(true);
        made->setToggleState(on, juce::dontSendNotification);
        made->setEnabled(in_use);
        return put(state, width, std::move(made), focus);
    }

    void buttons()
    {
        start_row("Button", 24);
        button<juce::TextButton>("Listen", "Off", 82, false);
        button<juce::TextButton>("Listen", "On", 82, true);
        button<juce::TextButton>("Listen", "Focus", 82, false, true, true);
        button<juce::TextButton>("Listen", "Not in use now", 82, false, false);
        next_kind("Switch");
        button<juce::ToggleButton>("Sync", "Off", 82, false);
        button<juce::ToggleButton>("Sync", "On", 82, true);
        button<juce::ToggleButton>("Sync", "Focus", 82, true, true, true);
        button<juce::ToggleButton>("Sync", "Not in use now", 82, false, false);
        next_kind("Tab");
        button<TabButton>("Chain", "Chosen", 70, true);
        button<TabButton>("Clip", "Behind", 70, false);
        button<TabButton>("Scene", "Focus", 70, false, true, true);
        end_row();
    }

    ChoiceBox& choice(const juce::String& state, bool focus = false)
    {
        auto box = std::make_unique<ChoiceBox>();
        box->setTitle(kind_ + ", " + state);
        box->offer({"Phones", "Speakers"}, 1);
        return put(state, 126, std::move(box), focus);
    }

    void fields()
    {
        start_row("Field", 24);
        choice("Chosen");
        auto typed = std::make_unique<juce::TextEditor>();
        typed->setTitle("Field, Typed in");
        typed->setText("Phones", false);
        typed->setIndents(7, 4);
        typed->applyFontToAllText(parts::font());
        dress_field(*typed, true);
        put("Typed in", 126, std::move(typed));
        choice("Focus", true);
        auto& gone = choice("The output is not there");
        gone.offer({"Phones (missing)"}, 1);
        gone.show_missing(true);
        choice("Not in use now").setEnabled(false);

        next_kind("Meter");
        MeterModel::View level;
        level.left = {.peak_db = -6.0, .hold_db = -3.0, .rms_db = -14.0};
        level.right = {.peak_db = -9.0, .hold_db = -5.0, .rms_db = -18.0};
        const auto meter = [&](const juce::String& state, const MeterModel::View& view) {
            auto bar = std::make_unique<MeterBar>();
            bar->setTitle("Meter, " + state);
            bar->show(view);
            put(state, 110, std::move(bar));
        };
        meter("Silent", {});
        meter("Plays", level);
        level.clipped = true;
        meter("Clipped", level);
        end_row();
    }

    ControlCell& control(const juce::String& state, bool focus = false)
    {
        auto cell = std::make_unique<ControlCell>(
            "Feedback", ControlSpec{.min = 0.0, .max = 100.0, .default_value = 42.0, .unit = "%", .decimals = 0});
        cell->setTitle("Control, " + state);
        return put(state, ControlCell::usual_width, std::move(cell), focus);
    }

    void controls()
    {
        using look::Mark;
        using look::Source;
        start_row("Control", ControlCell::height);
        control("Nothing moves it");
        control("An Offset").show({.mark = {Mark::offset, Source::lfo, 0.26, 0.6}, .tag = "L1"});
        control("A Range").show({.mark = {Mark::range, Source::follower, 0.2, 0.7}, .tag = "F1"});
        control("Three mappings").show({.mark = {Mark::offset, Source::lfo, 0.26, 0.6}, .tag = "L1", .more = 2});
        control("Taken over by hand, the Range waits")
            .show({.mark = {Mark::held, Source::follower, 0.2, 0.7}, .tag = "F1"});
        control("A Source waits to be mapped").offer_mapping(Source::lfo, "L1");
        control("Keyboard focus", true);
        end_row();
        start_row("Control", ControlCell::height);
        control("Not in use now").setEnabled(false);
        end_row();
    }

    DeviceCard& card(const juce::String& state, int width, look::CardState shown, bool focus = false)
    {
        auto made = std::make_unique<DeviceCard>("Delay");
        made->setTitle("Device, " + state);
        made->show_folded(width == DeviceCard::folded_width);
        made->show_state(shown);
        MeterModel::View level;
        level.left = {.peak_db = -12.0, .hold_db = -9.0, .rms_db = -20.0};
        level.right = {.peak_db = -14.0, .hold_db = -10.0, .rms_db = -24.0};
        made->show_level(level);
        return put(state, width, std::move(made), focus);
    }

    void cards()
    {
        using look::CardState;
        constexpr int folded = DeviceCard::folded_width;
        start_row("Device", 144);
        card("On", folded, CardState::on);
        card("Off", folded, CardState::off);
        card("Selected", folded, CardState::on).show_selected(true);
        card("Focus", folded, CardState::on, true);
        card("Frozen", folded, CardState::frozen);
        card("Loads", folded, CardState::loading);
        card("Crashed", folded, CardState::crashed);
        card("Not installed", folded, CardState::missing);
        next_kind("Device, open");
        card("Open", 180, CardState::on);
        card("Open, crashed", 180, CardState::crashed).show_selected(true);
        end_row();
    }

    juce::Point<int> at_{margin, margin};
    int row_height_ = 0;
    juce::String kind_;
    std::vector<Text> texts_;
    std::vector<std::unique_ptr<juce::Component>> parts_;
    std::vector<const juce::Component*> focused_;
};

} // namespace

std::unique_ptr<juce::Component> open_parts_sheet_if_asked()
{
    if (std::getenv("EVENFLOW_PARTS_SHEET") == nullptr) {
        return nullptr;
    }
    auto sheet = std::make_unique<Sheet>();
    sheet->setName("Every state");
    sheet->setTopLeftPosition(0, 0);
    sheet->addToDesktop(juce::ComponentPeer::windowAppearsOnTaskbar);
    sheet->setVisible(true);
    sheet->toFront(true);
    sheet->grabKeyboardFocus(); // itself, and none of its parts
    return sheet;
}

} // namespace evenflow::app
