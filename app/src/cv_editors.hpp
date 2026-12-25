// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "cv_strip.hpp"

#include <functional>
#include <memory>
#include <string>

namespace evenflow::app {

// The CV modules that are drawn on (TOOL-35): the curve of Segments, the lanes and the line of
// Keyframes, and the rows of a Gate Sequencer. A stroke is one undo step, and all of it can be
// done with the keys: the arrows go from part to part, with Alt they drag it, Return clicks it
// and Delete removes it.
struct CvEditor {
    ModulationModel& modulation;
    CvPatchModel& patch;
    engine::ModulatorId module;
    std::string name; // that of the module, for what is in the picture
    std::function<void(const std::string&)> done;
    std::function<void()> on_pick; // the settings of another segment show
};
// None for a module of another kind.
[[nodiscard]] std::unique_ptr<CvStrip::Picture> make_cv_editor(const CvEditor& editor);

} // namespace evenflow::app
