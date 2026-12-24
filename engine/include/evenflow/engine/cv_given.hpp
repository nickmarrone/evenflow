// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// A signal that something else works out, on every frame: what a voice of the pitch and gate
// device puts out. Where nothing is given it stays where it was.
class CvGiven final : public CvModule {
public:
    // What is given counts `volts` each.
    CvGiven(CvRange range, double volts) : range_(range), volts_(volts) {}

    // Before the module runs for a block that starts at `now` on the graph's clock: a value
    // for each frame, read during the run.
    void give(const double* values, std::size_t frames, std::int64_t now) noexcept
        EVENFLOW_REALTIME
    {
        values_ = values;
        begin_ = now;
        end_ = now + static_cast<std::int64_t>(frames);
        change_ = values != nullptr && values[0] == last_ ? next_change(0) : now;
    }

    [[nodiscard]] CvPorts ports() const noexcept override
    {
        return {.outputs = {&range_, 1}, .every_frame = true};
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        return change_;
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        last_ = static_cast<const CvGiven&>(previous).last_;
    }

private:
    // The frame of the first value that differs from the one there, or the end.
    [[nodiscard]] std::int64_t next_change(std::int64_t from) const noexcept EVENFLOW_REALTIME;

    CvRange range_;
    double volts_;
    const double* values_ = nullptr;
    std::int64_t begin_ = 0;
    std::int64_t end_ = 0;
    double last_ = 0.0;
    std::int64_t change_ = 0; // the next frame at which it is looked at
};

} // namespace evenflow::engine
