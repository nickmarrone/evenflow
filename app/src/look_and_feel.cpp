// SPDX-License-Identifier: AGPL-3.0-or-later

#include "look_and_feel.hpp"

#include "choice_box.hpp"
#include "control_cell.hpp"
#include "part_keys.hpp"
#include "parts.hpp"
#include "typing.hpp"
#include "value_slider.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <initializer_list>

namespace evenflow::app {

namespace {

using parts::to_juce;
using parts::Weight;

constexpr float switch_width = 26.0F;
constexpr float switch_height = 14.0F;
constexpr float switch_gap = 8.0F; // between it and its name
// In a narrow cell the switches of a column line up at the right, as on the drawings.
// In a wide row that would be far from the name, so there it comes first.
constexpr int widest_cell = 160;

constexpr int text_inset = 7; // of a field
constexpr int arrow_room = 20;
constexpr int tab_inset = 13;

engine::Colour of_juce(juce::Colour colour)
{
    return {.red = colour.getRed(), .green = colour.getGreen(), .blue = colour.getBlue()};
}

// As the look has it, or with the colour that this button was given for this state.
look::PartStyle style_of(const juce::Button& button)
{
    const bool on = button.getToggleState();
    auto style = dynamic_cast<const TabButton*>(&button) != nullptr
                     ? look::tab(on)
                     : look::button(on, button.isEnabled());
    const int id = on ? juce::TextButton::buttonOnColourId : juce::TextButton::buttonColourId;
    if (button.isEnabled() && button.isColourSpecified(id)) {
        const auto given = button.findColour(id);
        const auto fill = look::mix(look::panel, of_juce(given.withAlpha(1.0F)),
                                    static_cast<double>(given.getFloatAlpha()));
        style.fill = fill;
        style.outline = look::edge;
        style.text = look::text_on(fill);
    }
    return style;
}

look::PartStyle hovered(look::PartStyle style, bool over, bool down)
{
    if (style.fill && (over || down)) {
        const auto towards = look::text_on(*style.fill) == look::ink ? look::ink : look::ground;
        style.fill = look::mix(*style.fill, towards, down ? 0.16 : 0.07);
    }
    return style;
}

juce::Path shape_of(const juce::Button& button, float line)
{
    const auto area = button.getLocalBounds().toFloat().reduced(line / 2.0F);
    const bool left = button.isConnectedOnLeft();
    const bool right = button.isConnectedOnRight();
    const bool top = button.isConnectedOnTop();
    const bool bottom = button.isConnectedOnBottom() || dynamic_cast<const TabButton*>(&button) != nullptr;
    juce::Path path;
    path.addRoundedRectangle(area.getX(), area.getY(), area.getWidth(), area.getHeight(), 3.0F, 3.0F,
                             !(left || top), !(right || top), !(left || bottom), !(right || bottom));
    return path;
}

// JUCE's own fonts keep the size they were given, but are never too small to read.
juce::Font readable(juce::Font font)
{
    return font.getHeightInPoints() < look::smallest_text ? font.withPointHeight(look::smallest_text)
                                                           : font;
}

// As JUCE's own: the wheel turns the slider below, and a screen reader hears
// the slider and not its text box.
class SliderTextBox : public TypingLabel {
public:
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override {}

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return createIgnoredAccessibilityHandler(*this);
    }
};

// A number shown large, with its unit small behind it, where there is room.
class LargeNumberBox final : public SliderTextBox {
public:
    void paint(juce::Graphics& g) override
    {
        if (isBeingEdited()) {
            return;
        }
        const auto text = getText();
        const auto number = text.upToFirstOccurrenceOf(" ", false, false);
        auto area = getLocalBounds();
        g.setColour(to_juce(isEnabled() ? look::ink : look::muted));
        g.setFont(getFont());
        g.drawText(number, area.removeFromLeft(juce::roundToInt(parts::width_of(number, getFont())) + 6),
                   juce::Justification::centredLeft, false);
        const auto unit = text.fromFirstOccurrenceOf(" ", false, false);
        const auto* const slider = dynamic_cast<const juce::Slider*>(getParentComponent());
        if ((slider != nullptr && slider->getSliderStyle() == juce::Slider::LinearHorizontal) || parts::width_of(unit, parts::font()) > static_cast<float>(area.getWidth())) {
            return; // something beside the number needs the room
        }
        g.setColour(to_juce(look::muted));
        g.setFont(parts::font());
        if (slider == nullptr || !slider->getProperties().contains("unit_is_covered")) {
            g.drawText(unit, area.withTrimmedBottom(4), juce::Justification::bottomLeft, false);
        }
    }
};

} // namespace

