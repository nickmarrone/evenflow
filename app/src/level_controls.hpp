// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "arm_button.hpp"
#include "meter_bar.hpp"
#include "modulated_control.hpp"
#include "value_slider.hpp"

#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/modulation_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string>

namespace evenflow::app {

// The volume, meter, Mute and Solo of a track, in its strip under the Grid and at the head
// of its row in the Timeline (UI-121), with what modulation shows on them (MOD-6) and the
// buttons that map a picked Source to them (MOD-10). Whoever has them lays them out.
struct LevelControls {
    // `sideways`: the fader lies, as in a row, and is not upright.
    explicit LevelControls(bool sideways = false);

    class SoloButton final : public juce::TextButton {
    public:
        SoloButton() : juce::TextButton("S") {}
        void set_safe(bool safe);
        void paintButton(juce::Graphics& g, bool over, bool down) override;

    private:
        bool safe_ = false;
    };

    ValueSlider volume;
    WithControlMenu<juce::TextButton> mute{"M"};
    SoloButton solo;
    MeterBar meter;
    ArmButton arm;          // of a track that can be armed (UI-140)
    InputLevel input_level; // what comes in there (UI-141)
    ModulatedControl volume_modulation{"Map volume"};
    MapButton map_mute{"Map mute"};
    SourceTag mute_tag;

    struct Uses {
        MixerModel& model;
        InputModel& inputs;
        ModulationModel& modulation;
        std::function<void(const std::string&)> told; // why nothing happened, or nothing
        std::function<void()> soloed;                 // the others' buttons change too
    };
    // Works the track from here on, whatever its position becomes, and does nothing once it
    // has gone. The models must outlive this.
    void work(engine::TrackId track, const Uses& uses);
    void add_to(juce::Component& home);
    // In Perform, for a fader that lies.
    void set_large(bool large);
    // Several stand side by side: what a screen reader says of one must name its track.
    void name(const juce::String& track);
    // Shows the track's state. True when a tag came, went or has another width, so that
    // these have to be laid out again.
    bool show(const MixerModel::StripView& view, const MeterModel::View& level,
              const InputModel::View& input, bool mapping);
    // The same of its volume alone, as Main's.
    bool show_volume(double volume_db, const ControlModulation& modulation, bool mapping);
    // The number over the fader and the meter that `area` has room for beside them.
    void place_level(juce::Rectangle<int> area);
    // With the level of the input at `input_area`, or in a strip beside the meter.
    void place_buttons(juce::Rectangle<int> mute_area, juce::Rectangle<int> solo_area,
                       juce::Rectangle<int> arm_area, juce::Rectangle<int> input_area = {});

private:
    bool show_mute(const ControlModulation& modulation, bool muted);
    void show_solo(const MixerModel::StripView& view);

    [[nodiscard]] int number_width() const { return large_ ? 48 : 40; }

    bool sideways_ = false;
    bool large_ = false;
};

} // namespace evenflow::app
