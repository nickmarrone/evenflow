// SPDX-License-Identifier: AGPL-3.0-or-later

// Plugins in an export (EXP-12, EXP-14): told that they do not run in real time, in the
// state they are in, waited for, and named if they fail.

#include "../engine/wav_writer.hpp"
#include "../support/samples.hpp"
#include "playback_support.hpp"
#include "plugin_state_support.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/timeline_export.hpp>

#include "common/plugin_spec.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <ranges>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::found_plugin;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using evenflow::test::test_clip;
using evenflow::test::plugin_state::gain_of;
using namespace std::chrono_literals;

namespace {

constexpr std::uint32_t block = 512;
constexpr Tick bar = 4 * ticks_per_quarter_note;

struct Rig {
    tp::ScopedLog log; // before the Sandboxes start
    TempFolder files;
    TempFolder out;
    Project project{files.path() / "Project", 1};
    TrackId track = project.add_audio_track("Voice");
    PluginHosting hosting;
    Engine engine;

    explicit Rig(PluginInfo plugin)
        : hosting{.sandbox = EVENFLOW_SANDBOX,
                  .plugins = {std::move(plugin)},
                  .wait = 10s,
                  .loading = PluginLoading::blocking}
    {
        const auto file = files.write("clip.wav", float_wav_file(48000, test_clip(96000)));
        const ClipId clip = project.import_audio_clip(track, 0, file).id;
        project.place_clip(track, project.as_on_timeline(clip), 0);
        engine.plugins().set_hosting(hosting);
    }
    [[nodiscard]] ExportSettings settings(Tick to) const
    {
        return {.files = {{out.path() / "Main.wav"}}, .to = to, .block_frames = block,
                .hosting = hosting};
    }
    [[nodiscard]] std::size_t logged(const char* kind) const
    {
        return tp::events_of_kind(tp::read_recorder_log(log.path()), kind).size();
    }
};

void wait_for(const TimelineExport& made)
{
    while (made.running()) {
        std::this_thread::sleep_for(1ms);
    }
}

} // namespace

TEST_CASE("An export has the plugins as they are, tells them that they run offline and takes "
          "their latency off",
          "[engine][EXP-3][EXP-12][EXP-13][EXP-14][test_plugins][TEST-5][TEST-17]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    Rig rig(found_plugin(tp::Kind::latent_effect, format));
    const DeviceId effect = rig.project.add_plugin_effect(rig.track, rig.hosting.plugins[0]);
    rig.engine.transport().set_tempo(rig.project.tempo());
    OfflineRenderer renderer(rig.engine, {.sample_rate = 48000.0, .max_block_frames = block,
                                          .output_channels = 2});
    rig.engine.update(rig.project);
    // A value that no file has.
    REQUIRE(rig.engine.plugins().set_parameter(effect, tp::param_gain,
                                               format == tp::Format::clap ? -9.0 : 0.5));
    (void)renderer.render(block);
    const double gain = gain_of(rig.engine, effect);
    CHECK(rig.logged("offline") == 0);

    ExportSettings settings = rig.settings(bar);
    settings.plugin_states.emplace(effect, rig.engine.plugins().states_to_copy(effect));
    TimelineExport made(rig.project, settings);
    wait_for(made);
    REQUIRE(made.failure() == "");
    REQUIRE(made.state() == TimelineExport::State::done);
    CHECK(rig.logged("offline") >= 1);

    CHECK(gain_of(rig.engine, effect) == gain);
    REQUIRE(rig.engine.transport().play());
    const std::size_t late = rig.engine.compensated_latency();
    REQUIRE(late > 0);
    const AudioData file = read_audio_file(settings.files[0].path);
    RenderedChannels heard = renderer.render(file.frames() + late);
    for (std::size_t channel = 0; channel < 2; ++channel) {
        CHECK(std::ranges::equal(file.channel(channel),
                                 heard[channel] | std::views::drop(late)));
    }
}

TEST_CASE("A plugin that crashes ends an export, which names it",
          "[engine][EXP-11][EXP-14][test_plugins][TEST-5]")
{
    Rig rig(found_plugin(tp::Kind::crash));
    // An instrument.
    const DeviceId crash =
        rig.project.set_instrument(rig.project.add_midi_track("Keys"), rig.hosting.plugins[0]);
    rig.project.set_automation(PluginParameterDestination{crash, tp::param_crash},
                               {{.tick = 0, .value = 0.0},
                                {.tick = bar / 2, .value = 0.0},
                                {.tick = bar / 2, .value = 1.0}});
    ExportSettings settings = rig.settings(bar);
    settings.plugin_limit = 500ms;
    TimelineExport made(rig.project, settings);
    wait_for(made);
    CHECK(rig.logged("crash") == 1);
    REQUIRE(made.state() == TimelineExport::State::failed);
    CHECK(made.failure()
          == "\"" + rig.hosting.plugins[0].name + "\" on \"Keys\" crashed or did not answer.");
    CHECK(std::filesystem::is_empty(rig.out.path()));
}
