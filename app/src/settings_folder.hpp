// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_core/juce_core.h>

namespace evenflow::app {

// The folder the app keeps its settings in: the audio settings, the plugin
// scan cache.
inline juce::File settings_folder()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Evenflow");
}

} // namespace evenflow::app
