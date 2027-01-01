// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/cv_patch_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>
#include <variant>
#include <vector>

namespace evenflow::app {

// A jack of the CV tab (TOOL-33): round for CV, square for a gate, with five dots for notes.
// With a cable in it, it is a plug with the tag of what comes, or how many add up. A drag from it
// pulls a cable, which its owner draws; a click, or Enter, opens its menu.
class CvJack final : public juce::Button {
public:
    static constexpr int size = 24;
    // Its last kind is no jack of the model: there a cable is let go to pick a control in the
    // window.
    struct AnyControl {
        friend bool operator==(const AnyControl&, const AnyControl&) = default;
    };
    using What = std::variant<CvPatchModel::Output, CvPatchModel::Input, AnyControl>;

    // `title` says it all: "Slew 1 Input".
    CvJack(What what, const juce::String& title);

    [[nodiscard]] const What& what() const noexcept { return what_; }
    [[nodiscard]] const CvPatchModel::Output* output() const noexcept
    {
        return std::get_if<CvPatchModel::Output>(&what_);
    }
    [[nodiscard]] const CvPatchModel::Input* input() const noexcept
    {
        return std::get_if<CvPatchModel::Input>(&what_);
    }
    [[nodiscard]] CvPatchModel::Signal signal() const noexcept;
    void put(What what) { what_ = std::move(what); }

    // What is in it. One of an output has the output's own tag.
    struct Plug {
        juce::String text{}; // empty for none
        look::Source kind = look::Source::note;
        friend bool operator==(const Plug&, const Plug&) = default;
    };
    void show(const Plug& plug);
    // Record takes down what comes out (REC-41).
    void show_armed(bool armed);
    // While a cable is in the hand: whether it can go in here.
    enum class Offer { none, takes, refuses };
    void show(Offer offer, look::Source kind = look::Source::note);

    static void paint_plug(juce::Graphics& g, juce::Rectangle<float> area,
                           CvPatchModel::Signal signal, const Plug& plug);

    // The pointer is in the coordinates of the jack.
    std::function<void(CvJack&, const juce::MouseEvent&)> on_drag;
    std::function<void(CvJack&, const juce::MouseEvent&)> on_drop;

    void paintButton(juce::Graphics& g, bool over, bool down) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;

private:
    static constexpr int drag_from = 4;

    What what_;
    Plug plug_;
    Offer offer_ = Offer::none;
    look::Source offered_ = look::Source::note;
    bool dragged_ = false;
    bool armed_ = false;
};

} // namespace evenflow::app