AppLookAndFeel::AppLookAndFeel()
    : LookAndFeel_V4({to_juce(look::ground), to_juce(look::field), to_juce(look::panel),
                      to_juce(look::edge), to_juce(look::ink), to_juce(look::ink),
                      to_juce(look::ink_on_light), to_juce(look::ink), to_juce(look::ink)})
{
    const auto set = [this](std::initializer_list<int> ids, engine::Colour colour) {
        for (const int id : ids) {
            setColour(id, to_juce(colour));
        }
    };
    set({juce::TextButton::textColourOnId, juce::Label::textWhenEditingColourId,
         juce::PopupMenu::highlightedTextColourId, juce::CaretComponent::caretColourId},
        look::ink_on_light);
    set({juce::Label::backgroundWhenEditingColourId, juce::PopupMenu::highlightedBackgroundColourId},
        look::ink);
    set({juce::TextEditor::backgroundColourId, juce::ComboBox::backgroundColourId,
         juce::Slider::textBoxBackgroundColourId, juce::TooltipWindow::backgroundColourId,
         juce::BubbleComponent::backgroundColourId, juce::ListBox::backgroundColourId},
        look::well);
    set({juce::TextEditor::outlineColourId, juce::TextEditor::focusedOutlineColourId,
         juce::Slider::textBoxOutlineColourId, juce::TooltipWindow::outlineColourId,
         juce::BubbleComponent::outlineColourId, juce::ScrollBar::thumbColourId},
        look::edge);
    // What is marked in a field that is typed in, which is light.
    set({juce::TextEditor::highlightColourId, juce::Slider::textBoxHighlightColourId}, look::muted);
    set({juce::TextEditor::highlightedTextColourId}, look::ink_on_light);
    set({juce::PopupMenu::headerTextColourId, juce::GroupComponent::textColourId,
         juce::ComboBox::arrowColourId},
        look::muted);
    set({juce::TabbedComponent::outlineColourId, juce::TabbedButtonBar::tabOutlineColourId,
         juce::GroupComponent::outlineColourId},
        look::line);
}

// ---- Type ----------------------------------------------------------------------

juce::Typeface::Ptr AppLookAndFeel::getTypefaceForFont(const juce::Font& font)
{
    if (font.getTypefaceName() == juce::Font::getDefaultSansSerifFontName()) {
        return parts::typeface(font.isBold() ? Weight::semi_bold : Weight::regular);
    }
    return LookAndFeel_V4::getTypefaceForFont(font);
}

juce::Font AppLookAndFeel::getLabelFont(juce::Label& label)
{
    return readable(label.getFont());
}

juce::Font AppLookAndFeel::getComboBoxFont(juce::ComboBox&) { return parts::font(); }
juce::Font AppLookAndFeel::getPopupMenuFont() { return parts::font(); }
// JUCE's own makes the menu's font bold, which it cannot do with a typeface it was given.
void AppLookAndFeel::drawPopupMenuSectionHeader(juce::Graphics& g,
                                                const juce::Rectangle<int>& area,
                                                const juce::String& name)
{
    g.setFont(parts::font(look::usual_text, Weight::semi_bold));
    g.setColour(findColour(juce::PopupMenu::headerTextColourId));
    g.drawText(name, area.withTrimmedLeft(12).withTrimmedRight(4),
               juce::Justification::centredLeft, true);
}
juce::Font AppLookAndFeel::getMenuBarFont(juce::MenuBarComponent&, int, const juce::String&)
{
    return parts::font();
}
int AppLookAndFeel::getMenuBarItemWidth(juce::MenuBarComponent&, int, const juce::String& name)
{
    return static_cast<int>(parts::width_of(name, parts::font())) + 18;
}
juce::Font AppLookAndFeel::getSliderPopupFont(juce::Slider&)
{
    return parts::font(look::usual_text, Weight::semi_bold);
}
juce::Font AppLookAndFeel::getAlertWindowTitleFont() { return parts::font(16.0F, Weight::semi_bold); }
juce::Font AppLookAndFeel::getAlertWindowMessageFont() { return parts::font(14.0F); }
juce::Font AppLookAndFeel::getAlertWindowFont() { return parts::font(); }
int AppLookAndFeel::getAlertWindowButtonHeight() { return 28; }

