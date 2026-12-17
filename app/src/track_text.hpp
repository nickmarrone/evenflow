// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_core/juce_core.h>

#include <string>

namespace evenflow::app {

// A name as the user wrote it.
inline juce::String utf8(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str());
}

// How a menu lists a track that would close a loop, and what it is (TRK-27).
inline juce::String with_loop(const juce::String& text, const std::string& loop)
{
    return loop.empty() ? text : text + " (closes a loop: " + utf8(loop) + ")";
}

} // namespace evenflow::app
