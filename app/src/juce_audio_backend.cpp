// SPDX-License-Identifier: AGPL-3.0-or-later

#include "juce_audio_backend.hpp"

#include <juce_audio_devices/juce_audio_devices.h>

#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <utility>

namespace evenflow::app {

namespace {

constexpr std::size_t max_channels = 64;

juce::BigInteger first_channels(std::size_t count)
{
    juce::BigInteger bits;
    bits.setRange(0, static_cast<int>(count), true);
    return bits;
}

std::unique_ptr<juce::AudioIODeviceType> scanned_alsa()
{
    std::unique_ptr<juce::AudioIODeviceType> type(
        juce::AudioIODeviceType::createAudioIODeviceType_ALSA());
    if (type == nullptr) {
        throw std::runtime_error("this build has no ALSA support");
    }
    type->scanForDevices();
    return type;
}

// A JUCE device driving an engine::AudioCallback from the device's thread.
class JuceBackend final : public AudioBackend, private juce::AudioIODeviceCallback {
public:
    JuceBackend(engine::AudioCallback& callback, const AudioSettings& settings,
                engine::PerformanceMonitor* monitor)
        : callback_(callback), monitor_(monitor), type_(scanned_alsa())
    {
        const auto outputs = type_->getDeviceNames(false);
        const auto inputs = type_->getDeviceNames(true);
        juce::String output_name;
        juce::String input_name;
        if (settings.device.empty()) {
            if (outputs.isEmpty()) {
                throw std::runtime_error("ALSA found no sound devices");
            }
            output_name = outputs[type_->getDefaultDeviceIndex(false)];
            input_name = inputs.isEmpty() ? juce::String() : inputs[type_->getDefaultDeviceIndex(true)];
        } else {
            output_name = juce::String(settings.device);
            input_name = output_name;
            if (!outputs.contains(output_name)) {
                throw std::runtime_error("ALSA has no device called \"" + settings.device + "\"");
            }
        }
        if (!inputs.contains(input_name)) {
            input_name = {};
        }
        device_.reset(type_->createDevice(output_name, input_name));
        if (device_ == nullptr) {
            throw std::runtime_error("ALSA cannot create the device \"" + output_name.toStdString()
                                     + "\"");
        }

        // As many of the named channels as the device has.
        const auto in_count = std::min<std::size_t>(
            {settings.inputs.count(), static_cast<std::size_t>(device_->getInputChannelNames().size()),
             max_channels});
        const auto out_count = std::min<std::size_t>(
            {settings.outputs.count(), static_cast<std::size_t>(device_->getOutputChannelNames().size()),
             max_channels});
        if (out_count == 0) {
            throw std::runtime_error("the device \"" + output_name.toStdString()
                                     + "\" has no output channels");
        }

        const auto error = device_->open(first_channels(in_count), first_channels(out_count),
                                         settings.sample_rate,
                                         static_cast<int>(settings.buffer_frames));
        if (error.isNotEmpty()) {
            throw std::runtime_error(error.toStdString());
        }
        format_.sample_rate = device_->getCurrentSampleRate();
        format_.max_block_frames = static_cast<std::uint32_t>(
            std::max(1, device_->getCurrentBufferSizeSamples()));
        format_.input_channels = static_cast<std::uint32_t>(in_count);
        format_.output_channels = static_cast<std::uint32_t>(out_count);
        format_.realtime = true;
        device_name_ = output_name.toStdString();

        try {
            callback_.prepare(format_);
        } catch (...) {
            device_->close();
            throw;
        }
        device_->start(this);
        if (!device_->isPlaying()) {
            const auto why = device_->getLastError();
            stop_device();
            throw std::runtime_error(why.isEmpty() ? "the device did not start"
                                                   : why.toStdString());
        }
    }

    ~JuceBackend() override { stop_device(); }

    [[nodiscard]] std::string description() const override
    {
        return "ALSA device \"" + device_name_ + "\" at "
               + std::to_string(static_cast<long>(format_.sample_rate)) + " Hz, "
               + std::to_string(format_.max_block_frames) + " frames";
    }
    [[nodiscard]] const engine::AudioFormat& format() const noexcept override { return format_; }
    [[nodiscard]] std::uint32_t output_latency_frames() const override
    {
        return static_cast<std::uint32_t>(std::max(0, device_->getOutputLatencyInSamples()));
    }
    [[nodiscard]] std::uint32_t input_latency_frames(std::size_t channel) const override
    {
        return channel < format_.input_channels
                   ? static_cast<std::uint32_t>(std::max(0, device_->getInputLatencyInSamples()))
                   : 0;
    }

private:
    // Stops the device thread, closes it, then releases the callback.
    void stop_device() noexcept
    {
        if (device_ != nullptr) {
            device_->stop();
            device_->close();
            device_.reset();
            callback_.release();
        }
    }