// ---- Buttons and switches --------------------------------------------------------

juce::Font AppLookAndFeel::getTextButtonFont(juce::TextButton& button, int height)
{
    return parts::font(height < 22 ? look::smallest_text : look::usual_text,
                       style_of(button).bold ? Weight::semi_bold : Weight::regular);
}

void AppLookAndFeel::drawButtonBackground(juce::Graphics& g, juce::Button& button,
                                          const juce::Colour&, bool over, bool down)
{
    const auto style = hovered(style_of(button), over, down);
    const auto shape = shape_of(button, style.outline ? style.line_width : 0.0F);
    if (style.fill) {
        g.setColour(to_juce(*style.fill));
        g.fillPath(shape);
    }
    parts::paint_outline(g, shape, style);
}

void AppLookAndFeel::drawButtonText(juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    g.setFont(getTextButtonFont(button, button.getHeight()));
    g.setColour(to_juce(style_of(button).text.value_or(look::ink)));
    // On two lines, where there is room, rather than squeezed on one.
    const bool two_lines = button.getHeight() >= 30;
    g.drawFittedText(button.getButtonText(), button.getLocalBounds().reduced(3, 1),
                     juce::Justification::centred, two_lines ? 2 : 1, two_lines ? 0.95F : 0.0F);
}

void AppLookAndFeel::drawToggleButton(juce::Graphics& g, juce::ToggleButton& button, bool over,
                                      bool down)
{
    const auto style = look::on_off_switch(button.getToggleState(), button.isEnabled());
    auto area = button.getLocalBounds().toFloat();
    const bool cell = button.getWidth() <= widest_cell;
    const bool named = button.getButtonText().isNotEmpty();
    auto place = !named ? area
                 : cell ? area.removeFromRight(switch_width + 2.0F)
                        : area.removeFromLeft(switch_width + 2.0F);
    place = place.withSizeKeepingCentre(switch_width, switch_height);
    auto shown = style;
    if (over || down) {
        shown.outline = look::ink; // the knob and the fill still say on or off
    }
    parts::paint_switch(g, place, shown);
    if (!named) {
        return;
    }
    if (cell) {
        area.removeFromRight(switch_gap / 2.0F);
        area.removeFromLeft(2.0F);
    } else {
        area.removeFromLeft(switch_gap);
    }
    const bool given = button.isColourSpecified(juce::ToggleButton::textColourId);
    g.setFont(parts::font());
    g.setColour(!button.isEnabled() ? to_juce(look::muted)
                : given             ? button.findColour(juce::ToggleButton::textColourId)
                                    : to_juce(look::ink));
    g.drawFittedText(button.getButtonText(), area.toNearestInt(), juce::Justification::centredLeft, 1);
}

void AppLookAndFeel::changeToggleButtonWidthToFitText(juce::ToggleButton& button)
{
    const float text = parts::width_of(button.getButtonText(), parts::font());
    button.setSize(juce::roundToInt(text + switch_gap + switch_width) + 4, button.getHeight());
}

// ---- Texts and fields -------------------------------------------------------------

