// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/window_frame.hpp>

#include <cstddef>
#include <vector>

namespace evenflow::app {

// Where the strips of the CV tab stand, and what is on them (TOOL-41, TOOL-68). In points.
inline constexpr int module_folded_width = 70;
inline constexpr int module_head_height = 32;
inline constexpr int module_gap = 6;          // between two strips, and two rows
inline constexpr int module_least_height = 214;
inline constexpr int module_row_height = 34;  // of a jack with its name, and of a setting
inline constexpr int module_jack_pitch = 25;  // from jack to jack on a folded strip
inline constexpr int module_setting_width = 150;
inline constexpr int module_setting_jack = 26; // before a setting that has a jack
inline constexpr int module_column_gap = 12;
inline constexpr int module_channel_name = 60; // of a channel beside a picture (TOOL-22)

struct JackPoint { // its middle
    int x = 0;
    int y = 0;
    friend bool operator==(const JackPoint&, const JackPoint&) = default;
};

// What a strip has to show.
struct ModuleContent {
    bool folded = false;
    std::size_t inputs = 0;  // at the left side
    std::size_t outputs = 0; // at the right side
    std::size_t settings = 0;
    // Of a mixer (TOOL-8, TOOL-37), each a row with its input, its level and its output; under
    // them a row with the settings and the mix, which is the first output.
    std::size_t channels = 0;
    std::size_t patched_settings = 0; // which have a jack on a folded strip too
    int input_names = 0;              // the width of the widest
    int output_names = 0;
    int least = 0;   // the width that its head needs
    int picture = 0; // the least width of its picture; 0 for none
    bool drawn_on = false; // a picture to draw on: it gets all the height that is left
    // The outputs come in pairs, one for each row of the picture (TOOL-58).
    std::size_t output_rows = 0;
    int goes_to = 0; // the width of the list of where it goes, at its right; 0 for none
    friend bool operator==(const ModuleContent&, const ModuleContent&) = default;
};

// Where that is, from the corner of the strip. Everything always has a place: a strip gets
// wider, and nothing on it scrolls.
struct ModulePlan {
    int width = module_folded_width;
    // On a folded strip the jacks of patched settings come after the inputs. Those of the
    // channels are here too: first the inputs, then the levels, and the outputs after the mix.
    std::vector<JackPoint> inputs;
    std::vector<JackPoint> outputs;
    std::vector<JackPoint> levels;
    std::vector<FrameArea> settings; // each with its jack at the left
    std::vector<FrameArea> channels;
    int channel_names = 0; // the width of the names on them, after the input
    FrameArea picture; // empty where there is no room for it
    FrameArea goes_to; // empty without it
    FrameArea name;    // on a folded strip, where it is written upwards
};
[[nodiscard]] ModulePlan module_plan(const ModuleContent& content, int height);

// The strips in their rows. With room for more than one row there is one at least as high as
// module_least_height; those there is no room for are below, to be scrolled to.
struct RackPlan {
    struct Strip {
        FrameArea area;
        ModulePlan plan;
    };
    std::vector<std::vector<Strip>> rows;
    int row_height = 0;
    int width = 0;
    int height = 0;
};
[[nodiscard]] RackPlan rack_plan(const std::vector<std::vector<ModuleContent>>& rows, int height);

// Where a strip that is let go at this point goes: into which row, or the one after the last,
// and before which of its strips; past the last of them for its end.
struct RackPlace {
    std::size_t row = 0;
    std::size_t before = 0;
    friend bool operator==(const RackPlace&, const RackPlace&) = default;
};
[[nodiscard]] RackPlace rack_place(const RackPlan& plan, int x, int y);

} // namespace evenflow::app
