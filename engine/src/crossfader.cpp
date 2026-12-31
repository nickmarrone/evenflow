// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/crossfader.hpp>
#include <evenflow/engine/mixer.hpp>

#include <algorithm>

namespace evenflow::engine {

CrossfadeGains crossfade_gains(CrossfadeCurve curve, double position) noexcept EVENFLOW_REALTIME
{
    const double at =
        position == position ? std::clamp(position, Crossfader::at_a, Crossfader::at_b) : 0.0;
    const double way = (at - Crossfader::at_a) / (Crossfader::at_b - Crossfader::at_a);
    switch (curve) {
    case CrossfadeCurve::even_power: break;
    case CrossfadeCurve::straight: return {.a = 1.0 - way, .b = way};
    case CrossfadeCurve::cut:
        return {.a = std::min(1.0, (1.0 - way) / Crossfader::cut_part),
                .b = std::min(1.0, way / Crossfader::cut_part)};
    }
    // The pan law is the same curve.
    const PanGains sides = pan_gains(at);
    return {.a = sides.left, .b = sides.right};
}

} // namespace evenflow::engine
