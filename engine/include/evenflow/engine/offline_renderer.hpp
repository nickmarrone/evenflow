// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_callback.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace evenflow::engine {

// Rendered audio: one vector of samples per output channel.
using RenderedChannels = std::vector<std::vector<float>>;

// Renders from `callback` the way an audio device would, but with no device
// and no window, in steps, so a test can change something between them (send
// an edit, launch a clip) and see the result in the next step.
//
// The constructor calls callback.prepare(format) and the destructor
// callback.release(). Each render() call processes consecutive blocks of
// format.max_block_frames frames (the last one may be shorter), with
// silent inputs unless it is given some; it starts a new block, so whatever the test does between two calls
// reaches the callback at the first frame of the second. Every output sample
// is set to NaN before each block, so samples the callback fails to write
// show up in the result.
class OfflineRenderer {
public:
    OfflineRenderer(AudioCallback& callback, const AudioFormat& format);
    ~OfflineRenderer();
    OfflineRenderer(const OfflineRenderer&) = delete;
    OfflineRenderer& operator=(const OfflineRenderer&) = delete;
    OfflineRenderer(OfflineRenderer&&) = delete;
    OfflineRenderer& operator=(OfflineRenderer&&) = delete;

    // Renders the next `frames` frames.
    [[nodiscard]] RenderedChannels render(std::size_t frames);
    // The next frames with `inputs` coming in: as many as each of those channels has, one
    // for each input of the device or fewer.
    [[nodiscard]] RenderedChannels render(const RenderedChannels& inputs);

    // Frames rendered since construction.
    [[nodiscard]] std::uint64_t frames_rendered() const noexcept { return frames_rendered_; }

private:
    [[nodiscard]] RenderedChannels render(std::size_t frames, const RenderedChannels& inputs);

    AudioCallback& callback_;
    std::size_t block_capacity_;
    std::uint64_t frames_rendered_ = 0;

    // Buffers the callback sees, allocated once like a device's.
    std::vector<std::vector<float>> input_storage_;
    std::vector<std::vector<float>> output_storage_;
    std::vector<const float*> inputs_;
    std::vector<float*> outputs_;
};

// Renders `frames` frames from `callback` in one go: prepare, process every
// block, release (see OfflineRenderer).
[[nodiscard]] RenderedChannels render_offline(AudioCallback& callback,
                                              const AudioFormat& format,
                                              std::size_t frames);

} // namespace evenflow::engine
