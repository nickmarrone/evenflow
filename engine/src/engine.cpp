// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/engine.hpp>

#include <algorithm>

namespace evenflow::engine {

void Engine::prepare(const AudioFormat&) {}

void Engine::process(const AudioBlock& block) noexcept
{
    // Nothing plays yet: exact digital silence (SIG-3).
    for (float* output : block.outputs) {
        std::fill_n(output, block.frames, 0.0f);
    }
}

void Engine::release() noexcept {}

} // namespace evenflow::engine
