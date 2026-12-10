// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Minimal VST3 host glue for tests: loads a module with the SDK's hosting
// classes, creates its component and controller, and drives it block by block
// with events and parameter changes the test builds. It is not the Sandbox's
// host; it only exists until one does.

#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivstcomponent.h>
#include <pluginterfaces/vst/ivsteditcontroller.h>
#include <pluginterfaces/vst/ivstevents.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace evenflow::test_plugins {

using Vst3Event = Steinberg::Vst::Event;

// Event builders. `offset` is the sample offset in the block; -1 is "no id".
Vst3Event vst3_note_on(std::int32_t offset, std::int32_t note_id, std::int16_t channel,
                       std::int16_t pitch, float velocity);
Vst3Event vst3_note_off(std::int32_t offset, std::int32_t note_id, std::int16_t channel,
                        std::int16_t pitch, float velocity);
Vst3Event vst3_note_expression(std::int32_t offset, std::int32_t note_id, std::uint32_t type_id,
                               double value);
Vst3Event vst3_poly_pressure(std::int32_t offset, std::int32_t note_id, std::int16_t channel,
                             std::int16_t pitch, float pressure);

// One point of a parameter change queue: a normalised value at a sample offset.
struct Vst3ParamPoint
{
    std::uint32_t param;
    std::int32_t offset;
    double normalized;
};

struct Vst3ParamInfo
{
    std::uint32_t id;
    std::string title;
    std::string units;
    std::int32_t step_count;
    double default_normalized;
    std::int32_t flags;
};

class Vst3Plugin
{
public:
    // Loads the module at `bundle`, finds its audio effect class and creates the
    // component and controller. Throws std::runtime_error if anything fails.
    explicit Vst3Plugin(const std::filesystem::path& bundle);
    ~Vst3Plugin();
    Vst3Plugin(const Vst3Plugin&) = delete;
    Vst3Plugin& operator=(const Vst3Plugin&) = delete;

    const std::string& class_name() const { return class_name_; }
    const std::string& sub_categories() const { return sub_categories_; }
    bool has_audio_input() const { return audio_inputs_ > 0; }
    bool has_event_input() const { return event_inputs_ > 0; }

    std::vector<Vst3ParamInfo> params() const;
    double param_normalized(std::uint32_t id) const;
    double to_plain(std::uint32_t id, double normalized) const;

    // setupProcessing + setActive + setProcessing; stereo, blocks of up to `max_frames`.
    void start(double sample_rate = 48000.0, std::int32_t max_frames = 512);
    void stop();

    // One process call of `frames` samples. Points are grouped into one queue per
    // parameter, in the order given.
    void process(std::int32_t frames, const std::vector<Vst3Event>& events = {},
                 const std::vector<Vst3ParamPoint>& changes = {});

    // The component's saved state, and loading one (also told to the controller).
    std::vector<char> get_state() const;
    void set_state(const std::vector<char>& state);

    std::vector<float>& input(std::size_t channel) { return input_[channel]; }
    const std::vector<float>& output(std::size_t channel) const { return output_[channel]; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::string class_name_;
    std::string sub_categories_;
    std::int32_t audio_inputs_ = 0;
    std::int32_t event_inputs_ = 0;
    bool started_ = false;
    std::vector<float> input_[2];
    std::vector<float> output_[2];
};

}  // namespace evenflow::test_plugins
