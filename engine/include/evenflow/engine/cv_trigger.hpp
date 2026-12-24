// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// What starts modules, as a gate (TOOL-47): the notes of a track, its launches or the transport,
// which press it from outside of the graph; or a hand, together with the gate that is patched to
// what it starts. It is on while anything holds it, and struck again by each press.
class CvTrigger final : public CvModule {
public:
    // What is patched to it, and how hard that strikes, in volts.
    enum Input : std::size_t { patched, hard, inputs };
    enum Output : std::size_t { gate, velocity, outputs };

    // How many presses and let-goes wait at most. Without room one happens at once, so that a
    // note's end is never lost.
    static constexpr std::size_t most = 64;

    // Between runs of the graph, on a frame of its clock; `hard` from 0 to 1.
    void press(std::int64_t frame, double velocity_at) noexcept EVENFLOW_REALTIME;
    void let_go(std::int64_t frame) noexcept EVENFLOW_REALTIME;
    // On the next run: whatever holds it, and nothing that waits.
    void let_go_all() noexcept EVENFLOW_REALTIME;

    [[nodiscard]] CvPorts ports() const noexcept override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        if (taps_ || ends_) {
            return 0;
        }
        return count_ > 0 ? waiting_[0].frame : never;
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    struct Press {
        std::int64_t frame = 0;
        double hard = 1.0;
        bool down = true;
    };
    void add(const Press& press) noexcept EVENFLOW_REALTIME;
    void carry_out(const Press& press) noexcept EVENFLOW_REALTIME;

    // In the order of their frames, and of one frame as they came.
    std::array<Press, most> waiting_{};
    std::size_t count_ = 0;
    std::size_t held_ = 0;
    bool taps_ = false; // pressed, which the gate does not show yet
    bool ends_ = false; // so with let_go_all()
    double volts_ = cv_gate_volts; // of the velocity
};

} // namespace evenflow::engine
