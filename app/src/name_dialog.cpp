// SPDX-License-Identifier: AGPL-3.0-or-later

#include "name_dialog.hpp"

#include <utility>

namespace evenflow::app {

void ask_name(juce::Component& owner, const NameQuestion& question,
              std::function<void(const std::string&)> taken)
{
    // Deletes itself when it is answered.
    auto* const window = new juce::AlertWindow(question.title, question.message,
                                               juce::MessageBoxIconType::NoIcon);
    window->addTextEditor(question.field, question.now);
    window->getTextEditor(question.field)->setTitle(question.field);
    window->addButton(question.button, 1, juce::KeyPress(juce::KeyPress::returnKey));
    window->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    window->enterModalState(
        true,
        juce::ModalCallbackFunction::create(
            [safe = juce::Component::SafePointer<juce::Component>(&owner), window,
             field = question.field, taken = std::move(taken)](int choice) {
                if (choice == 1 && safe != nullptr) {
                    taken(window->getTextEditorContents(field).trim().toStdString());
                }
            }),
        true);
}

} // namespace evenflow::app
