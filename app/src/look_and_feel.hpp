// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <optional>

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

    // Names the fields of JUCE's own file chooser, for screen readers.
    void layoutFileBrowserComponent(juce::FileBrowserComponent& browser,
                                    juce::DirectoryContentsDisplayComponent* list,
                                    juce::FilePreviewComponent* preview, juce::ComboBox* path,
                                    juce::TextEditor* name, juce::Button* up) override;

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
// it. The left and right arrows go to the next one and choose it (UI-64).
class TabButton final : public juce::TextButton {
public:
    using juce::TextButton::TextButton;
    bool keyPressed(const juce::KeyPress& key) override;
};

// A field is light while it is typed in, so that it is not taken for one that only
// shows its value.
void dress_field(juce::TextEditor& editor, bool typed_in);

// Shows where the keys go (UI-63): draws the yellow line around whichever of the
// app's controls has the keyboard focus. In a view that paints its parts itself
// (HasFocusWithin) it is around the part the keys are on. Around a view it is there only once
// keys were used: with the mouse one sees where one clicks.
class FocusMark final : private juce::FocusChangeListener, private juce::Timer {
public:
    FocusMark();
    ~FocusMark() override;
    FocusMark(const FocusMark&) = delete;
    FocusMark& operator=(const FocusMark&) = delete;
    FocusMark(FocusMark&&) = delete;
    FocusMark& operator=(FocusMark&&) = delete;

private:
    void globalFocusChanged(juce::Component* focused) override;
    void timerCallback() override;

    // Draws it where it belongs now: what is marked can move, and be scrolled out of sight.
    void follow();

    // The line, over everything in the window: in the parent of what it is around, that
    // would cut it off.
    class Line;
    std::unique_ptr<Line> line_;
    juce::Component::SafePointer<juce::Component> focused_; // what it is around, or a part of it
    bool control_ = false; // and not a view
    juce::Component::SafePointer<juce::TextEditor> typed_in_;
};

} // namespace evenflow::app
