// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The engine between a loopback and an open Project, for the tests that record what comes in.

#include "../engine/wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/record_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace evenflow::test {

using namespace evenflow::app;
using namespace evenflow::engine;
using State = RecordModel::State;

inline constexpr Tick beat = ticks_per_quarter_note;
inline constexpr std::size_t second = 48'000;

// The engine between a loopback and a Project: channel 0 is Main's left, which comes back.
class Bench final : public AudioCallback {
public:
    TempFolder folder;
    Engine engine;
    std::vector<float> sent;     // on channel 0
    std::vector<float> came_in;  // the same
    std::vector<float> by_hand;  // comes in too, from the next block on
    std::unique_ptr<ProjectSession> session;
    std::unique_ptr<LoopbackDevice> device;
    TrackId song{};
    std::uint64_t started = 0; // the device's frame on which start() let it play

    explicit Bench(std::uint32_t buffer = 128, const LoopbackDevice::Latency& latency = {},
                   std::uint64_t correction = 0, const std::function<void(Bench&)>& setup = {})
        : correction_(correction)
    {
        evenflow::test::set_hardware_inputs(engine, {{.name = "Mic", .left = 0, .right = {}},
                                    {.name = "Line", .left = 1, .right = {}},
                                    {.name = "Both", .left = 2, .right = 3}});
        session = std::make_unique<ProjectSession>(engine, folder.path() / "song");
        session->set_round_trip([this](const std::vector<std::uint32_t>&) {
            return std::uint64_t{device->input_latency_frames()} + device->output_latency_frames()
                   + correction_;
        });
        session->set_output_latency([this] {
            return std::uint64_t{device->output_latency_frames()};
        });
        open(buffer, latency);
        (void)session->editor().edit("Set up", [&] {
            song = project().add_audio_track("Song");
            project().set_track_pan(song, -1.0); // where the gain is exactly 1 (MIX-2)
            if (setup) {
                setup(*this);
            }
        });
        run(2 * std::size_t{buffer});
    }
    ~Bench() override
    {
        device->stop();
        session.reset();
    }
    Bench(const Bench&) = delete;
    Bench& operator=(const Bench&) = delete;
    Bench(Bench&&) = delete;
    Bench& operator=(Bench&&) = delete;

    // Without a latency the device tells of the one block there is always.
    void open(std::uint32_t buffer, LoopbackDevice::Latency latency = {})
    {
        if (latency.input + latency.output + latency.hidden == 0) {
            latency.input = buffer;
        }
        device = std::make_unique<LoopbackDevice>(*this,
                                                  AudioFormat{.sample_rate = 48000.0,
                                                              .max_block_frames = buffer,
                                                              .input_channels = 4,
                                                              .output_channels = 2,
                                                              .midi_output_ports = 1,
                                                              .midi_input_ports = 1},
                                                  latency);
        device->start();
    }

    void prepare(const AudioFormat& format) override { engine.prepare(format); }
    void release() noexcept override { engine.release(); }
    void process(const AudioBlock& block) noexcept override
    {
        std::vector<float> in(block.inputs[0], block.inputs[0] + block.frames);
        const std::size_t played = std::min(in.size(), by_hand.size());
        std::transform(in.begin(), in.begin() + static_cast<std::ptrdiff_t>(played),
                       by_hand.begin(), in.begin(), std::plus<>{});
        by_hand.erase(by_hand.begin(), by_hand.begin() + static_cast<std::ptrdiff_t>(played));
        came_in.insert(came_in.end(), in.begin(), in.end());
        // The stereo input gets the same on both sides.
        const std::array<const float*, 4> inputs{in.data(), block.inputs[1], in.data(), in.data()};
        AudioBlock changed = block;
        changed.inputs = inputs;
        engine.process(changed);
        sent.insert(sent.end(), block.outputs[0], block.outputs[0] + block.frames);
    }

