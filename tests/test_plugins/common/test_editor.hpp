// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The editor of a test plugin (PLG-30). It draws nothing and has no window of its
// own making: it writes what its host does with it to the recorder log, and from a
// timer does what its user would. What it can do is in the environment variable
// EVENFLOW_TEST_PLUGIN_EDITOR (recorder_log.hpp).

#include "common/recorder_log.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace evenflow::test_plugins {

struct EditorSize
{
    std::uint32_t width;
    std::uint32_t height;

    friend constexpr bool operator==(EditorSize, EditorSize) = default;
};
inline constexpr EditorSize editor_size{300, 160};
// What an editor that grows asks for.
inline constexpr EditorSize grown_editor_size{420, 200};
// A resizable one is as wide as it likes, but only this high.
inline constexpr std::uint32_t max_editor_height = 240;

// How often its timer runs.
inline constexpr std::uint32_t editor_timer_ms = 10;

class TestEditor
{
public:
    // What its user does, one step with each run of the timer.
    enum class Step
    {
        none,
        edits,   // scripted_edits(1): a drag of the Gain control
        grow,    // asks its host for grown_editor_size
        close,   // asks its host to close it
    };

    explicit TestEditor(std::string_view plugin_id) : log_(plugin_id) {}

    static bool offered() { return !environment(editor_env).empty(); }
    static bool can(std::string_view word)
    {
        return environment(editor_env).find(word) != std::string::npos;
    }

    // What the host did, with a number or two.
    void record(std::string_view what, std::int64_t a = 0, std::int64_t b = 0)
    {
        log_.event("editor", {{"what", what}, {"a", a}, {"b", b}});
        log_.flush();
    }

    EditorSize size() const { return size_; }
    void set_size(EditorSize size)
    {
        size_ = size;
        record("size", size.width, size.height);
    }
    static EditorSize fit(EditorSize size)
    {
        return {size.width, std::min(size.height, max_editor_height)};
    }

    void restart() { steps_ = 0; }
    Step next_step()
    {
        switch (++steps_) {
        case 1: return can("edits") ? Step::edits : Step::none;
        case 2: return can("grows") ? Step::grow : Step::none;
        case 10: return can("closes") ? Step::close : Step::none;
        default: return Step::none;
        }
    }

private:
    RecorderLog log_;
    EditorSize size_ = editor_size;
    int steps_ = 0;
};

}  // namespace evenflow::test_plugins
