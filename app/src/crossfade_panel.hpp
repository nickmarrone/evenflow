// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "modulated_control.hpp"
#include "value_slider.hpp"

#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/modulation_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string>

namespace evenflow::app {

// The panel over the strips of the Returns and Main (UI-160): Main's crossfader, from A at the
// left to B at the right (XFD-1), and once there is a cue output its volume and its Mix
// (CUE-3). The menu of the crossfader has its curve too (XFD-2).
//
// The models must outlive it.
class CrossfadePanel final : public juce::Component {
public:
    CrossfadePanel(MixerModel& model, ModulationModel& modulation);

    // Shows what the models have now: for the Grid's timer.
    void show_state();
    void show_large(bool large);
    [[nodiscard]] int wanted_height() const;
    // Told why a click did nothing, or nothing.
    std::function<void(const std::string&)> on_message;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    // It follows the pointer, all the way across.
    class Fader final : public ValueSlider {
    public:
        explicit Fader(MixerModel& model);
        void paint(juce::Graphics& g) override;
        void resized() override;
        bool large = false;

    private:
        void add_own_items(juce::PopupMenu& menu) override;
        MixerModel& model_;
    };

    MixerModel& model_;
    ModulationModel& modulation_;
    Fader fader_;
    ModulatedControl modulated_{"Map crossfader"};
    juce::Label volume_name_;
    ValueSlider volume_;
    juce::Label mix_name_;
    ValueSlider mix_;
    bool large_ = false;
    bool cue_ = false;
};

} // namespace evenflow::app
