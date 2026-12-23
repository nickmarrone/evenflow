// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "typing.hpp"
#include "value_slider.hpp"

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/next_action.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace evenflow::app {

// The controls for a Next Action (NEXT-1): whether it is on, its two choices with the
// chance of the first, and when it is due, in three rows, or in four where it is narrow. It says what the user made of it and otherwise
// shows what it is told.
class NextActionEditor final : public juce::Component {
public:
    static constexpr int wide_rows = 3;
    static constexpr int narrow_rows = 4;
    void set_narrow(bool narrow);

    // Called with the whole of it as changed, during a drag with the drag's gesture.
    using Apply = std::function<void(const engine::NextAction&, Gesture)>;

    NextActionEditor();

    // Shows `action`, whose lengths are in bars of `signature`. A change goes to `apply`, one
    // that began before to that of the time it began, so that it cannot reach another clip.
    // Without a length of its own it is due after `default_bars`.
    void show(const engine::NextAction& action, const engine::TimeSignature& signature,
              int default_bars,
              std::vector<GridModel::NextChoiceItem> items, Apply apply);

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void show_state();
    void change(const std::function<void(engine::NextAction&)>& how, Gesture gesture = {});
    void show_choice(ChoiceBox& box, const engine::NextAction::Choice& choice);
    [[nodiscard]] engine::NextAction::Choice chosen(const ChoiceBox& box,
                                                    const engine::NextAction::Choice& before) const;

    bool narrow_ = false;
    engine::NextAction action_;
    engine::TimeSignature signature_{};
    int default_bars_ = 1;
    std::vector<GridModel::NextChoiceItem> items_;
    Apply apply_;
    Apply typed_apply_; // of when the text began to be typed

    juce::ToggleButton on_{"Next Action"};
    ChoiceBox a_;
    ValueSlider chance_;
    ChoiceBox b_;
    ChoiceBox time_;
    TypingLabel times_;
    TypingLabel length_;
};

} // namespace evenflow::app
