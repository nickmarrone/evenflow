// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/loopback_device.hpp>

#include <algorithm>
#include <limits>

namespace evenflow::engine {

LoopbackDevice::LoopbackDevice(AudioCallback& callback, const AudioFormat& format,
                               std::uint32_t latency_frames)
    : callback_(callback),
      format_(format)
{
    format_.max_block_frames = std::max<std::uint32_t>(format_.max_block_frames, 1);
    latency_frames_ = std::max(latency_frames, format_.max_block_frames);

    const auto looped = std::min(format_.input_channels, format_.output_channels);
    delay_.assign(looped, std::vector<float>(latency_frames_, 0.0f));
    input_storage_.assign(format_.input_channels,
                          std::vector<float>(format_.max_block_frames, 0.0f));
    output_storage_.assign(format_.output_channels,
                           std::vector<float>(format_.max_block_frames, 0.0f));
    for (const auto& channel : input_storage_) {
        inputs_.push_back(channel.data());
    }
    for (auto& channel : output_storage_) {
        outputs_.push_back(channel.data());
    }
    midi_buffers_.assign(format_.midi_output_ports, MidiBuffer());
    for (auto& buffer : midi_buffers_) {
        midi_pointers_.push_back(&buffer);
    }
    midi_records_.resize(format_.midi_output_ports);
    for (auto& records : midi_records_) {
        records.reserve(max_recorded_midi);
    }
    midi_input_buffers_.assign(format_.midi_input_ports, MidiBuffer());
    for (const auto& buffer : midi_input_buffers_) {
        midi_input_pointers_.push_back(&buffer);
    }
    midi_arriving_.resize(format_.midi_input_ports);
}

LoopbackDevice::LoopbackDevice(AudioCallback& callback, const AudioFormat& format,
                               const Latency& latency)
    : LoopbackDevice(callback, format, latency.input + latency.output + latency.hidden)
{
    told_ = latency;
}

LoopbackDevice::~LoopbackDevice()
{
    stop();
}

void LoopbackDevice::start()
{
    if (started_) {
        return;
    }
    for (auto& line : delay_) {
        std::ranges::fill(line, 0.0f);
    }
    frames_run_ = 0;
    clear_midi_events();
    callback_.prepare(format_);
    started_ = true;
}

void LoopbackDevice::step(std::size_t frames) noexcept
{
    if (!started_) {
        start();
    }
    while (frames > 0) {
        const auto block_frames = static_cast<std::uint32_t>(
            std::min<std::size_t>(frames, format_.max_block_frames));
        const auto position = static_cast<std::size_t>(frames_run_ % latency_frames_);

        // Inputs: what was written latency_frames_ ago. block_frames <=
        // latency_frames_, so these slots are not overwritten until after the
        // callback has run.
        for (std::size_t c = 0; c < delay_.size(); ++c) {
            for (std::uint32_t n = 0; n < block_frames; ++n) {
                input_storage_[c][n] = delay_[c][(position + n) % latency_frames_];
            }
        }
        for (auto& channel : output_storage_) {
            std::fill_n(channel.begin(), block_frames, std::numeric_limits<float>::quiet_NaN());
        }
        for (std::size_t port = 0; port < midi_arriving_.size(); ++port) {
            std::vector<MidiRecord>& arriving = midi_arriving_[port];
            const auto later = std::ranges::find_if(arriving, [&](const MidiRecord& record) {
                return record.frame >= frames_run_ + block_frames;
            });
            midi_input_buffers_[port].clear();
            std::for_each(arriving.begin(), later, [&](const MidiRecord& record) {
                midi_input_buffers_[port].push(
                    static_cast<std::uint32_t>(record.frame - frames_run_), record.message);
            });
            arriving.erase(arriving.begin(), later);
        }

        callback_.process(AudioBlock{.inputs = inputs_,
                                     .outputs = outputs_,
                                     .frames = block_frames,
                                     .midi_outputs = midi_pointers_,
                                     .midi_inputs = midi_input_pointers_});
        for (std::size_t port = 0; port < midi_buffers_.size(); ++port) {
            for (const MidiEvent& event : midi_buffers_[port].events()) {
                if (midi_records_[port].size() < max_recorded_midi) {
                    midi_records_[port].push_back(MidiRecord{frames_run_ + event.frame, event.message});
                }
            }
        }

        for (std::size_t c = 0; c < delay_.size(); ++c) {
            for (std::uint32_t n = 0; n < block_frames; ++n) {
                delay_[c][(position + n) % latency_frames_] = output_storage_[c][n];
            }
        }
        frames_run_ += block_frames;
        frames -= block_frames;
    }
}

void LoopbackDevice::send_midi(std::uint32_t port, std::uint64_t frame, MidiMessage message)
{
    if (port >= midi_arriving_.size()) {
        return;
    }
    std::vector<MidiRecord>& arriving = midi_arriving_[port];
    const std::uint64_t due = std::max(frame,
                                       started_ ? frames_run_ : 0) + format_.max_block_frames;
    arriving.insert(std::ranges::upper_bound(arriving, due, {}, &MidiRecord::frame),
                    MidiRecord{due, message});
}

const std::vector<LoopbackDevice::MidiRecord>&
LoopbackDevice::midi_events(std::uint32_t port) const noexcept
{
    static const std::vector<MidiRecord> none;
    return port < midi_records_.size() ? midi_records_[port] : none;
}

void LoopbackDevice::clear_midi_events() noexcept
{
    for (auto& records : midi_records_) {
        records.clear();
    }
}

void LoopbackDevice::stop() noexcept
{
    if (!started_) {
        return;
    }
    callback_.release();
    started_ = false;
    for (auto& arriving : midi_arriving_) {
        arriving.clear();
    }
}

} // namespace evenflow::engine
