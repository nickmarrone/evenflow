// SPDX-License-Identifier: AGPL-3.0-or-later

#include "typing.hpp"

namespace evenflow::app {

bool TypingLabel::canModalEventBeSentToComponent(const juce::Component* target)
{
    return target != nullptr && target->isOnDesktop();
}

juce::TextEditor* TypingLabel::createEditorComponent()
{
    juce::TextEditor* const field = juce::Label::createEditorComponent();
    for (const juce::Component* named = this; named != nullptr && field->getTitle().isEmpty();
         named = named->getParentComponent()) {
        field->setTitle(named->getTitle());
    }
    return field;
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
