// SPDX-License-Identifier: AGPL-3.0-or-later

// The steps of the High quality stretchers that the next block needs are left for
// the time after the block before it, for any thread to do (PERF-1, ADR 0016).

#include "../../engine/src/high_quality_voice.hpp"
#include "stretch_rig.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/stretch.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <memory>
#include <numeric>
#include <span>
#include <string>
#include <thread>
#include <variant>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::stretch_rig;

namespace {

void do_steps(std::span<Stretcher* const> waiting)
{
    for (Stretcher* const stretcher : waiting) {
        stretcher->do_step();
    }
}

void launch_at_once(Rig& rig, std::size_t clip = 0)
{
    rig.play(1, [&](Tick now) { rig.player.launch(rig.clips[clip], now, LaunchQuantization::none()); });
}

// A clip that plays, launched again, changed for the other, stopped and launched
// once more, at three tempos.
void play_session(Rig& rig)
{
    launch_at_once(rig);
    rig.play(300);
    rig.transport.set_tempo(Tempo::from_bpm(117.0));
    rig.play(200);
    launch_at_once(rig, 1);
    rig.play(1);
    launch_at_once(rig, 0);
    launch_at_once(rig, 1);
    rig.play(150);
    rig.transport.set_tempo(Tempo::from_bpm(71.0));
    rig.play(150, [&](Tick now) { rig.player.stop(now, LaunchQuantization::none()); });
    rig.play(slow_bar_blocks, [&](Tick now) { rig.launch(0, now); });
    rig.play(900);
}

// What a Project's Engine plays at a device's pace, with time between its blocks.
struct Played {
    std::vector<float> left;
    double load_ahead = 0.0;
};

// Loops in High quality on an Engine with `threads` render threads, with a pause
// after each block. The tempo changes, edits take the graph and then tracks away,
// the device stops and starts with other blocks, and it all ends in mid-play.
Played play_project(std::size_t threads)
{
    constexpr std::size_t track_count = 6;
    const evenflow::test::TempFolder sources;
    const evenflow::test::TempFolder folder;
    Project project{folder.path()};
    project.set_launch_quantization(LaunchQuantization::none());
    std::vector<float> loop(48000);
    for (std::size_t n = 0; n < loop.size(); ++n) {
        loop[n] = 0.1F * std::sin(0.03F * static_cast<float>(n));
    }
    const auto file = sources.write("loop.wav", evenflow::test::float_wav_file(rate, {loop}));
    std::vector<TrackId> tracks;
    std::vector<ClipId> clips;
    for (std::size_t t = 0; t < track_count; ++t) {
        tracks.push_back(project.add_audio_track("Loop " + std::to_string(t)));
        clips.push_back(project.import_audio_clip(tracks.back(), 0, file, true).id);
        project.set_clip_stretch_mode(project.clip_at(tracks.back(), 0), StretchMode::high_quality);
    }

    Played played;
    const auto engine = std::make_unique<Engine>();
    engine->set_render_threads(threads);
    engine->transport().set_tempo(Tempo::from_bpm(101.0));
    engine->update(project);
    const auto play = [&](std::size_t blocks, std::uint32_t frames) {
        std::array<float, 256> left{};
        std::array<float, 256> right{};
        std::array<float*, 2> outputs{left.data(), right.data()};
        for (std::size_t n = 0; n < blocks; ++n) {
            engine->process(AudioBlock{.inputs = {}, .outputs = outputs, .frames = frames});
            played.left.insert(played.left.end(), left.begin(), left.begin() + frames);
            std::this_thread::sleep_for(std::chrono::microseconds(n % 8 == 0 ? 2000 : 50));
        }
        played.load_ahead = std::max(played.load_ahead, engine->performance().load_ahead());
    };
    engine->prepare(AudioFormat{.sample_rate = rate, .max_block_frames = 256});
    REQUIRE(engine->render_threads() == threads);
    for (std::size_t t = 0; t < track_count; ++t) {
        REQUIRE(engine->launch_clip(tracks[t], clips[t]));
    }
    play(150, 128);
    engine->transport().set_tempo(Tempo::from_bpm(87.0));
    play(50, 128);
    project.set_clip_stretch_mode(project.clip_at(tracks[0], 0), StretchMode::repitch);
    engine->update(project);
    play(50, 128);
    project.remove_track(tracks[1]);
    project.remove_track(tracks[2]);
    engine->update(project);
    play(50, 128);
    engine->release();
    engine->prepare(AudioFormat{.sample_rate = rate, .max_block_frames = 64});
    play(100, 64);
    return played;
}

} // namespace

