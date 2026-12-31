// SPDX-License-Identifier: AGPL-3.0-or-later

#include "level_controls.hpp"
#include "parts.hpp"

#include <evenflow/app/look.hpp>

namespace evenflow::app {

namespace {

constexpr int number_height = 24; // the volume's, over its fader
constexpr int meter_width = 16;   // beside a fader that stands

} // namespace

void LevelControls::SoloButton::set_safe(bool safe)
{
    if (safe != safe_) {
        safe_ = safe;
        repaint();
    }
}

void LevelControls::SoloButton::paintButton(juce::Graphics& g, bool over, bool down)
{
    juce::TextButton::paintButton(g, over, down);
    if (safe_) {
        g.setColour(parts::to_juce(getToggleState() ? look::ink_on_light : look::ink));
        g.fillRect(getWidth() / 2 - 7, getHeight() - 5, 14, 2);
    }
}

LevelControls::LevelControls(bool sideways)
    : volume(MixerModel::volume_control()), sideways_(sideways)
{
    volume.setSliderStyle(sideways ? juce::Slider::LinearHorizontal : juce::Slider::LinearVertical);
    volume.setTextBoxStyle(juce::Slider::TextBoxAbove, false, sideways ? number_width() : 200,
                           number_height);
    volume.set_text_points(sideways ? 14.0F : 15.0F);
    volume.set_tells_now(true);
    volume.setTooltip("Volume (double-click to reset to 0 dB)");
    // The wheel scrolls the tracks, and this comes under the pointer as it does.
    volume.setScrollWheelEnabled(false);
    mute.setTooltip("Silences this track");
    // Space plays and stops the Transport even after a click on these.
    mute.setMouseClickGrabsKeyboardFocus(false);
    solo.setMouseClickGrabsKeyboardFocus(false);
    volume_modulation.map.setTooltip("Modulates this volume with the CV picked");
    map_mute.setTooltip("Modulates this mute with the CV picked");
    map_mute.set_small(true); // the button is narrow
    mute_tag.set_small(true);
}

void LevelControls::work(engine::TrackId track, const Uses& uses)
{
    MixerModel& model = uses.model;
    ModulationModel& modulation = uses.modulation;
    const auto position = [&model, track] { return model.track_position(track); };
    const auto say = [told = uses.told](const std::string& refusal) {
        if (!refusal.empty()) {
            told(refusal);
        }
    };
    volume.onValueChange = [this, &model, position, say] {
        if (const auto at = position()) {
            say(model.set_volume_db(*at, MixerModel::volume_from_control(volume.getValue()),
                                    volume.gesture()));
        }
    };
    mute.onClick = [&model, position, say] {
        if (const auto at = position()) {
            const MixerModel::StripView now = model.strip(*at);
            say(model.set_mute(*at, now.mute_modulation.shown(now.mute ? 1.0 : 0.0) < 0.5));
        }
    };
    solo.onClick = [&model, position, soloed = uses.soloed] {
        if (const auto at = position()) {
            const auto held = juce::ModifierKeys::currentModifiers;
            if (held.isCommandDown() && model.strip(*at).solo_safe) {
                model.toggle_solo_safe(*at);
            } else {
                model.toggle_solo(*at, held.isShiftDown());
            }
            soloed();
        }
    };
    arm.onClick = [&inputs = uses.inputs, track, say, changed = uses.soloed] {
        say(inputs.click(track, juce::ModifierKeys::currentModifiers.isCommandDown()));
        changed();
    };
    input_level.on_clear_clip = [&inputs = uses.inputs, track] { inputs.clear_clip(track); };
    meter.on_clear_clip = [&model, position] {
        if (const auto at = position()) {
            model.reset_clip(*at);
        }
    };
    volume_modulation.map.onClick = [&modulation, track, told = uses.told] {
        told(modulation.click_track_volume(track));
    };
    map_mute.onClick = [&modulation, track, told = uses.told] {
        told(modulation.click_track_mute(track));
    };
}

void LevelControls::add_to(juce::Component& home)
{
    home.addAndMakeVisible(volume);
    home.addAndMakeVisible(meter); // over the empty side of the fader or of its number
    home.addAndMakeVisible(mute);
    home.addAndMakeVisible(solo);
    home.addChildComponent(arm);
    home.addChildComponent(input_level);
    home.addChildComponent(volume_modulation.tag);
    home.addChildComponent(mute_tag);
    home.addChildComponent(volume_modulation.map);
    home.addChildComponent(map_mute);
}

void LevelControls::set_large(bool large)
{
    if (large != large_) {
        large_ = large;
        volume.set_text_points(large ? 18.0F : 14.0F);
    }
}

void LevelControls::name(const juce::String& track)
{
    meter.setTitle(track + " level");
    volume.setTitle(track + " volume");
    mute.setTitle(track + " mute");
    solo.setTitle(track + " solo");
    arm.setTitle(track + " arm");
    input_level.setTitle(track + " input level");
    volume_modulation.map.setTitle("Map " + track + " volume");
    map_mute.setTitle("Map " + track + " mute");
}

bool LevelControls::show(const MixerModel::StripView& view, const MeterModel::View& level,
                         const InputModel::View& input, bool mapping)
{
    arm.setVisible(input.arm != InputModel::Arm::none);
    arm.show(input.arm);
    const bool came = input_level.show(input);
    meter.show(level);
    const bool moved = show_volume(view.volume_db, view.volume_modulation, mapping);
    show_solo(view);
    map_mute.set_destination(view.mute_modulation.destination);
    map_mute.offer(mapping);
    const ControlModulation& muting = view.mute_modulation;
    const bool tagged = show_mute(muting, muting.now ? *muting.now >= 0.5 : view.mute);
    return moved || tagged || came;
}

bool LevelControls::show_volume(double volume_db, const ControlModulation& modulation,
                                bool mapping)
{
    const ControlModulation moved =
        modulation.in_units([](double db) { return MixerModel::control_from_volume(db); });
    volume.follow(moved.shown(MixerModel::control_from_volume(volume_db)));
    return volume_modulation.show(
        volume, moved, [this](double db) { return volume.getTextFromValue(db); }, mapping);
}

bool LevelControls::show_mute(const ControlModulation& modulation, bool muted)
{
    mute.setToggleState(muted, juce::dontSendNotification);
    const auto tint = modulation.driven      ? parts::to_juce(look::well)
                      : modulation.modulated ? parts::to_juce(look::mix(look::field, look::meter, 0.4))
                                             : mute.getLookAndFeel().findColour(
                                                   juce::TextButton::buttonColourId);
    mute.setColour(juce::TextButton::buttonColourId, tint);
    mute.set_destination(modulation.destination);
    return mute_tag.show(modulation);
}

void LevelControls::show_solo(const MixerModel::StripView& view)
{
    solo.setToggleState(view.solo, juce::dontSendNotification);
    const bool safe = view.solo_safe.value_or(false);
    solo.set_safe(safe);
    const juce::String tip = "Plays only this track; Shift-click adds to the tracks soloed";
    solo.setTooltip(
        view.solo_safe ? juce::String(safe ? "Solo safe. " : "") + tip + ". Ctrl-click (Cmd on a Mac) keeps this Return heard whatever is "
                               "soloed"
                       : tip);
}

void LevelControls::place_level(juce::Rectangle<int> area)
{
    volume.setBounds(area);
    volume_modulation.map.setBounds(area);
    auto over = area.withHeight(sideways_ ? area.getHeight() / 2 : number_height);
    // The tag is beside the number, over the meter.
    const int tag = volume_modulation.tag.isVisible() ? volume_modulation.tag.wanted_width() : 0;
    const int number = sideways_ ? number_width() : area.getWidth() - tag;
    if (volume.getTextBoxWidth() != number || volume.getTextBoxHeight() != over.getHeight()) {
        volume.setTextBoxStyle(juce::Slider::TextBoxAbove, false, number, over.getHeight());
    }
    volume_modulation.tag.setBounds(over.withHeight(std::min(over.getHeight(), number_height))
                                        .removeFromRight(tag));
    if (sideways_) {
        over.removeFromLeft(number_width());
        over.removeFromRight(tag);
        meter.setBounds(over.withSizeKeepingCentre(over.getWidth(), 12));
    } else {
        meter.setBounds(area.withTrimmedTop(number_height + 1).removeFromRight(meter_width));
    }
}

void LevelControls::place_buttons(juce::Rectangle<int> mute_area, juce::Rectangle<int> solo_area,
                                  juce::Rectangle<int> arm_area, juce::Rectangle<int> input_area)
{
    arm.setBounds(arm_area);
    input_level.setBounds(!input_area.isEmpty()
                              ? input_area
                              : meter.getBounds()
                                    .translated(-InputLevel::width - 4, 0)
                                    .withWidth(InputLevel::width)
                                    .withTrimmedTop(14));
    map_mute.setBounds(mute_area);
    if (mute_tag.isVisible()) {
        mute_tag.setBounds(mute_area.removeFromRight(mute_tag.wanted_width()));
    }
    mute.setBounds(mute_area);
    solo.setBounds(solo_area);
}

} // namespace evenflow::app
