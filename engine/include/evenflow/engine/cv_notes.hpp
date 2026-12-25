// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace evenflow::engine {

// Makes notes of a pitch, a gate and a velocity in volts (TOOL-51), one at a time, for what
// takes notes. It puts nothing out: started() has them after each run of the graph.
class CvNotes final : public CvModule {
public:
    enum Input : std::size_t { pitch, gate, velocity, inputs };
    static constexpr double usual_velocity = 100.0; // with nothing patched there

    // A note that starts or ends, on a frame of the graph's clock.
    struct Event {
        std::int64_t frame = 0;
        double pitch = 0.0; // a MIDI note, also between two of them (TOOL-53)
        std::uint8_t velocity = 0; // from 1 to 127; 0 where it ends
        [[nodiscard]] bool starts() const noexcept { return velocity > 0; }
    };
    // As many as a run has at most: one that finds no room is left out with its end.
    static constexpr std::size_t most = 512;

    // Which of the jacks something is patched to.
    CvNotes(bool gated, bool with_velocity) : gated_(gated), with_velocity_(with_velocity) {}

    // Between runs: what the runs made since clear(), in order.
    [[nodiscard]] std::span<const Event> events() const noexcept EVENFLOW_REALTIME
    {
        return std::span<const Event>(events_).first(count_);
    }
    void clear() noexcept EVENFLOW_REALTIME { count_ = 0; }

    [[nodiscard]] CvPorts ports() const noexcept override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    void start(std::int64_t frame, double volts, double velocity_volts) noexcept
        EVENFLOW_REALTIME;
    void end(std::int64_t frame) noexcept EVENFLOW_REALTIME;

    bool gated_;
    bool with_velocity_;
    std::array<Event, most> events_{};
    std::size_t count_ = 0;
    bool sounds_ = false;
    int semitone_ = 0;     // of the note that sounds
    double started_ = 0.0; // its pitch as it started
};

} // namespace evenflow::engine
