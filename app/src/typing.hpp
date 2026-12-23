// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// A label the user can click and type in. JUCE makes such a label modal while
// it is typed in, and on Linux a window behind something modal does not hear
// its own close button. This one lets its windows hear it; what closes them
// calls finish_typing() first.
//
// The field it is typed in has the label's name for a screen reader (UI-65), or that of
// what the label is a part of.
class TypingLabel : public juce::Label {
public:
    bool canModalEventBeSentToComponent(const juce::Component* target) override;

protected:
    juce::TextEditor* createEditorComponent() override;
};

// Takes what is being typed into a field as if the user had pressed Return, so
// that a command that saves, closes or replaces the Project counts it. Does
// nothing while nothing is being typed.
void finish_typing();

} // namespace evenflow::app