TEST_CASE("What a stretched clip's next block needs is left for the time before it",
          "[engine][PERF-1]")
{
    Rig rig;
    rig.after_block = do_steps;
    launch_at_once(rig);
    rig.play(3 * slow_bar_blocks); // round its loop more than once
    // Its blocks take no step themselves, and leave no more than one.
    CHECK(std::all_of(rig.stepped.begin() + 1, rig.stepped.end(), [](int n) { return n == 0; }));
    CHECK(*std::ranges::max_element(rig.left_over) == 1);
    // About every other block needs one: none is done that is not used.
    const int left = std::accumulate(rig.left_over.begin(), rig.left_over.end(), 0);
    const auto blocks = static_cast<double>(rig.left_over.size());
    CHECK(left > 0.4 * blocks);
    CHECK(left < 0.7 * blocks);
}

TEST_CASE("A step that nobody did in time is done in the block", "[engine][PERF-1]")
{
    Rig rig;
    launch_at_once(rig);
    rig.play(400);
    CHECK(std::all_of(rig.stepped.begin() + 1, rig.stepped.end(), [](int n) { return n <= 1; }));
    CHECK(std::accumulate(rig.stepped.begin() + 1, rig.stepped.end(), 0) > 100);
}

TEST_CASE("A launch that waits leaves its steps too", "[engine][PERF-1][AUD-34]")
{
    Rig rig;
    rig.after_block = do_steps;
    rig.play(slow_bar_blocks, [&](Tick now) { rig.launch(0, now + 1); });
    rig.play(200);
    CHECK(rig.player.playing() == ClipId{1});
    CHECK(std::ranges::all_of(rig.stepped, [](int n) { return n == 0; }));
}

TEST_CASE("The sound is the same whoever does the steps, and whenever", "[engine][PERF-1][RT-3]")
{
    Rig in_the_block;
    play_session(in_the_block);

    Rig ahead;
    ahead.after_block = do_steps;
    play_session(ahead);
    CHECK(std::ranges::any_of(ahead.heard, [](float sample) { return sample != 0.0F; }));
    CHECK(ahead.heard == in_the_block.heard);

    // On a thread that is often still at it when the next block comes.
    Rig side_by_side;
    slow_step_us = 100;
    std::thread worker;
    side_by_side.after_block = [&](std::span<Stretcher* const> waiting) {
        if (worker.joinable()) {
            worker.join();
        }
        worker = std::thread([list = std::vector(waiting.begin(), waiting.end())] {
            do_steps(list);
        });
        std::this_thread::sleep_for(std::chrono::microseconds(30));
    };
    play_session(side_by_side);
    worker.join();
    CHECK(side_by_side.heard == in_the_block.heard);
}

TEST_CASE("Whether a clip leaves a step does not depend on the last one being done",
          "[engine][PERF-1]")
{
    const double ticks_per_frame = static_cast<double>(bar) / (bar_frames * 1.2);
    for (const bool done : {false, true}) {
        Rig rig;
        const auto& node = std::get<AudioClipNode>(rig.clips[0].content);
        Voice voice{.audio = node.audio.get(), .clip = ClipId{1}, .plan = node.plan.get()};
        Stretcher& stretcher = *rig.stretchers->take();
        start_high_quality(voice, stretcher, node.plan->start_tick, false);
        // A step makes far less than such a block needs.
        constexpr std::size_t long_block = 4096;
        while (!prepare_high_quality(voice, long_block, ticks_per_frame)) {
        }
        (void)stretcher.take_output(stretcher.output_aside());
        REQUIRE(stretcher.step_left());
        const int before = steps;
        if (done) {
            stretcher.do_step();
        }
        feed_ahead(voice, long_block, ticks_per_frame);
        CHECK(stretcher.step_left() == !done); // the same one, or none
        stretcher.finish_step();
        CHECK(steps == before + 1);
        clear_voice(voice);
    }
}