void AppLookAndFeel::drawLabel(juce::Graphics& g, juce::Label& label)
{
    const auto area = label.getLocalBounds();
    const bool in_use = label.isEnabled();
    const auto back = label.findColour(juce::Label::backgroundColourId);
    const auto line = label.findColour(juce::Label::outlineColourId);
    if (label.isBeingEdited()) {
        g.setColour(to_juce(look::ink));
        g.fillRoundedRectangle(area.toFloat(), 3.0F);
        return;
    }
    g.setColour(back);
    if (line.isTransparent()) {
        g.fillRect(area);
    } else if (in_use) {
        g.fillRoundedRectangle(area.toFloat(), 3.0F);
        g.setColour(line);
        g.drawRoundedRectangle(area.toFloat().reduced(0.5F), 3.0F, 1.0F);
    } else {
        parts::paint_shape(g, area.toFloat(), look::field_style(look::FieldState::not_in_use));
    }
    const auto text_font = getLabelFont(label);
    const auto text = getLabelBorderSize(label).subtractedFrom(area);
    g.setColour(in_use ? label.findColour(juce::Label::textColourId) : to_juce(look::muted));
    g.setFont(text_font);
    g.drawFittedText(label.getText(), text, label.getJustificationType(),
                     std::max(1, static_cast<int>(static_cast<float>(text.getHeight())
                                                  / text_font.getHeight())),
                     label.getMinimumHorizontalScale());
}

void AppLookAndFeel::fillTextEditorBackground(juce::Graphics& g, int width, int height,
                                              juce::TextEditor& editor)
{
    g.setColour(editor.findColour(juce::TextEditor::backgroundColourId));
    g.fillRect(0, 0, width, height);
}

void AppLookAndFeel::drawTextEditorOutline(juce::Graphics& g, int width, int height,
                                           juce::TextEditor& editor)
{
    if (dynamic_cast<juce::AlertWindow*>(editor.getParentComponent()) != nullptr) {
        return;
    }
    const auto style = look::field_style(editor.isEnabled() ? look::FieldState::shows
                                                            : look::FieldState::not_in_use);
    juce::Path edge;
    edge.addRectangle(juce::Rectangle<int>(width, height).toFloat().reduced(0.5F));
    parts::paint_outline(g, edge, style);
}

void AppLookAndFeel::drawComboBox(juce::Graphics& g, int width, int height, bool, int, int, int,
                                  int, juce::ComboBox& box)
{
    const bool in_use = box.isEnabled();
    const auto style = look::field_style(!in_use                      ? look::FieldState::not_in_use
                                         : ChoiceBox::is_missing(box) ? look::FieldState::missing
                                                                      : look::FieldState::shows);
    parts::paint_shape(g, juce::Rectangle<int>(width, height).toFloat(), style);
    if (style.sign == look::Sign::triangle) {
        parts::paint_warning(g,
                             {static_cast<float>(text_inset), static_cast<float>(height) / 2.0F - 5.0F,
                              10.0F, 10.0F},
                             *style.sign_colour);
    }
    if (in_use) {
        parts::paint_menu_arrow(g,
                                {static_cast<float>(width) - 11.0F, static_cast<float>(height) / 2.0F},
                                look::muted);
    }
}

void AppLookAndFeel::positionComboBoxText(juce::ComboBox& box, juce::Label& label)
{
    const int sign = ChoiceBox::is_missing(box) ? 15 : 0;
    label.setBounds(1 + sign, 1, box.getWidth() - arrow_room - sign, box.getHeight() - 2);
    label.setBorderSize(juce::BorderSize<int>(0, text_inset - 1, 0, 0));
    label.setFont(getComboBoxFont(box));
}

// ---- Sliders ------------------------------------------------------------------------

juce::Label* AppLookAndFeel::createSliderTextBox(juce::Slider& slider)
{
    const std::unique_ptr<juce::Label> standard(LookAndFeel_V4::createSliderTextBox(slider));
    const auto* const own = dynamic_cast<const ValueSlider*>(&slider);
    const float points = own != nullptr ? own->text_points() : look::usual_text;
    std::unique_ptr<SliderTextBox> box;
    if (points > look::usual_text) {
        box = std::make_unique<LargeNumberBox>();
    } else {
        box = std::make_unique<SliderTextBox>();
    }
    box->setJustificationType(standard->getJustificationType());
    box->setKeyboardType(juce::TextInputTarget::decimalKeyboard);
    box->setFont(parts::font(points, points > look::usual_text ? Weight::bold : Weight::semi_bold));
    box->setBorderSize({1, 3, 1, 3});
    standard->copyAllExplicitColoursTo(*box);
    return box.release(); // the slider owns it
}

