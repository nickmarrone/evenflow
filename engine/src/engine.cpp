// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/engine.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace evenflow::engine {

void Engine::prepare(const AudioFormat& format)
{
    const double rate = std::round(format.sample_rate);
    // `!(a && b)` also refuses NaN.
    if (!(rate >= 1.0 && rate <= static_cast<double>(std::numeric_limits<std::uint32_t>::max()))) {
        throw std::invalid_argument("Engine::prepare: the sample rate must be a positive whole number");
    }
    transport_.prepare(static_cast<std::uint32_t>(rate));
}

void Engine::process(const AudioBlock& block) noexcept
{
    // The transport runs whether or not anything plays (TR-1).
    (void)transport_.process(block.frames);

    if (test_problem_requested_.exchange(false, std::memory_order_acq_rel)) {
        post_problem({ProblemKind::test, 0, 0});
    }

    // Nothing plays yet: exact digital silence (SIG-3).
    for (float* output : block.outputs) {
        std::fill_n(output, block.frames, 0.0f);
    }
}

void Engine::post_problem(const Problem& problem) noexcept
{
    if (!problems_.try_push(problem)) {
        dropped_problems_.fetch_add(1, std::memory_order_relaxed);
    }
}

void Engine::release() noexcept {}

} // namespace evenflow::engine
