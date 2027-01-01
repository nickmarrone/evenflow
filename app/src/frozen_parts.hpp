// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// How a frozen track looks (UI-164): the snowflake of its clips and Devices, and *Frozen* in
// words in its row, in its strip and in place of its first Device.

#include <evenflow/app/freeze_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string>

namespace evenflow::app {

namespace parts {
// In the colour that is set, `size` high.
void paint_frozen_sign(juce::Graphics& g, juce::Point<float> centre, float size = 11.0F);
} // namespace parts

// In the head of a row of the Timeline: "Frozen", "Freezing 40 %".
class FrozenBadge final : public juce::Component {
public:
    FrozenBadge();
    // Returns whether it is of another width now.
    bool show(const juce::String& track, FreezeModel::State state, const std::string& words);
    [[nodiscard]] int wanted_width() const; // 0 for a track that is not frozen
    void paint(juce::Graphics& g) override;

private:
    FreezeModel::State state_ = FreezeModel::State::not_frozen;
    juce::String words_;
};

// Upwards beside the meter of a strip.
class FrozenWord final : public juce::Component {
public:
    FrozenWord();
    void show(const juce::String& track, FreezeModel::State state);
    void paint(juce::Graphics& g) override;

private:
    juce::String word_;
};

// Before the Devices of a frozen track: what that means, and what can be done about it.
class FrozenCard final : public juce::Component {
public:
    static constexpr int width = 300;

    FrozenCard();
    void show(FreezeModel::State state, const std::string& words, const std::string& remark);
    void paint(juce::Graphics& g) override;
    void resized() override;

    std::function<void()> on_unfreeze;
    std::function<void()> on_freeze_again;

private:
    juce::String words_;
    juce::Label heading_;
    juce::Label text_;
    juce::Label remark_;
    juce::TextButton unfreeze_{"Unfreeze"};
    juce::TextButton again_{"Freeze again"};
};

} // namespace evenflow::app
