// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The parametric EQ (PEQ-1..6): eight bands in a row, each a bell, a shelf, a
// cut or a notch on both sides, one side, the middle or the sides, then Output.
// Each band is a cascade of at most four trapezoidal state-variable sections,
// designed to match the analogue prototypes in magnitude up to near Nyquist
// (Vicanek's matched filters, with a first-order frequency warp). A band that
// does nothing leaves the sound alone bit for bit, and switches fade over 10 ms
// so that changes are heard without a click.

#include <evenflow/engine/built_in_effect.hpp>

#include <cstddef>
#include <memory>
#include <optional>

namespace evenflow::engine {

struct ParametricEqData;

class ParametricEqEffect final : public BuiltInEffect {
public:
    explicit ParametricEqEffect(double sample_rate);
    ~ParametricEqEffect() override;

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings settings, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override;
    void reset() noexcept EVENFLOW_REALTIME override;
    void listen(std::optional<std::size_t> part) noexcept EVENFLOW_REALTIME override;

private:
    std::unique_ptr<ParametricEqData> data_;
};

} // namespace evenflow::engine
