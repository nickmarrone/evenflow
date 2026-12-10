// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/jack_backend.hpp>

#include <evenflow/app/jack_client.hpp>

#include <memory>
#include <utility>

namespace evenflow::app {

namespace {

class JackBackend final : public AudioBackend {
public:
    JackBackend(engine::AudioCallback& callback, const AudioSettings& settings,
                const std::string& client_name)
        : client_(callback, options(settings, client_name))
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

private:
    static JackClientOptions options(const AudioSettings& settings, const std::string& client_name)
    {
        JackClientOptions options;
        options.client_name = client_name;
        options.input_names = settings.inputs.names();
        options.output_names = settings.outputs.names();
        return options;
    }

    JackClient client_;
};

} // namespace

BackendCandidate jack_candidate(std::string client_name)
{
    return {"JACK", [client_name = std::move(client_name)](engine::AudioCallback& callback,
                                                         const AudioSettings& settings)
                        -> std::unique_ptr<AudioBackend> {
                        return std::make_unique<JackBackend>(callback, settings, client_name);
                    }};
}

} // namespace evenflow::app