juce::Slider::SliderLayout AppLookAndFeel::getSliderLayout(juce::Slider& slider)
{
    auto layout = LookAndFeel_V4::getSliderLayout(slider);
    if (slider.getSliderStyle() == juce::Slider::LinearVertical
        && slider.getTextBoxPosition() == juce::Slider::TextBoxAbove) {
        // A fader stands at the left, under its number: beside it is room for a meter.
        constexpr int fader_width = 28;
        layout.textBoxBounds.setX(0);
        layout.sliderBounds.setX(0);
        layout.sliderBounds.setWidth(fader_width);
    } else if (slider.getSliderStyle() == juce::Slider::LinearHorizontal
               && slider.getTextBoxPosition() == juce::Slider::TextBoxAbove) {
        layout.textBoxBounds.setX(0); // and the same for one that lies
    }
    return layout;
}

int AppLookAndFeel::getSliderThumbRadius(juce::Slider&)
{
    return static_cast<int>(parts::handle_width / 2.0F);
}

void AppLookAndFeel::drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height,
                                      float position, float low, float high,
                                      juce::Slider::SliderStyle kind, juce::Slider& slider)
{
    if (slider.isBar()) {
        return; // it is a number alone, which could not be read on a filled bar
    }
    if (slider.isTwoValue() || slider.isThreeValue()) {
        LookAndFeel_V4::drawLinearSlider(g, x, y, width, height, position, low, high, kind, slider);
        return;
    }
    const bool up = slider.isVertical();
    // JUCE leaves out half a handle at both ends, and gives where its middle is.
    const auto travel = juce::Rectangle<int>(x, y, width, height).toFloat();
    const auto value = static_cast<double>(
        up ? (travel.getBottom() - position) / std::max(1.0F, travel.getHeight())
           : (position - travel.getX()) / std::max(1.0F, travel.getWidth()));
    const float half = parts::handle_width / 2.0F;
    parts::SliderPicture picture{.value = value, .vertical = up};
    auto style = look::slider(look::Mark::none, look::Source::note, slider.isEnabled());
    if (const auto* const own = dynamic_cast<const ValueSlider*>(&slider)) {
        const auto& mark = own->mark();
        picture.from = mark.from;
        picture.to = mark.to;
        // A control that a Range sets cannot be moved, and still says where it is.
        style = look::slider(mark.kind, mark.source,
                             slider.isEnabled() || mark.kind != look::Mark::none);
    }
    parts::paint_slider(g, up ? travel.expanded(0.0F, half) : travel.expanded(half, 0.0F), style,
                        picture);
}

// ---- Tabs ---------------------------------------------------------------------------

int AppLookAndFeel::getTabButtonBestWidth(juce::TabBarButton& button, int)
{
    const auto font = parts::font(look::usual_text, Weight::semi_bold);
    return juce::roundToInt(parts::width_of(button.getButtonText(), font)) + 2 * tab_inset;
}

int AppLookAndFeel::getTabButtonOverlap(int) { return 0; }

void AppLookAndFeel::drawTabButton(juce::TabBarButton& button, juce::Graphics& g, bool over,
                                   bool down)
{
    const bool chosen = button.getToggleState();
    const auto style = hovered(look::tab(chosen), over, down);
    const auto area = button.getActiveArea().toFloat().withTrimmedRight(3.0F).reduced(0.5F);
    juce::Path shape;
    shape.addRoundedRectangle(area.getX(), area.getY(), area.getWidth(), area.getHeight(), 4.0F, 4.0F,
                              true, true, false, false);
    if (style.fill) {
        g.setColour(to_juce(*style.fill));
        g.fillPath(shape);
    }
    parts::paint_outline(g, shape, style);
    g.setFont(parts::font(look::usual_text, style.bold ? Weight::semi_bold : Weight::regular));
    g.setColour(to_juce(style.text.value_or(look::ink)));
    g.drawText(button.getButtonText(), area, juce::Justification::centred);
}

