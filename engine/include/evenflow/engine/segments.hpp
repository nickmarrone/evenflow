// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Segments (TOOL-26 to TOOL-31): a kind of module (modulator.hpp).

#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/settings.hpp>
#include <evenflow/engine/step_sequencer.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

enum class SegmentKind : std::uint8_t {
    ramp, // moves to its level in its time, with a bend
    hold, // goes to its level, with a glide, and stays for its time
    wait, // the same, but stays until the gate goes on, or off
};
inline constexpr std::array<SettingWord<SegmentKind>, 3> segment_kind_words{
    {{SegmentKind::ramp, "ramp"}, {SegmentKind::hold, "hold"}, {SegmentKind::wait, "wait"}}};

// A curve of segments in a row. A gate starts it at the first; or each gate moves it on by one.
struct Segments {
    // I for its pieces
    static constexpr ModuleWords words{"segments", "Segments", "SEG", 'I'};
    static constexpr bool runs_per_voice = true;
    static constexpr double max_volts = 10.0;
    static constexpr double max_seconds = 60.0;
    static constexpr std::size_t max_segments = 64;
    static constexpr int max_sequence = std::numeric_limits<int>::max();

    enum Setting : std::size_t {
        gates, zero, steps, order, looped, loop_from, loop_to, ever, segment
    };
    enum Output : std::size_t { curve, rise, fall, end, gate }; // from `gate` on one for each segment

    struct Segment {
        enum Setting : std::size_t { type, volts, time, sync, note, bends, glides, off, count };

        int id = 0; // tells it from the others, wherever it is
        SegmentKind kind = SegmentKind::ramp;
        double level = 0.0; // in volts. What is patched there is let through (TOOL-27)
        double time_s = 0.1;
        bool synced = false; // then this instead
        LfoCycle length{.bars = 0, .note = 4};
        double bend = 0.0;       // from -1 to +1 (MOD-4)
        double glide_s = 0.0;    // for a Hold and a Wait
        bool until_off = false;  // a Wait ends when the gate is off; else when it goes on

        template <typename Self, typename Settings>
        static void describe(Self& segment, Settings& settings)
        {
            settings.id("id", segment.id);
            settings.word("kind", segment.kind, segment_kind_words);
            settings.number("level", segment.level, -max_volts, max_volts);
            settings.number("time_s", segment.time_s, 0.0, max_seconds);
            settings.flag("synced", segment.synced, false);
            settings.word("length", segment.length, lfo_cycle_words);
            settings.number("bend", segment.bend, -1.0, 1.0);
            settings.number("glide_s", segment.glide_s, 0.0, max_seconds);
            settings.flag("until_off", segment.until_off, false);
        }

        friend bool operator==(const Segment&, const Segment&) = default;
    };

    bool from_zero = false; // it starts there, and not from the value it has (TOOL-31)
    bool by_steps = false;  // each gate moves it on by one (TOOL-29)
    StepDirection direction = StepDirection::forward;
    // Round these, the first being 1, while the gate is held, or for ever. By steps it is only
    // these that have their turn.
    bool loop = false;
    int loop_first = 1;
    int loop_last = 1;
    bool for_ever = false;
    std::vector<Segment> segments{{.id = 1}, {.id = 2}, {.id = 3}}; // 1 to max_segments
    // Which of the sequences its id gives it a random order is of (RND-8).
    int sequence = 0;

    // A new one as it is of use at once: up, held until the gate goes off, and down again.
    [[nodiscard]] static Segments usual();
    // These keep the loop round the segments that it is round. False, doing nothing, where there
    // is no room, or where it would be the last one that goes.
    bool insert(std::size_t at, Segment made);
    bool remove(std::size_t at);
    void move(std::size_t from, std::size_t to);

    // Where a setting or an output is in `now`, this one changed: they go with their segment.
    [[nodiscard]] std::optional<std::size_t> moved_setting(const Segments& now,
                                                           std::size_t setting) const;
    [[nodiscard]] std::optional<std::size_t> moved_output(const Segments& now,
                                                          std::size_t output) const;

    template <typename Self, typename Settings>
    static void describe(Self& tool, Settings& settings)
    {
        constexpr auto most = static_cast<int>(max_segments);
        settings.number("gate", tool.gate_volts, -max_volts, max_volts);
        settings.flag("from_zero", tool.from_zero, false);
        settings.flag("by_steps", tool.by_steps, false);
        settings.word("direction", tool.direction, step_direction_words);
        settings.flag("loop", tool.loop, false);
        settings.whole("loop_first", tool.loop_first, 1, most);
        settings.whole("loop_last", tool.loop_last, 1, most);
        settings.flag("for_ever", tool.for_ever, false);
        settings.each("segments", tool.segments, max_segments);
        settings.whole("sequence", tool.sequence, 0, max_sequence);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return gate + segments.size(); }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t output) noexcept
    {
        return output != curve;
    }
    [[nodiscard]] static constexpr std::size_t started_by() noexcept { return gates; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t output) noexcept
    {
        return output != curve;
    }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const Segments&, const Segments&) = default;

    double gate_volts = 0.0; // with nothing patched there it runs by itself
};
void check_settings(const Segments& tool);

} // namespace evenflow::engine