    Project& project() { return session->project(); }
    RecordModel& record() { return session->recorder(); }
    // As the app does: it looks after the recording while the audio goes on.
    // The recorder has memory for ten seconds, which pass here in a few milliseconds: less than
    // its thread may take to have a turn on a busy machine.
    void keep_with_disk()
    {
        const auto since = std::chrono::steady_clock::now();
        while (record().behind_disk() > 3 * second
               && std::chrono::steady_clock::now() - since < std::chrono::seconds(5)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    void run(std::size_t frames)
    {
        while (frames > 0) {
            const std::size_t part = std::min<std::size_t>(frames, 2'048);
            session->editor().poll();
            device->step(part);
            session->poll_recordings();
            keep_with_disk();
            frames -= part;
        }
    }
    void run_until(const std::function<bool()>& there)
    {
        // By the clock, as some of it is up to a thread that writes files: under a sanitizer on a
        // busy machine that takes seconds.
        const auto since = std::chrono::steady_clock::now();
        bool come = there();
        while (!come && std::chrono::steady_clock::now() - since < std::chrono::seconds(30)) {
            run(256);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            come = there();
        }
        REQUIRE(come);
    }
    // Every beat of the Song from there on has a click of one sample: a file of a second.
    void clicks(Tick from, int many)
    {
        const std::filesystem::path file = folder.path() / "click.wav";
        std::vector<float> sound(1'000, 0.0f);
        sound[0] = 0.5f;
        write_file(file, float_wav_file(48'000, {sound}));
        (void)session->editor().edit("Clicks", [&] {
            for (int n = 0; n < many; ++n) {
                TimelineClip click = project().read_audio_clip(file, false, MediaStorage::copy);
                click.clip.audio()->declick = false;
                (void)project().place_clip(song, std::move(click), from + n * beat);
            }
        });
    }
    // Something else on each sample.
    std::vector<float> noise(Tick from, std::size_t frames)
    {
        std::minstd_rand random(5);
        std::uniform_real_distribution<float> level(-0.5f, 0.5f);
        std::vector<float> sound(frames);
        std::ranges::generate(sound, [&] { return level(random); });
        const std::filesystem::path file = folder.path() / "noise.wav";
        write_file(file, float_wav_file(48'000, {sound}));
        (void)session->editor().edit("Noise", [&] {
            TimelineClip clip = project().read_audio_clip(file, false, MediaStorage::copy);
            clip.clip.audio()->declick = false;
            (void)project().place_clip(song, std::move(clip), from);
        });
        return sound;
    }
    // An armed track that takes the input, and is not heard: the loopback would go round.
    TrackId armed(const std::string& name, const std::string& input)
    {
        TrackId track{};
        (void)session->editor().edit("Add Track", [&] {
            track = project().add_audio_track(name);
            project().set_hardware_input(track, input);
            project().set_input_monitor(track, InputMonitor::off);
            project().set_track_pan(track, -1.0);
        });
        run(1);
        engine.recorder().arm(track, true);
        return track;
    }
    void start()
    {
        record().toggle();
        started = device->frames_run();
        REQUIRE(engine.transport().play());
        run(256);
        REQUIRE(record().state() == State::records);
    }
    RecordModel::Result stop()
    {
        engine.transport().stop();
        std::optional<RecordModel::Result> result;
        run_until([&] { return (result = record().take_result()).has_value(); });
        return *result;
    }
    const std::vector<TimelineClip>& clips(TrackId track) { return project().track(track).timeline; }

private:
    std::uint64_t correction_;
};

inline const AudioClip& audio(const TimelineClip& clip)
{
    REQUIRE(clip.clip.audio() != nullptr);
    REQUIRE(clip.clip.audio()->audio != nullptr);
    return *clip.clip.audio();
}

// The frame of the file on which the clip is at that tick of the song.
inline double frame_at(const TimelineClip& clip, Tick tick)
{
    const AudioClip& of = audio(clip);
    const AnchorMap map(of.anchors, 1.0, frames_per_tick(48'000, of.source_tempo), 48'000);
    std::size_t hint = 0;
    return map.frame_at(static_cast<double>(tick - clip.position + of.start_tick), hint);
}

inline std::vector<std::size_t> clicks_in(std::span<const float> sound)
{
    std::vector<std::size_t> found;
    for (std::size_t n = 0; n < sound.size(); ++n) {
        if (std::abs(sound[n]) > 0.25f) {
            found.push_back(n);
        }
    }
    return found;
}

} // namespace evenflow::test
