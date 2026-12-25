// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/look.hpp>
#include <evenflow/app/meter_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>


// Paints the common parts of the window from the styles of the look
// (evenflow/app/look.hpp), for the look and feel of JUCE's own widgets and for the
// views that paint for themselves.
namespace evenflow::app::parts {

[[nodiscard]] juce::Colour to_juce(engine::Colour colour);
// Laid over what does not play, such as a clip past its end.
[[nodiscard]] juce::Colour dim();

// The window's typeface (UI-60), which comes with Evenflow, at that many points:
// never fewer than look::smallest_text.
enum class Weight { regular, semi_bold, bold };
[[nodiscard]] juce::Font font(float points = look::usual_text, Weight weight = Weight::regular);
// For a report with columns, from the system.
[[nodiscard]] juce::Font fixed_width_font();
[[nodiscard]] juce::Typeface::Ptr typeface(Weight weight);
[[nodiscard]] float width_of(const juce::String& text, const juce::Font& font);

// The sign of automation: a line that rises in a bend.
void paint_bent_line(juce::Graphics& g, juce::Rectangle<float> area, engine::Colour colour);
// The fill and the outline, within `area`.
void paint_shape(juce::Graphics& g, juce::Rectangle<float> area, const look::PartStyle& style,
                 float corner = 3.0F);
void paint_outline(juce::Graphics& g, const juce::Path& path, const look::PartStyle& style);
// The slanted lines of an Offset, which nothing else has (UI-61).
void paint_hatching(juce::Graphics& g, juce::Rectangle<float> area, engine::Colour colour);
void paint_warning(juce::Graphics& g, juce::Rectangle<float> area, engine::Colour colour);
void paint_menu_arrow(juce::Graphics& g, juce::Point<float> centre, engine::Colour colour);
void paint_switch(juce::Graphics& g, juce::Rectangle<float> area, const look::PartStyle& style);

// One line of text that is read from below.
void paint_upwards(juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area,
                   const juce::Font& font, juce::Justification justification);

// A slider along `area`, or up it: its values as parts of its travel, 0 to 1.
struct SliderPicture {
    double value = 0.0;
    double from = 0.0; // what the mark spans
    double to = 0.0;
    bool vertical = false;
};
inline constexpr float handle_width = 8.0F; // along the travel
void paint_slider(juce::Graphics& g, juce::Rectangle<float> area, const look::SliderStyle& style,
                  const SliderPicture& picture);

// Two channels up `area`, or along it, with the clip light at the loud end.
void paint_meter(juce::Graphics& g, juce::Rectangle<float> area, const MeterModel::View& view,
                 bool vertical);

// The yellow line of the keyboard focus around `part`, apart from it by a dark
// gap (UI-63). It takes focus_room on every side.
inline constexpr int focus_room = 5;
void paint_focus(juce::Graphics& g, juce::Rectangle<float> part);

} // namespace evenflow::app::parts