TEST_CASE("A clip that stops leaves no step behind", "[engine][PERF-1]")
{
    Rig rig;
    for (int round = 0; round < 8; ++round) {
        launch_at_once(rig, static_cast<std::size_t>(round % 2));
        rig.play(static_cast<std::size_t>(3 + round));
    }
    rig.play(10, [&](Tick now) { rig.player.stop(now, LaunchQuantization::none()); });
    CHECK(rig.player.idle());
    CHECK(rig.left_over.back() == 0);
    std::vector<Stretcher*> taken;
    while (Stretcher* const stretcher = rig.stretchers->take()) {
        CHECK_FALSE(stretcher->step_left());
        CHECK(stretcher->output_aside() == 0);
        taken.push_back(stretcher);
    }
    CHECK(taken.size() == StretcherPool::size);
    for (Stretcher* const stretcher : taken) {
        StretcherPool::give_back(stretcher);
    }
}

TEST_CASE("A change of tempo reaches a stretched clip a block later at most",
          "[engine][PERF-1][AUD-33]")
{
    // The clip's own tempo is 120 BPM. Steps come every second block or so, and
    // one may have been left already when the tempo changes.
    for (std::size_t moment = 0; moment < 6; ++moment) {
        Rig rig;
        rig.after_block = do_steps;
        launch_at_once(rig);
        rig.play(200 + moment);
        CHECK(last_ratio == Catch::Approx(1.2).epsilon(0.01));
        rig.transport.set_tempo(Tempo::from_bpm(80.0));
        std::size_t blocks = 0;
        while (last_ratio < 1.4 && blocks < 20) {
            rig.play(1);
            ++blocks;
        }
        INFO("changed after " << 200 + moment << " blocks");
        CHECK(blocks <= 3);
    }
}

TEST_CASE("The Engine has its render threads work ahead between blocks",
          "[engine][PERF-1][RT-3][RT-4]")
{
    const Played alone = play_project(1);
    const Played helped = play_project(4);
    CHECK(std::ranges::any_of(alone.left, [](float sample) { return sample != 0.0F; }));
    CHECK(helped.left == alone.left);
    CHECK(alone.load_ahead == 0.0); // there is nobody to do it
    CHECK(helped.load_ahead > 0.0);
}

TEST_CASE("Two clips are got ready side by side and each starts at once", "[engine][PERF-1][AUD-34]")
{
    // The block where each clip starts costs no more than the ones around it, and it
    // sounds as it does when it is the only one got ready.
    constexpr std::size_t lead = 200; // blocks
    const double ticks_per_frame = static_cast<double>(bar) / (bar_frames * 1.2);
    const auto play = [&](bool both, std::size_t first) {
        Rig rig;
        const auto audio = [&](std::size_t clip) -> const AudioClipNode& {
            return std::get<AudioClipNode>(rig.clips[clip].content);
        };
        AudioPlayer player;
        std::vector<float> heard;
        const auto block = [&](std::size_t left_of_first, std::size_t left_of_second) {
            std::array<double, block_frames> left{};
            std::array<double, block_frames> right{};
            player.render(left.data(), right.data(), block_frames, fade_frames, ticks_per_frame);
            player.feed_ahead(block_frames, ticks_per_frame);
            if (left_of_first > 0 && (both || first == 0)) {
                player.prepare(0, rig.clips[0].id, audio(0), block_frames,
                               left_of_first * block_frames, ticks_per_frame);
            }
            if (left_of_second > 0 && (both || first == 1)) {
                player.prepare(1, rig.clips[1].id, audio(1), block_frames,
                               left_of_second * block_frames, ticks_per_frame);
            }
            for (const double sample : left) {
                heard.push_back(static_cast<float>(sample));
            }
        };
        for (std::size_t n = lead; n > 0; --n) {
            block(n, n);
        }
        CHECK((player.prepared(1 - first).audio != nullptr) == both);
        const int before = pushes;
        player.start(rig.clips[first].id, audio(first), fade_frames);
        CHECK(player.prepared(first).audio == nullptr);
        CHECK((player.prepared(1 - first).audio != nullptr) == both); // still ready
        block(0, 0);
        CHECK(pushes - before <= 2);
        for (std::size_t n = 0; n < 50; ++n) {
            block(0, 0);
        }
        return heard;
    };
    for (const std::size_t first : {0U, 1U}) {
        CAPTURE(first);
        CHECK(play(true, first) == play(false, first));
    }
}
