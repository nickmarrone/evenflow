// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_callback.hpp>

#include <cstddef>
#include <vector>

namespace evenflow::engine {

// Rendered audio: one vector of samples per output channel.
using RenderedChannels = std::vector<std::vector<float>>;

// Renders `frames` frames from `callback` the way an audio device would, but
// with no device and no window, for tests.
//
// Calls callback.prepare(format), then process() on consecutive blocks of
// format.max_block_frames frames (the last one may be shorter) with silent
// inputs, then callback.release(). Every output sample is set to NaN before
// each block, so samples the callback fails to write show up in the result.
[[nodiscard]] RenderedChannels render_offline(AudioCallback& callback,
                                              const AudioFormat& format,
                                              std::size_t frames);

} // namespace evenflow::engine