    void audioDeviceIOCallbackWithContext(const float* const* input_data, int input_count,
                                          float* const* output_data, int output_count,
                                          int frames,
                                          const juce::AudioIODeviceCallbackContext&) override
    {
        const auto in_n = std::min(static_cast<std::size_t>(std::max(input_count, 0)),
                                   static_cast<std::size_t>(format_.input_channels));
        const auto out_n = static_cast<std::size_t>(std::max(output_count, 0));
        if (out_n != format_.output_channels) {
            for (int c = 0; c < output_count; ++c) {
                std::fill_n(output_data[c], frames, 0.0f);
            }
            return;
        }
        // What the device missed since the last time (RT-4, REC-32).
        for (const int missed = device_->getXRunCount(); missed_ < missed; ++missed_) {
            if (monitor_ != nullptr) {
                monitor_->report_xrun();
            }
        }
        // A device may hand over more than it said it would: split the block.
        for (int done = 0; done < frames;) {
            const auto n = std::min(static_cast<std::uint32_t>(frames - done),
                                    format_.max_block_frames);
            for (std::size_t c = 0; c < in_n; ++c) {
                in_ptrs_[c] = input_data[c] + done;
            }
            for (std::size_t c = 0; c < out_n; ++c) {
                out_ptrs_[c] = output_data[c] + done;
            }
            callback_.process({std::span<const float* const>(in_ptrs_.data(), in_n),
                               std::span<float* const>(out_ptrs_.data(), out_n), n});
            done += static_cast<int>(n);
        }
    }
    void audioDeviceAboutToStart(juce::AudioIODevice*) override {}
    void audioDeviceStopped() override {}

    engine::AudioCallback& callback_;
    engine::PerformanceMonitor* monitor_;
    int missed_ = 0; // the device's thread's
    std::unique_ptr<juce::AudioIODeviceType> type_;
    std::unique_ptr<juce::AudioIODevice> device_;
    engine::AudioFormat format_;
    std::string device_name_;
    std::array<const float*, max_channels> in_ptrs_{};
    std::array<float*, max_channels> out_ptrs_{};
};

} // namespace

BackendCandidate alsa_candidate(engine::PerformanceMonitor* monitor)
{
    return {"ALSA", [monitor](engine::AudioCallback& callback, const AudioSettings& settings)
                        -> std::unique_ptr<AudioBackend> {
                return std::make_unique<JuceBackend>(callback, settings, monitor);
            }};
}

std::vector<DeviceInfo> list_alsa_devices()
{
    std::vector<DeviceInfo> devices;
    std::unique_ptr<juce::AudioIODeviceType> type;
    try {
        type = scanned_alsa();
    } catch (const std::exception&) {
        return devices;
    }
    const auto outputs = type->getDeviceNames(false);
    const auto inputs = type->getDeviceNames(true);
    juce::StringArray names = outputs;
    names.addArray(inputs);
    names.removeDuplicates(false);
    for (const auto& name : names) {
        std::unique_ptr<juce::AudioIODevice> device(type->createDevice(
            outputs.contains(name) ? name : juce::String(),
            inputs.contains(name) ? name : juce::String()));
        if (device == nullptr) {
            continue;
        }
        DeviceInfo info;
        info.name = name.toStdString();
        std::vector<double> rates;
        for (const double rate : device->getAvailableSampleRates()) {
            rates.push_back(rate);
        }
        info.sample_rates = supported_rates_among(rates);
        std::vector<std::uint32_t> sizes;
        for (const int size : device->getAvailableBufferSizes()) {
            sizes.push_back(static_cast<std::uint32_t>(std::max(size, 0)));
        }
        info.buffer_sizes = supported_buffer_sizes_among(sizes);
        info.input_channels = static_cast<std::size_t>(device->getInputChannelNames().size());
        info.output_channels = static_cast<std::size_t>(device->getOutputChannelNames().size());
        devices.push_back(std::move(info));
    }
    return devices;
}

} // namespace evenflow::app
