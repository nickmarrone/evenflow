// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_note_events.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace evenflow::engine {

// Makes notes of a pitch, a gate and a velocity in volts (TOOL-51), one at a time, for what
// takes notes. It puts nothing out: started() has them after each run of the graph.
class CvNotes final : public CvModule, public CvMakesNotes {
public:
    enum Input : std::size_t { pitch, gate, velocity, inputs };
    static constexpr double usual_velocity = 100.0; // with nothing patched there

    using Event = CvNoteEvent;

    // Which of the jacks something is patched to.
    CvNotes(bool gated, bool with_velocity) : gated_(gated), with_velocity_(with_velocity) {}

    // Between runs: what the runs made that is not taken, in order.
    [[nodiscard]] std::span<const Event> events() const noexcept EVENFLOW_REALTIME
    {
        return made().events();
    }

    [[nodiscard]] CvPorts ports() const noexcept override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    void start(std::int64_t frame, double volts, double velocity_volts) noexcept
        EVENFLOW_REALTIME;
    void end(std::int64_t frame) noexcept EVENFLOW_REALTIME;

    bool gated_;
    bool with_velocity_;
    bool sounds_ = false;
    int semitone_ = 0;     // of the note that sounds
    double started_ = 0.0; // its pitch as it started
};

} // namespace evenflow::engine
