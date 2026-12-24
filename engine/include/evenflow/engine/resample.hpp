// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_data.hpp>

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace evenflow::engine {

// Converts `source` to `target_rate` with high-quality interpolation, always
// (AUD-5): a band-limited sinc filter, so that what the new rate cannot hold
// is removed instead of folding back into the audible band. The result has
// round(frames * target_rate / rate) frames and lines up with the source in
// time (no delay). Mono stays mono. With the same rate, returns a copy.
//
// One that is played from the disk (DSK-1) stays so, and is converted as it is read, but
// between two odd rates is converted whole, into memory.
//
// Throws std::invalid_argument if target_rate is 0, std::runtime_error if the
// converter fails. Allocates and takes time (a few hundredths of a second for a
// minute of audio between usual rates, and as much as a third of a second more
// the first time for a pair of rates): never on the audio thread;
// Engine::update() does it on the UI thread, before the audio is handed over.
[[nodiscard]] AudioData resample(const AudioData& source, std::uint32_t target_rate);

// resample() of each of `sources`, in their order. Shares the work among as many
// threads as the processor runs at once, and waits for them.
[[nodiscard]] std::vector<std::shared_ptr<const AudioData>>
resample_all(std::span<const std::shared_ptr<const AudioData>> sources, std::uint32_t target_rate);

} // namespace evenflow::engine
