// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Notes to CV, as a module of the patch.

#include <evenflow/engine/cv_note_events.hpp>

#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// One of the notes that it is told of, as CV (TOOL-54), with a random value for each.
class CvNotesToCv final : public CvModule, public CvHeldNotes {
public:
    enum Input : std::size_t { which, inputs };
    using enum NotesToCv::Output;

    // `seed` picks the random values.
    explicit CvNotesToCv(std::uint64_t seed) noexcept : random_(seed) {}

    [[nodiscard]] CvLinks links() noexcept override { return {.hears = this}; }
    [[nodiscard]] CvPorts ports() const noexcept override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        return next_note();
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    void starts(std::int64_t frame, std::uint8_t note, std::uint8_t velocity_at,
                Volts& volts) noexcept EVENFLOW_REALTIME override;
    double draw() noexcept EVENFLOW_REALTIME;

    std::uint64_t random_;
};

} // namespace evenflow::engine
