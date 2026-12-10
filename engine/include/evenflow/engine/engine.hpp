// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_callback.hpp>

namespace evenflow::engine {

// The engine: everything that makes sound, driven block by block by an audio
// device (or the offline renderer) through the AudioCallback interface.
//
// So far nothing plays, so every block is exact digital silence (SIG-3).
class Engine final : public AudioCallback {
public:
    void prepare(const AudioFormat& format) override;
    // TODO(#88): mark with EVENFLOW_REALTIME.
    void process(const AudioBlock& block) noexcept override;
    void release() noexcept override;
};

} // namespace evenflow::engine
