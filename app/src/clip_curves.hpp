// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "curve_view.hpp"
#include "named_row.hpp"
#include "painted_parts.hpp"

#include <evenflow/app/clip_curves_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// A curve of the selected clip (UI-129): over it a choice of which, the ways to have another,
// and how long it is; under that its points, which are edited as those of a Lane (CLA-3). Under
// notes a switch says what is below them: velocities, which the note editor shows itself, a
// controller, or such a curve (UI-150). Or,
// for the Source tab, only the curve of one Clip Modulation Source.
class ClipCurves final : public juce::Component, public PaintsParts {
public:
    static constexpr int row_height = 30;
    static constexpr int least_curve = 44;

    // How the time of the clip lies over the curve, where it shares it with a picture of the
    // clip; else what the clip plays has the whole width.
    struct Scale {
        std::function<double(double)> x_of;    // from a tick of the curve to points
        std::function<double(double)> tick_at; // and back
        std::optional<engine::Tick> step{};    // of a grid there; none for one that fits
        bool snaps = true;
        std::function<void(int)> go_along{};
    };

    ClipCurves(ClipCurvesModel& model, std::function<std::optional<Scale>()> scale,
               std::optional<engine::ModulatorId> source = std::nullopt);

    // For the Source tab: whose curve it is.
    void set_source(engine::ModulatorId source);
    // As the model has it now.
    void refresh();
    // Whether there is a curve to give room to.
    [[nodiscard]] bool shows_curve() const { return view_.chosen.has_value(); }
    // Whether the bars of the notes have that room instead: their velocities or chances.
    [[nodiscard]] bool shows_bars() const
    {
        return view_.below == ClipCurvesModel::Below::velocities || shows_chances();
    }
    [[nodiscard]] bool shows_chances() const
    {
        return view_.below == ClipCurvesModel::Below::chances;
    }
    // Where the curve begins, from the left; the row above it has all of the width.
    void set_curve_left(int left);

    // Told what an edit said.
    std::function<void(std::string)> on_message;
    // The curve came or went.
    std::function<void()> on_layout;

    void paint(juce::Graphics& g) override;
    void resized() override;
    std::vector<PaintedPart> painted_parts() const override;

private:
    using Tick = engine::Tick;

    [[nodiscard]] double x_of(double tick) const;
    [[nodiscard]] double tick_at(double x) const;
    // The finest of the clip's units that has so many points.
    [[nodiscard]] Tick unit(double points) const;
    [[nodiscard]] Tick step() const;
    [[nodiscard]] std::vector<timeline_layout::Mark> marks() const;
    [[nodiscard]] const ClipCurvesModel::Item* item() const;
    void offer_curves();
    void offer_parameters();
    void offer_lengths();
    [[nodiscard]] bool shows_note() const { return view_.below == ClipCurvesModel::Below::note; }
    [[nodiscard]] bool shows_bends() const;
    void done(std::string message);

    ClipCurvesModel& model_;
    std::function<std::optional<Scale>()> find_scale_;
    std::optional<engine::ModulatorId> source_;
    [[nodiscard]] bool shows_controller() const
    {
        return view_.below == ClipCurvesModel::Below::controller;
    }

    ClipCurvesModel::View view_;
    std::optional<Scale> scale_;
    std::optional<PointEditor::Copied> copied_;
    int curve_left_ = 0;

    std::array<juce::TextButton, 5> below_; // in the order of Below
    ChoiceBox which_;
    NamedRow which_row_{"Curve", which_};
    juce::TextButton automation_{"+ Clip Automation"};
    juce::TextButton modulation_{"+ Clip Modulation"};
    ChoiceBox length_;
    NamedRow length_row_{"Length", length_};
    juce::TextButton draw_{"Draw"};
    CurveView curve_;
};

} // namespace evenflow::app
