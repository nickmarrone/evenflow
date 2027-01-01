// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/automation_point.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/note_expression.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

// The curves of one note (MPE-2), over the ticks from its start. They never change, and all
// copies of the note share them, so that it is copied, moved and undone like any other
// (ADR 0026). Before the first point of a curve it is where that is, and after the last it stays.
class NoteCurves {
public:
    // From `tick` of the note on.
    struct Step {
        Tick tick = 0;
        NoteExpressionKind kind = NoteExpressionKind::bend;
        double value = 0.0;
        friend bool operator==(const Step&, const Step&) = default;
    };
    // On a slope the steps are no closer than this: about a millisecond.
    static constexpr Tick least_apart = ticks_per_quarter_note / 504;

    // What a note was told of itself, where it was heard.
    struct Heard {
        Tick tick = 0;
        double seconds = 0.0; // from any one place
        NoteExpression now{};
    };

    NoteCurves() = default; // of a note that has none
    // Those of a note that was told this, in order, thinned (MPE-3). What comes shortly after
    // the one before it is one movement with it; otherwise the finger rested until then.
    [[nodiscard]] static NoteCurves heard(const std::vector<Heard>& told);

    [[nodiscard]] bool none() const noexcept { return made_ == nullptr; }
    // Empty where it has no such curve.
    [[nodiscard]] const AutomationPoints& points(NoteExpressionKind kind) const noexcept;
    // Of all three, in order.
    [[nodiscard]] std::span<const Step> steps() const noexcept EVENFLOW_REALTIME
    {
        return made_ ? std::span<const Step>(made_->steps) : std::span<const Step>{};
    }
    [[nodiscard]] double value_at(NoteExpressionKind kind, Tick tick) const noexcept
        EVENFLOW_REALTIME;

    // With these points for it, which points_refusal() lets through; none take the curve out.
    [[nodiscard]] NoteCurves with(NoteExpressionKind kind, AutomationPoints points) const;
    // What is left from `from` up to `to`, with ticks counted from there.
    [[nodiscard]] NoteCurves part(Tick from, Tick to) const;
    // Everything `by` later, or nothing else for 0.
    [[nodiscard]] NoteCurves later(Tick by) const;
    // In `times` / `parts` of the time.
    [[nodiscard]] NoteCurves stretched(Tick times, Tick parts) const;
    // Of a note of this length, from its end to its start.
    [[nodiscard]] NoteCurves reversed(Tick length) const;
    // And from `tick` on those of another note that goes on there.
    [[nodiscard]] NoteCurves followed_by(const NoteCurves& next, Tick tick, Tick length) const;
    // Thinned so that no value is further off than MPE-3 has it.
    [[nodiscard]] NoteCurves thinned() const;

    // How much memory they take, for what the history may keep.
    [[nodiscard]] std::size_t bytes() const noexcept;

    friend bool operator==(const NoteCurves& a, const NoteCurves& b)
    {
        return a.made_ == b.made_ || (a.made_ && b.made_ && a.made_->points == b.made_->points);
    }

private:
    using Points = std::array<AutomationPoints, note_expression_kinds>;
    struct Made {
        Points points;
        std::vector<Step> steps;
    };
    explicit NoteCurves(Points points);

    std::shared_ptr<const Made> made_;
};

// How far a thinned curve may be from what was played (MPE-3): a cent, or a step of 128.
[[nodiscard]] constexpr double most_off(NoteExpressionKind kind) noexcept
{
    return kind == NoteExpressionKind::bend ? 0.01 : 1.0 / 128.0;
}

// Why these cannot be the points of such a curve; none where they can.
[[nodiscard]] std::optional<std::string> points_refusal(NoteExpressionKind kind,
                                                        const AutomationPoints& points);

} // namespace evenflow::engine
