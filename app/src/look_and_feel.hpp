// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

namespace evenflow::app {

// The approved look on JUCE's own widgets: its colours, its typeface, and the
// buttons, switches, fields, sliders and tabs of evenflow/app/look.hpp. The app's
// default look and feel.
//
// A button takes a colour of its own only where the colour is what it shows, such
// as a clip's; its text is then dark or light by that colour (UI-62).
class AppLookAndFeel final : public juce::LookAndFeel_V4 {
public:
    AppLookAndFeel();

    juce::Typeface::Ptr getTypefaceForFont(const juce::Font& font) override;

    juce::Font getTextButtonFont(juce::TextButton& button, int height) override;
    void drawButtonBackground(juce::Graphics& g, juce::Button& button, const juce::Colour& back,
                              bool over, bool down) override;
    void drawButtonText(juce::Graphics& g, juce::TextButton& button, bool over, bool down) override;
    void drawToggleButton(juce::Graphics& g, juce::ToggleButton& button, bool over,
                          bool down) override;
    void changeToggleButtonWidthToFitText(juce::ToggleButton& button) override;

    void drawLabel(juce::Graphics& g, juce::Label& label) override;
    juce::Font getLabelFont(juce::Label& label) override;

    void fillTextEditorBackground(juce::Graphics& g, int width, int height,
                                  juce::TextEditor& editor) override;
    void drawTextEditorOutline(juce::Graphics& g, int width, int height,
                               juce::TextEditor& editor) override;

    void drawComboBox(juce::Graphics& g, int width, int height, bool down, int button_x,
                      int button_y, int button_width, int button_height,
                      juce::ComboBox& box) override;
    juce::Font getComboBoxFont(juce::ComboBox& box) override;
    void positionComboBoxText(juce::ComboBox& box, juce::Label& label) override;

    juce::Label* createSliderTextBox(juce::Slider& slider) override;
    juce::Slider::SliderLayout getSliderLayout(juce::Slider& slider) override;
    int getSliderThumbRadius(juce::Slider& slider) override;
    void drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height, float position,
                          float low, float high, juce::Slider::SliderStyle style,
                          juce::Slider& slider) override;
    juce::Font getSliderPopupFont(juce::Slider& slider) override;

    int getTabButtonBestWidth(juce::TabBarButton& button, int depth) override;
    int getTabButtonOverlap(int depth) override;
    void drawTabButton(juce::TabBarButton& button, juce::Graphics& g, bool over,
                       bool down) override;
    void drawTabAreaBehindFrontButton(juce::TabbedButtonBar& bar, juce::Graphics& g, int width,
                                      int height) override;

    juce::Font getPopupMenuFont() override;
    void drawPopupMenuSectionHeader(juce::Graphics& g, const juce::Rectangle<int>& area,
                                    const juce::String& name) override;
    juce::Font getMenuBarFont(juce::MenuBarComponent& bar, int item,
                              const juce::String& text) override;
    int getMenuBarItemWidth(juce::MenuBarComponent& bar, int item, const juce::String& name) override;
    void drawMenuBarBackground(juce::Graphics& g, int width, int height, bool over,
                               juce::MenuBarComponent& bar) override;
    juce::Font getAlertWindowTitleFont() override;
    juce::Font getAlertWindowMessageFont() override;
    juce::Font getAlertWindowFont() override;
    int getAlertWindowButtonHeight() override;
};

// A button of a row of tabs: one of them is chosen, and is joined to what is under
// it.
class TabButton final : public juce::TextButton {
public:
    using juce::TextButton::TextButton;
};

// A field is light while it is typed in, so that it is not taken for one that only
// shows its value.
void dress_field(juce::TextEditor& editor, bool typed_in);

// Shows where the keys go (UI-63): draws the yellow line around whichever of the
// app's controls has the keyboard focus. A view that has the focus itself and moves
// a selection inside it is not marked.
class FocusMark final : private juce::FocusChangeListener {
public:
    FocusMark();
    ~FocusMark() override;
    FocusMark(const FocusMark&) = delete;
    FocusMark& operator=(const FocusMark&) = delete;
    FocusMark(FocusMark&&) = delete;
    FocusMark& operator=(FocusMark&&) = delete;

private:
    void globalFocusChanged(juce::Component* focused) override;

    std::unique_ptr<juce::FocusOutline> outline_;
    juce::Component::SafePointer<juce::TextEditor> typed_in_;
};

} // namespace evenflow::app
