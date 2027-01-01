// SPDX-License-Identifier: AGPL-3.0-or-later

#include "midi_effect_pictures.hpp"

#include "parts.hpp"

#include <evenflow/app/look.hpp>
#include <evenflow/app/pitch_names.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <utility>

namespace evenflow::app {

namespace {

using A = engine::ArpeggiatorSetting;

constexpr int keys_shown = 24;
constexpr int whites_shown = 14;

bool is_black(int pitch)
{
    const int in_octave = pitch % 12;
    return in_octave == 1 || in_octave == 3 || in_octave == 6 || in_octave == 8 || in_octave == 10;
}
// White keys below it in its octave.
int whites_below(int pitch)
{
    int count = 0;
    for (int below = pitch - pitch % 12; below < pitch; ++below) {
        count += is_black(below) ? 0 : 1;
    }
    return count;
}

// The key a pitch is shown on: beyond the two octaves the same one in the nearer of them.
int key_of(int pitch, int from)
{
    const int above = pitch - from;
    return above < 0 ? pitch % 12 : above >= keys_shown ? 12 + pitch % 12 : above;
}

juce::String names_of(const ChainModel::MidiNotesView::Pitches& pitches)
{
    juce::StringArray names;
    for (std::size_t pitch = 0; pitch < pitches.size(); ++pitch) {
        if (pitches[pitch]) {
            names.add(juce::String(pitch_name(static_cast<int>(pitch))));
        }
    }
    return names.isEmpty() ? juce::String("none") : names.joinIntoString(" ");
}

} // namespace

// ---- NoteKeysPicture ----------------------------------------------------------

void NoteKeysPicture::show(const ChainModel::MidiNotesView& notes)
{
    if (notes == notes_) {
        return;
    }
    notes_ = notes;
    // The octaves stay while they have all that sounds.
    const auto all = notes.in | notes.out;
    int lowest = -1;
    int highest = -1;
    for (std::size_t pitch = 0; pitch < all.size(); ++pitch) {
        if (all[pitch]) {
            lowest = lowest < 0 ? static_cast<int>(pitch) : lowest;
            highest = static_cast<int>(pitch);
        }
    }
    if (lowest >= 0 && (lowest < from_ || highest >= from_ + keys_shown)) {
        from_ = std::min(lowest - lowest % 12, 108);
    }
    repaint();
}

void NoteKeysPicture::paint(juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    const float wide = area.getWidth() / whites_shown;
    g.setColour(parts::to_juce(look::ink));
    g.fillRoundedRectangle(area, 2.0F);
    g.setColour(parts::to_juce(look::line));
    for (int n = 1; n < whites_shown; ++n) {
        g.drawVerticalLine(juce::roundToInt(wide * static_cast<float>(n)), 0.0F, area.getHeight());
    }
    const auto across = [wide](int key) {
        const float white = static_cast<float>(key / 12 * 7 + whites_below(key));
        return is_black(key) ? wide * white : wide * (white + 0.5F);
    };
    g.setColour(parts::to_juce(look::ink_on_light));
    for (int key = 0; key < keys_shown; ++key) {
        if (is_black(key)) {
            g.fillRect(across(key) - wide * 0.32F, 0.0F, wide * 0.64F, area.getHeight() * 0.6F);
        }
    }
    const float disc = std::min(10.0F, wide * 0.6F);
    const auto place = [&](std::size_t pitch) {
        const int key = key_of(static_cast<int>(pitch), from_);
        const float bottom = is_black(key) ? area.getHeight() * 0.6F : area.getHeight();
        return juce::Point<float>{across(key), bottom - disc / 2.0F - 4.0F};
    };
    const auto colour_on = [&](std::size_t pitch) {
        return parts::to_juce(is_black(static_cast<int>(pitch)) ? look::ink : look::ink_on_light);
    };
    for (std::size_t pitch = 0; pitch < notes_.out.size(); ++pitch) {
        const auto spot = juce::Rectangle<float>(disc, disc).withCentre(place(pitch));
        g.setColour(colour_on(pitch));
        if (notes_.out[pitch]) {
            g.fillEllipse(spot);
        }
        if (notes_.in[pitch]) { // over the disc, if there is one
            g.drawEllipse(spot.translated(0.0F, notes_.out[pitch] ? -disc - 3.0F : 0.0F), 2.0F);
        }
    }
}

std::vector<PaintedPart> NoteKeysPicture::painted_parts() const
{
    return {{.role = "text",
             .name = "Shown",
             .value = "In: " + names_of(notes_.in) + ". Out: " + names_of(notes_.out),
             .bounds = getLocalBounds()}};
}

// ---- PatternPicture -----------------------------------------------------------

namespace {

constexpr int octave_height = 16; // for its number, under the steps
constexpr int above = 8;

} // namespace

PatternPicture::PatternPicture()
{
    setMouseClickGrabsKeyboardFocus(false);
    setWantsKeyboardFocus(true);
    setTooltip("Click a step to switch it, drag it up or down for its velocity, right-click it "
               "for its octave and a tie");
}

void PatternPicture::show(std::vector<Step> steps, std::optional<std::size_t> now, bool used)
{
    if (steps == steps_ && now == now_ && used == used_) {
        return;
    }
    steps_ = std::move(steps);
    now_ = now;
    used_ = used;
    repaint();
}

juce::Rectangle<int> PatternPicture::area_of(std::size_t step) const
{
    const auto count = static_cast<int>(std::max<std::size_t>(1, steps_.size()));
    const int left = getWidth() * static_cast<int>(step) / count;
    const int right = getWidth() * (static_cast<int>(step) + 1) / count;
    return {left, 0, right - left, getHeight()};
}

int PatternPicture::bar_height(const Step& step) const
{
    return std::max(2, (getHeight() - octave_height - above) * step.velocity / 200);
}

void PatternPicture::paint(juce::Graphics& g)
{
    g.setColour(parts::to_juce(look::well));
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 2.0F);
    const int floor = getHeight() - octave_height;
    for (std::size_t n = 0; n < steps_.size(); ++n) {
        const Step& step = steps_[n];
        const auto area = area_of(n);
        if (n % 4 == 0 && n > 0) {
            g.setColour(parts::to_juce(look::line));
            g.fillRect(area.withWidth(1));
        }
        const bool plays = now_ == n && used_;
        auto bar = area.reduced(2, 0);
        if (step.tie && n > 0) { // on from the one before
            const Step& before = steps_[n - 1];
            bar = bar.withLeft(area.getX() - 2);
            const int height = bar_height(before) / 2;
            g.setColour(parts::to_juce(plays ? look::live : used_ ? look::ink : look::muted));
            g.fillRect(bar.withTop(floor - height).withHeight(height));
        } else if (step.on) {
            const int height = bar_height(step);
            g.setColour(parts::to_juce(plays ? look::live : used_ ? look::ink : look::muted));
            g.fillRect(bar.withTop(floor - height).withHeight(height));
        } else {
            g.setColour(parts::to_juce(plays ? look::live : look::muted));
            g.fillRect(bar.withTop(floor - 2).withHeight(2));
        }
        if (step.octave != 0 && !step.tie) {
            g.setColour(parts::to_juce(used_ ? look::ink : look::muted));
            g.setFont(parts::font(look::smallest_text, parts::Weight::semi_bold));
            g.drawText((step.octave > 0 ? "+" : "-") + juce::String(std::abs(step.octave)),
                       area.withTop(floor), juce::Justification::centred, false);
        }
    }
}

