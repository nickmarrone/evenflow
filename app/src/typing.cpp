// SPDX-License-Identifier: AGPL-3.0-or-later

#include "typing.hpp"

#include <memory>

namespace evenflow::app {

namespace {

// As JUCE's own: the wheel turns the slider below, and a screen reader hears
// the slider and not its text box.
class SliderTextBox final : public TypingLabel {
public:
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override {}

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return createIgnoredAccessibilityHandler(*this);
    }
};

} // namespace

bool TypingLabel::canModalEventBeSentToComponent(const juce::Component* target)
{
    return target != nullptr && target->isOnDesktop();
}

juce::Label* AppLookAndFeel::createSliderTextBox(juce::Slider& slider)
{
    const std::unique_ptr<juce::Label> standard(LookAndFeel_V4::createSliderTextBox(slider));
    auto box = std::make_unique<SliderTextBox>();
    box->setJustificationType(standard->getJustificationType());
    box->setKeyboardType(juce::TextInputTarget::decimalKeyboard);
    standard->copyAllExplicitColoursTo(*box);
    return box.release(); // the slider owns it
}

void finish_typing()
{
    if (auto* const label =
            dynamic_cast<TypingLabel*>(juce::Component::getCurrentlyModalComponent())) {
        label->hideEditor(false);
        return;
    }
    const auto* const editor =
        dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent());
    if (editor != nullptr && editor->onReturnKey) {
        // A copy, since it may remove the editor.
        const auto take = editor->onReturnKey;
        take();
    }
}

} // namespace evenflow::app
