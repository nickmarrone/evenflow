// SPDX-License-Identifier: AGPL-3.0-or-later
#include "live_capture.hpp"

#include <algorithm>
#include <span>

namespace evenflow::engine {

LiveCapture::LiveCapture(Engine& plays, const PerformanceMonitor& of_device,
                         const AudioFormat& format, std::uint32_t kept, std::size_t room)
    : engine_(plays),
      of_device_(of_device),
      device_channels_(format.output_channels - kept),
      room_(std::max<std::size_t>(room, format.max_block_frames)),
      scratch_(kept, std::vector<float>(format.max_block_frames)),
      ring_(kept, std::vector<float>(room_)),
      outputs_(format.output_channels, nullptr)
{
    for (std::size_t n = 0; n < kept; ++n) {
        outputs_[device_channels_ + n] = scratch_[n].data();
    }
}

void LiveCapture::process(const AudioBlock& block) noexcept EVENFLOW_REALTIME
{
    const std::size_t device = std::min(device_channels_, block.outputs.size());
    std::copy_n(block.outputs.begin(), device, outputs_.begin());
    engine_.process({.inputs = block.inputs,
                     .outputs = outputs_,
                     .frames = block.frames,
                     .midi_outputs = block.midi_outputs,
                     .midi_inputs = {}});
    const std::uint64_t at = written_.load(std::memory_order_relaxed);
    // What came before the first block is not of this export.
    const std::uint64_t late = engine_.performance().dropouts();
    const std::uint64_t missed = of_device_.xruns();
    if (begun_ && (late != seen_late_ || missed != seen_missed_)) {
        (void)dropouts_.try_push(at);
    }
    begun_ = true;
    seen_late_ = late;
    seen_missed_ = missed;

    if (at + block.frames - read_.load(std::memory_order_acquire) > room_) {
        overflowed_.store(true, std::memory_order_release);
        return;
    }
    const auto begin = static_cast<std::size_t>(at % room_);
    const std::size_t first = std::min<std::size_t>(block.frames, room_ - begin);
    for (std::size_t n = 0; n < ring_.size(); ++n) {
        const float* const from = scratch_[n].data();
        std::copy_n(from, first, ring_[n].data() + begin);
        std::copy_n(from + first, block.frames - first, ring_[n].data());
    }
    written_.store(at + block.frames, std::memory_order_release);
}

std::size_t LiveCapture::read(std::vector<std::vector<float>>& into, std::size_t most)
{
    const std::uint64_t at = read_.load(std::memory_order_relaxed);
    const auto frames = static_cast<std::size_t>(
        std::min<std::uint64_t>(written_.load(std::memory_order_acquire) - at, most));
    const auto begin = static_cast<std::size_t>(at % room_);
    const std::size_t first = std::min(frames, room_ - begin);
    for (std::size_t n = 0; n < device_channels_; ++n) {
        into[n].resize(into[n].size() + frames, 0.0F);
    }
    for (std::size_t n = 0; n < ring_.size(); ++n) {
        std::vector<float>& to = into[device_channels_ + n];
        const auto from = ring_[n].begin();
        to.insert(to.end(), from + static_cast<std::ptrdiff_t>(begin),
                  from + static_cast<std::ptrdiff_t>(begin + first));
        to.insert(to.end(), from, from + static_cast<std::ptrdiff_t>(frames - first));
    }
    read_.store(at + frames, std::memory_order_release);
    return frames;
}

} // namespace evenflow::engine
