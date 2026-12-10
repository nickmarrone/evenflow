// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/transport.hpp>

namespace evenflow::engine {

// The engine: everything that makes sound, driven block by block by an audio
// device (or the offline renderer) through the AudioCallback interface.
//
// It owns the Project's transport (TR-1), which advances with every block.
// So far nothing else plays, so every block is exact digital silence (SIG-3).
class Engine final : public AudioCallback {
public:
    // Throws std::invalid_argument unless format.sample_rate rounds to a whole
    // number of samples a second that fits in 32 bits: the transport's exact
    // time keeping needs one, and every supported rate is (IO-3).
    void prepare(const AudioFormat& format) override;
    // TODO(#88): mark with EVENFLOW_REALTIME.
    void process(const AudioBlock& block) noexcept override;
    void release() noexcept override;

    // The transport, for the UI to send commands to and read the state of.
    [[nodiscard]] Transport& transport() noexcept { return transport_; }

private:
    Transport transport_;
};

} // namespace evenflow::engine
