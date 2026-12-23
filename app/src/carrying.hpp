// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/copied_clips.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace evenflow::app {

// Clips that are dragged from the Grid to the Timeline or back, over the switch between them
// (TED-19). A view tells of them again and again, whether the mouse moves or not.
enum class Carry {
    over,  // the mouse is here now
    drop,  // and was let go
    leave, // they are elsewhere again
};

// What a view tells the window about clips that are dragged in it, with the mouse on the
// screen. True while they are over the other view: the first then does nothing with them.
using CarryClips = std::function<bool(Carry what, juce::Point<int> screen,
                                      const CopiedClips& clips, bool free)>;

} // namespace evenflow::app
