// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

namespace evenflow::app {

// A window with every state of the common parts, to compare with the approved sheet
// (docs/design/states-5-every-state.png, TEST-10) and for the window's tests to read.
// Open while EVENFLOW_PARTS_SHEET is set, in builds with the tests only; else null.
[[nodiscard]] std::unique_ptr<juce::Component> open_parts_sheet_if_asked();

} // namespace evenflow::app
