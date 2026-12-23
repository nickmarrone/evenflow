// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"
#include "part_keys.hpp"

#include <evenflow/app/tempo_model.hpp>
#include <evenflow/app/timeline_layout.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The two rows over the loop range (TMP-1, TMP-8): the changes of the tempo and those of the
// time signature, each a box with its value where it begins, and a line for the tempo between.
//
// By mouse: a click on a box selects it, and dragged it moves from bar to bar, or freely with
// Alt held. A double-click types its value, or makes a new one on an empty place. A right-click
// has all there is, and + in the head puts one at the position.
//
// By keys, as for the points of a Lane: left and right move what is selected a bar, and with
// Ctrl go to the next one; Return types, Ctrl+Return adds one at the position, Delete deletes.
class TempoRows final : public juce::Component {
public:
    static constexpr int row_height = 26;
    static constexpr int height = 2 * row_height;

    struct Surroundings {
        std::function<timeline_layout::Sight()> sight;
        std::function<std::vector<timeline_layout::Mark>()> marks;
        std::function<std::string(engine::Tick)> position_text;
        std::function<void(const std::string&)> say;
    };
    TempoRows(TempoModel& model, Surroundings with);
    ~TempoRows() override;

    TempoRows(const TempoRows&) = delete;
    TempoRows& operator=(const TempoRows&) = delete;
    TempoRows(TempoRows&&) = delete;
    TempoRows& operator=(TempoRows&&) = delete;

    // The heads are so wide, and the time begins at `time_x`.
    void place(int head_width, int time_x);
    // Takes over what has changed.
    void show_state();
    void repaint_times();

    // The two commands that a menu offers for a place (TMP-12).
    void add_commands(juce::PopupMenu& menu, engine::Tick tick);
    [[nodiscard]] engine::Tick to_bar(engine::Tick tick) const { return model_.to_bar(tick); }

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    class Times;
    struct Head {
        std::string value;
        TempoModel::State state = TempoModel::State::counts;
        friend bool operator==(const Head&, const Head&) = default;
    };

    void add(TempoModel::Row row, engine::Tick tick);

    TempoModel& model_;
    Surroundings with_;
    int head_width_ = 0;
    int time_x_ = 0;
    std::array<Head, 2> heads_{};
    std::array<std::unique_ptr<Times>, 2> times_;
    std::array<juce::TextButton, 2> add_{juce::TextButton{"+"}, juce::TextButton{"+"}};
};

} // namespace evenflow::app