void AppLookAndFeel::drawTabAreaBehindFrontButton(juce::TabbedButtonBar&, juce::Graphics& g,
                                                  int width, int height)
{
    g.setColour(to_juce(look::ink));
    g.fillRect(0, height - 2, width, 2);
}

// ---- Menus --------------------------------------------------------------------------

void AppLookAndFeel::drawMenuBarBackground(juce::Graphics& g, int width, int height, bool,
                                           juce::MenuBarComponent&)
{
    g.setColour(to_juce(look::bar));
    g.fillRect(0, 0, width, height);
}

void AppLookAndFeel::layoutFileBrowserComponent(juce::FileBrowserComponent& browser,
                                                juce::DirectoryContentsDisplayComponent* list,
                                                juce::FilePreviewComponent* preview,
                                                juce::ComboBox* path, juce::TextEditor* name,
                                                juce::Button* up)
{
    if (path != nullptr) {
        path->setTitle("Folder");
    }
    if (name != nullptr) {
        name->setTitle("File name");
    }
    LookAndFeel_V4::layoutFileBrowserComponent(browser, list, preview, path, name, up);
}

// ---- The keyboard focus -------------------------------------------------------------

namespace {

// The control that `focused` is, or is a part of; none if it is no control.
juce::Component* control_of(juce::Component* focused)
{
    if (dynamic_cast<juce::TextEditor*>(focused) != nullptr) {
        auto* const label = dynamic_cast<juce::Label*>(focused->getParentComponent());
        if (label == nullptr) {
            return focused;
        }
        auto* const whole = label->getParentComponent();
        const bool a_part = dynamic_cast<juce::Slider*>(whole) != nullptr
                            || dynamic_cast<juce::ComboBox*>(whole) != nullptr;
        return a_part ? whole : label;
    }
    const bool control = dynamic_cast<juce::Button*>(focused) != nullptr
                         || dynamic_cast<juce::Slider*>(focused) != nullptr
                         || dynamic_cast<juce::ComboBox*>(focused) != nullptr;
    if (!control) {
        return nullptr;
    }
    // A setting is marked with its name and its value.
    auto* const cell = dynamic_cast<ControlCell*>(focused->getParentComponent());
    return cell != nullptr && focused == &cell->slider() ? cell : focused;
}

} // namespace

void dress_field(juce::TextEditor& editor, bool typed_in)
{
    const auto style =
        look::field_style(typed_in ? look::FieldState::typed_in : look::FieldState::shows);
    editor.setColour(juce::TextEditor::backgroundColourId, to_juce(style.fill.value_or(look::well)));
    editor.setColour(juce::TextEditor::textColourId, to_juce(style.text.value_or(look::ink)));
    editor.applyColourToAllText(to_juce(style.text.value_or(look::ink)));
}

bool TabButton::keyPressed(const juce::KeyPress& key)
{
    const bool left = key == juce::KeyPress::leftKey;
    if ((!left && key != juce::KeyPress::rightKey) || getParentComponent() == nullptr) {
        return juce::TextButton::keyPressed(key);
    }
    TabButton* next = nullptr;
    for (auto* const each : getParentComponent()->getChildren()) {
        auto* const tab = dynamic_cast<TabButton*>(each);
        if (tab == nullptr || !tab->isVisible() || (left ? tab->getX() >= getX() : tab->getX() <= getX())) {
            continue;
        }
        if (next == nullptr || (left ? tab->getX() > next->getX() : tab->getX() < next->getX())) {
            next = tab;
        }
    }
    if (next != nullptr) {
        next->grabKeyboardFocus();
        next->triggerClick();
    }
    return true;
}

