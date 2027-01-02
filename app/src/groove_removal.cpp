// SPDX-License-Identifier: AGPL-3.0-or-later

#include "groove_removal.hpp"

#include <utility>

namespace evenflow::app {

void remove_groove(juce::Component& over, GroovesModel& grooves, GroovesModel::Choice choice,
                   std::function<void(std::string)> done)
{
    const std::string question = grooves.question(choice);
    if (question.empty()) {
        done(grooves.remove(choice));
        return;
    }
    const auto options =
        juce::MessageBoxOptions()
            .withIconType(juce::MessageBoxIconType::QuestionIcon)
            .withTitle(juce::String::fromUTF8(("Remove \"" + choice.label() + "\"?").c_str()))
            .withMessage(juce::String::fromUTF8(question.c_str()))
            .withButton("Remove", 1)
            .withButton("Keep", 0)
            .withAssociatedComponent(&over);
    juce::AlertWindow::showAsync(
        options, [safe = juce::Component::SafePointer(&over), &grooves, choice = std::move(choice),
                  done = std::move(done)](int answer) {
            if (answer == 1 && safe != nullptr) {
                done(grooves.remove(choice));
            }
        });
}

} // namespace evenflow::app
