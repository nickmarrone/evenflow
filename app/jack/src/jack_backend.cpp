// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/jack_backend.hpp>

#include <evenflow/app/jack_client.hpp>

#include <cstdint>
#include <memory>
#include <utility>

namespace evenflow::app {

namespace {

class JackBackend final : public AudioBackend {
public:
    JackBackend(engine::AudioCallback& callback, const AudioSettings& settings,
                const std::string& client_name, engine::PerformanceMonitor* monitor)
        : client_(callback, options(settings, client_name, monitor))
    {
    }

    [[nodiscard]] std::string description() const override
    {
        const auto& format = client_.format();
        return "JACK client \"" + client_.name() + "\" at "
               + std::to_string(static_cast<long>(format.sample_rate)) + " Hz, "
               + std::to_string(format.max_block_frames) + " frames";
    }
    [[nodiscard]] const engine::AudioFormat& format() const noexcept override
    {
        return client_.format();
    }
    [[nodiscard]] std::uint32_t output_latency_frames() const override
    {
        return client_.output_latency_frames();
    }
    [[nodiscard]] std::uint32_t input_latency_frames(std::size_t channel) const override
    {
        return client_.input_latency_frames(channel);
    }

private:
    static JackClientOptions options(const AudioSettings& settings, const std::string& client_name,
                                     engine::PerformanceMonitor* monitor)
    {
        JackClientOptions options;
        options.client_name = client_name;
        options.input_names = settings.inputs.names();
        options.output_names = settings.outputs.names();
        options.midi_output_names = settings.midi_outputs;
        options.midi_input_names = settings.midi_inputs;
        options.monitor = monitor;
        return options;
    }

    JackClient client_;
};

} // namespace

BackendCandidate jack_candidate(std::string client_name, engine::PerformanceMonitor* monitor)
{
    return {"JACK", [client_name = std::move(client_name), monitor](
                         engine::AudioCallback& callback, const AudioSettings& settings)
                         -> std::unique_ptr<AudioBackend> {
                        return std::make_unique<JackBackend>(callback, settings, client_name,
                                                             monitor);
                    }};
}

} // namespace evenflow::app
