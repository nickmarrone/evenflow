// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Minimal CLAP host glue for tests: loads a plugin through its entry point, and
// drives it block by block with events the test builds. It is not the Sandbox's
// host; it only exists until one does.

#include <clap/clap.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>
#include <variant>
#include <vector>

namespace evenflow::test_plugins {

using ClapEvent = std::variant<clap_event_note_t, clap_event_note_expression_t,
                               clap_event_param_value_t, clap_event_param_mod_t,
                               clap_event_midi_t>;

// Event builders. `time` is the sample offset in the block; -1 ids are wildcards.
ClapEvent clap_note_on(std::uint32_t time, std::int32_t note_id, std::int16_t key,
                       double velocity, std::int16_t channel = 0, std::int16_t port = 0);
ClapEvent clap_note_off(std::uint32_t time, std::int32_t note_id, std::int16_t key,
                        double velocity, std::int16_t channel = 0, std::int16_t port = 0);
ClapEvent clap_note_choke(std::uint32_t time, std::int32_t note_id, std::int16_t key,
                          std::int16_t channel = 0, std::int16_t port = 0);
ClapEvent clap_note_expression(std::uint32_t time, std::int32_t expression_id,
                               std::int32_t note_id, std::int16_t key, double value,
                               std::int16_t channel = 0, std::int16_t port = 0);
ClapEvent clap_param_value(std::uint32_t time, clap_id param, double value,
                           std::int32_t note_id = -1, std::int16_t key = -1,
                           std::int16_t channel = -1, std::int16_t port = -1);
ClapEvent clap_param_mod(std::uint32_t time, clap_id param, double amount,
                         std::int32_t note_id = -1, std::int16_t key = -1,
                         std::int16_t channel = -1, std::int16_t port = -1);
ClapEvent clap_midi(std::uint32_t time, std::uint8_t status, std::uint8_t data1,
                    std::uint8_t data2, std::uint16_t port = 0);

class ClapPlugin
{
public:
    // Loads the library at `binary` (see clap_binary()), runs the entry point and
    // creates the plugin called `plugin_id`, or the first one if it is empty.
    // Throws std::runtime_error if anything fails.
    explicit ClapPlugin(const std::filesystem::path& binary, std::string_view plugin_id = {});
    ~ClapPlugin();
    ClapPlugin(const ClapPlugin&) = delete;
    ClapPlugin& operator=(const ClapPlugin&) = delete;

    const clap_plugin_descriptor_t& descriptor() const;
    std::vector<clap_param_info_t> params() const;
    double param_value(clap_id param) const;
    bool has_audio_input() const { return audio_inputs_ > 0; }

    // activate + start_processing; stereo, in blocks of up to `max_frames`.
    void start(double sample_rate = 48000.0, std::uint32_t max_frames = 512);
    void stop();

    // One process call of `frames` samples with `events` (sorted by time).
    // Returns the plugin's status.
    clap_process_status process(std::uint32_t frames, const std::vector<ClapEvent>& events = {});
    // The params.flush entry point, for a plugin that is not processing.
    void flush(const std::vector<ClapEvent>& events);

    std::vector<float>& input(std::size_t channel) { return input_[channel]; }
    const std::vector<float>& output(std::size_t channel) const { return output_[channel]; }

private:
    struct Library;
    std::unique_ptr<Library> library_;
    const clap_plugin_t* plugin_ = nullptr;
    const clap_plugin_params_t* params_ = nullptr;
    clap_host_t host_{};
    std::uint32_t audio_inputs_ = 0;
    bool started_ = false;
    std::vector<float> input_[2];
    std::vector<float> output_[2];
};

}  // namespace evenflow::test_plugins