std::vector<PaintedPart> PatternPicture::painted_parts() const
{
    std::vector<PaintedPart> all;
    for (std::size_t n = 0; n < steps_.size(); ++n) {
        const Step& step = steps_[n];
        juce::String value = step.tie ? juce::String("tied")
                             : step.on ? juce::String(step.velocity) + "%"
                                       : juce::String("off");
        if (step.octave != 0 && !step.tie) {
            value << ", octave " << (step.octave > 0 ? "+" : "-") << std::abs(step.octave);
        }
        all.push_back({.role = "step",
                       .name = "Step " + juce::String(n + 1),
                       .value = value,
                       .bounds = area_of(n),
                       .selected = now_ == n && used_,
                       .on = step.on});
    }
    return all;
}

void PatternPicture::change(std::size_t step, std::size_t value, double to, Gesture gesture)
{
    if (on_change) {
        on_change(A::of_step(step, value), to, gesture);
    }
}

void PatternPicture::mouseDown(const juce::MouseEvent& event)
{
    pressed_.reset();
    for (std::size_t n = 0; n < steps_.size(); ++n) {
        if (area_of(n).contains(event.getPosition())) {
            pressed_ = n;
        }
    }
    if (!pressed_) {
        return;
    }
    grabKeyboardFocus();
    keys_.to(painted_parts().at(*pressed_)); // go on from there
    if (event.mods.isPopupMenu()) {
        show_menu(*std::exchange(pressed_, std::nullopt));
        return;
    }
    velocity_pressed_ = steps_[*pressed_].velocity;
    dragged_ = false;
    gesture_ = Gesture::start();
}

void PatternPicture::mouseDrag(const juce::MouseEvent& event)
{
    const int up = -event.getDistanceFromDragStartY();
    if (!pressed_ || (!dragged_ && std::abs(up) < 3)) {
        return;
    }
    dragged_ = true;
    const int height = std::max(1, getHeight() - octave_height - above);
    change(*pressed_, A::step_velocity,
           std::clamp(velocity_pressed_ + 200 * up / height, 1, 200), gesture_);
}

void PatternPicture::mouseUp(const juce::MouseEvent&)
{
    if (const auto step = std::exchange(pressed_, std::nullopt);
        step && !dragged_ && *step < steps_.size()) {
        change(*step, A::step_on, steps_[*step].on ? 0.0 : 1.0);
    }
}

void PatternPicture::show_menu(std::size_t step)
{
    const Step now = steps_[step];
    const auto add = [this, step](juce::PopupMenu& menu, const juce::String& name, bool ticked,
                                  std::size_t value, double to) {
        menu.addItem(name, true, ticked,
                     [self = juce::Component::SafePointer<PatternPicture>(this), step, value, to] {
                         if (self != nullptr) {
                             self->change(step, value, to);
                         }
                     });
    };
    juce::PopupMenu menu;
    add(menu, "Plays", now.on, A::step_on, now.on ? 0.0 : 1.0);
    add(menu, "Tie to the one before", now.tie, A::step_tie, now.tie ? 0.0 : 1.0);
    juce::PopupMenu octaves;
    for (int octave = 3; octave >= -3; --octave) {
        add(octaves,
            octave == 0 ? juce::String("As it is")
                        : juce::String(std::abs(octave)) + (octave > 0 ? " up" : " down"),
            now.octave == octave, A::step_octave, octave);
    }
    menu.addSubMenu("Octave", octaves);
    juce::PopupMenu velocities;
    for (const int percent : {25, 50, 75, 100, 125, 150, 200}) {
        add(velocities, juce::String(percent) + "%", now.velocity == percent, A::step_velocity,
            percent);
    }
    menu.addSubMenu("Velocity", velocities);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(
        localAreaToGlobal(area_of(step))));
}

} // namespace evenflow::app