class FocusMark::Line final : public juce::Component {
public:
    Line()
    {
        setInterceptsMouseClicks(false, false);
        setAccessible(false);
    }
    // `around` and what is in sight of it, on the screen; `over` is what it is drawn on.
    void show(juce::Component& over, juce::Rectangle<int> around, juce::Rectangle<int> sight)
    {
        if (getParentComponent() != &over) {
            over.addAndMakeVisible(this);
        }
        if (over.getChildComponent(over.getNumChildComponents() - 1) != this) {
            toFront(false);
        }
        const auto bounds = over.getLocalArea(nullptr, around).expanded(parts::focus_room);
        const auto seen = over.getLocalArea(nullptr, sight) - bounds.getPosition();
        if (bounds != getBounds() || seen != seen_) {
            setBounds(bounds);
            seen_ = seen;
            repaint();
        }
    }
    void paint(juce::Graphics& g) override
    {
        g.reduceClipRegion(seen_);
        parts::paint_focus(g, getLocalBounds().reduced(parts::focus_room).toFloat());
    }

private:
    juce::Rectangle<int> seen_;
};

FocusMark::FocusMark()
{
    juce::Desktop::getInstance().addFocusChangeListener(this);
}

FocusMark::~FocusMark()
{
    juce::Desktop::getInstance().removeFocusChangeListener(this);
}

void FocusMark::globalFocusChanged(juce::Component* focused)
{
    auto* const editor = dynamic_cast<juce::TextEditor*>(focused);
    if (typed_in_ != nullptr && typed_in_ != editor) {
        dress_field(*typed_in_, false);
        typed_in_ = nullptr;
    }
    // The one in a label goes with the typing, and has its colours from the look.
    if (editor != nullptr && !editor->isReadOnly()
        && dynamic_cast<juce::Label*>(editor->getParentComponent()) == nullptr) {
        dress_field(*editor, true);
        typed_in_ = editor;
    }
    // JUCE does not say what the field is for that a label or a slider opens.
    if (editor != nullptr && editor->getTitle().isEmpty()) {
        if (const auto* const label = dynamic_cast<juce::Label*>(editor->getParentComponent())) {
            const auto* const of = label->getParentComponent();
            editor->setTitle(label->getTitle().isNotEmpty() || of == nullptr ? label->getTitle()
                                                                             : of->getTitle());
        }
    }
    auto* const control = control_of(focused);
    control_ = control != nullptr;
    focused_ = control_ ? control : focused != nullptr && !focused->isOnDesktop() ? focused : nullptr;
    if (focused_ == nullptr) {
        stopTimer();
        line_.reset();
        return;
    }
    if (juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::tabKey)) {
        key_mouse::keys_went(); // not a click that brought it here
    }
    follow();
    startTimerHz(30);
}

void FocusMark::timerCallback()
{
    follow();
}

void FocusMark::follow()
{
    if (focused_ == nullptr || !focused_->isShowing() || !(control_ || key_mouse::keys_lead())) {
        line_.reset();
        return;
    }
    const auto* const view = dynamic_cast<const HasFocusWithin*>(focused_.getComponent());
    const auto part = view != nullptr ? view->focus_within() : std::nullopt;
    const auto around = focused_->localAreaToGlobal(part.value_or(focused_->getLocalBounds()));
    // What the window holds, and what of it the parts on the way there let through.
    juce::Component* over = focused_;
    auto sight = around.expanded(parts::focus_room);
    do {
        over = over->getParentComponent();
        // What the control sticks out of cuts it off, and its mark with it.
        if (over != nullptr) {
            const auto bounds = over->getScreenBounds();
            if (!bounds.contains(around) || dynamic_cast<const juce::Viewport*>(over) != nullptr) {
                sight = sight.getIntersection(bounds);
            }
        }
    } while (over != nullptr && !over->isOnDesktop() && over->getParentComponent() != nullptr
             && !over->getParentComponent()->isOnDesktop());
    if (over == nullptr || dynamic_cast<const juce::ResizableWindow*>(over) != nullptr) {
        line_.reset(); // it fills the window
        return;
    }
    if (line_ == nullptr) {
        line_ = std::make_unique<Line>();
    }
    line_->show(*over, around, sight);
}

} // namespace evenflow::app
