// SPDX-License-Identifier: AGPL-3.0-or-later

// Macros of Stacks (MAC-1 to MAC-5): in the document, and as Sources and Destinations in
// the playing graph.

#include "wav_writer.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using evenflow::test::mappings_of;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
constexpr std::size_t settled_after = 2880; // 60 ms: every ramp has ended

// A track that plays a steady sound through an Effect Stack with a Layer.
struct Song {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    OfflineRenderer renderer{engine, stereo};
    TrackId track{};
    ClipId clip{};
    DeviceId stack{};
    LayerId layer{};

    Song()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        track = project.add_audio_track("Audio");
        const std::vector<std::vector<float>> sound(2, std::vector<float>(480000, 0.5f));
        const auto file = sources.write("sound.wav", float_wav_file(48000, sound));
        clip = project.import_audio_clip(track, 0, file).id;
        stack = project.add_device(track, StackDevice::of(StackRole::effect));
        layer = project.add_layer(track, stack);
    }
    MacroId macro(std::size_t n) const { return macros(stack)[n].id; }
    const std::vector<Macro>& macros(DeviceId of) const
    {
        return project.track(track).device<StackDevice>(of)->macros;
    }
    void set(MacroId id, double value)
    {
        Macro changed = *project.macro(id);
        changed.value = value;
        project.set_macro(changed);
    }
    AmountId map(const ModulationSource& from, const ModulationDestination& to, double low,
                 double high)
    {
        const AmountId amount = project.add_offset(from, to, 1.0);
        project.set_amount_range(amount, low, high);
        return amount;
    }
    void play()
    {
        engine.update(project);
        REQUIRE(engine.launch_clip(track, clip));
    }
    double settled()
    {
        (void)renderer.render(settled_after);
        return static_cast<double>(renderer.render(64)[0].back());
    }
};

} // namespace

TEST_CASE("A new Stack has 8 Macros, and can have up to 16", "[engine][MAC-1][MAC-2][PRJ-2]")
{
    Song song;
    REQUIRE(song.macros(song.stack).size() == 8);
    const std::vector<Macro> all = song.macros(song.stack);
    for (std::size_t n = 0; n < all.size(); ++n) {
        CHECK(all[n].id != MacroId{});
        CHECK(all[n].value == 0.0);
        CHECK(std::ranges::count(all, all[n].id, &Macro::id) == 1);
    }
    CHECK(is_unipolar(ModulationSource{all[0].id}));

    const Macro named{.id = all[2].id,
                      .name = "Air",
                      .colour = Colour{.red = 10, .green = 20, .blue = 30},
                      .value = 0.25,
                      .default_value = 0.5};
    song.project.set_macro(named);
    CHECK(*song.project.macro(named.id) == named);
    for (const double beyond : {-0.1, 1.1, std::nan("")}) {
        Macro wrong = named;
        wrong.value = beyond;
        CHECK_THROWS_AS(song.project.set_macro(wrong), std::invalid_argument);
        wrong = named;
        wrong.default_value = beyond;
        CHECK_THROWS_AS(song.project.set_macro(wrong), std::invalid_argument);
    }
    for (int n = 0; n < 8; ++n) {
        (void)song.project.add_macro(song.track, song.stack);
    }
    CHECK(song.macros(song.stack).size() == 16);
    CHECK_THROWS_AS(song.project.add_macro(song.track, song.stack), std::invalid_argument);

    (void)song.map(named.id, TrackPanDestination{song.track}, -1.0, 1.0);
    (void)song.map(all[0].id, MacroDestination{all[1].id}, 0.0, 1.0);
    const std::string document = project_document(song.project);
    const Project opened = read_project_document(document, song.project.folder());
    CHECK(opened.track(song.track).devices == song.project.track(song.track).devices);
    CHECK(opened.amounts() == song.project.amounts());
    CHECK(project_document(opened) == document);

    // Its mappings go with it.
    song.project.remove_macro(named.id);
    CHECK(song.project.macro(named.id) == nullptr);
    CHECK(mappings_of(song.project).size() == 1);
    song.project.remove_macro(all[1].id);
    CHECK(mappings_of(song.project).empty());
    CHECK_THROWS_AS(song.project.remove_macro(all[1].id), std::out_of_range);

    // The engine's own copy keeps up with a Macro that is moved.
    Project playing = song.project;
    song.set(all[0].id, 0.75);
    playing.take_mixer_from(song.project);
    CHECK(playing.macro(all[0].id)->value == 0.75);
}

TEST_CASE("A copy's Macros drive the copy", "[engine][MAC-1][MOD-11]")
{
    Song song;
    const DeviceId inner =
        song.project.add_device_to_layer(song.layer, StackDevice::of(StackRole::effect));
    const LayerId within = song.project.add_layer(song.track, inner);
    const MacroId from = song.macros(inner)[0].id;
    (void)song.map(from, LayerSettingDestination{within, LayerSetting::pan}, -1.0, 1.0);

    const auto copied = [&](const std::vector<Device>& devices, LayerId of) {
        const auto& layer = *find_layer(devices, of);
        const auto& stack = std::get<StackDevice>(layer.devices.front());
        const ModulationAmount amount = mappings_of(song.project).back();
        CHECK(stack.macros[0].id != from);
        CHECK(amount.source == ModulationSource{stack.macros[0].id});
        CHECK(amount.destination
              == ModulationDestination{
                  LayerSettingDestination{stack.layers[0].id, LayerSetting::pan}});
    };
    SECTION("of its track")
    {
        const TrackId copy = song.project.duplicate_track(song.track);
        const auto& devices = song.project.track(copy).devices;
        copied(devices, std::get<StackDevice>(devices.front()).layers[0].id);
    }
    SECTION("of the Layer that holds its Stack")
    {
        const LayerId copy = song.project.duplicate_layer(song.layer);
        copied(song.project.track(song.track).devices, copy);
    }
    CHECK(mappings_of(song.project).size() == 2);
}

TEST_CASE("A Macro moves what it drives in the same block, without steps",
          "[engine][MAC-4][MAC-5][RT-1]")
{
    Song song;
    const MacroId macro = song.macro(0);
    (void)song.map(macro, LayerSettingDestination{song.layer, LayerSetting::volume}, -12.0, 0.0);
    song.set(macro, 1.0);
    song.play();
    const double loud = song.settled();
    REQUIRE(loud > 0.1);
    const double quiet = db_to_gain(-12.0) * loud;

    // Moved at once from end to end, as a control is, with no new graph.
    song.set(macro, 0.0);
    song.engine.update_mixer(song.project);
    float last = static_cast<float>(loud);
    float most = 0.0f;
    bool in_first_block = false;
    for (int block = 0; block < 30; ++block) {
        const RenderedChannels heard = song.renderer.render(64);
        for (const float sample : heard[0]) {
            most = std::max(most, std::abs(sample - last));
            last = sample;
        }
        in_first_block = in_first_block || (block == 0 && last < 0.99f * static_cast<float>(loud));
    }
    CHECK(in_first_block);
    CHECK(static_cast<double>(last) == Approx(quiet));
    CHECK(static_cast<double>(most) < loud / 50.0);

    // By a square LFO, on the Macro: the volume is at both ends in turn.
    const ModulatorId lfo = song.project.add_lfo(song.track);
    Lfo settings;
    settings.waveform = LfoWaveform::square;
    settings.rate_hz = 20.0;
    song.project.set_lfo(lfo, settings);
    (void)song.map(lfo, MacroDestination{macro}, 0.0, 1.0);
    song.engine.update(song.project);
    (void)song.renderer.render(4800);
    const RenderedChannels heard = song.renderer.render(9600);
    CHECK(static_cast<double>(*std::ranges::min_element(heard[0])) == Approx(quiet));
    CHECK(static_cast<double>(*std::ranges::max_element(heard[0])) == Approx(loud));
    CHECK(song.engine.modulated(MacroDestination{macro}));
}

TEST_CASE("An outer Stack's Macro drives an inner one's", "[engine][MAC-4][MAC-5]")
{
    Song song;
    const DeviceId inner =
        song.project.add_device_to_layer(song.layer, StackDevice::of(StackRole::effect));
    const LayerId within = song.project.add_layer(song.track, inner);
    const MacroId outer_macro = song.macro(0);
    const MacroId inner_macro = song.macros(inner)[0].id;
    (void)song.map(outer_macro, MacroDestination{inner_macro}, 0.0, 1.0);
    (void)song.map(inner_macro, LayerSettingDestination{within, LayerSetting::volume}, -12.0, 0.0);
    song.set(outer_macro, 1.0);
    song.play();
    const double loud = song.settled();
    song.set(outer_macro, 0.0);
    song.engine.update_mixer(song.project);
    // Down both mappings in the block it is moved in.
    CHECK(song.renderer.render(64)[0].back() < 0.99f * static_cast<float>(loud));
    CHECK(song.settled() == Approx(db_to_gain(-12.0) * loud));

    // A loop goes by the block before, and settles.
    (void)song.map(inner_macro, MacroDestination{outer_macro}, 1.0, 1.0);
    song.engine.update(song.project);
    CHECK(song.settled() == Approx(loud));
}

TEST_CASE("Main's Stacks have Macros too", "[engine][MAC-1][MAC-3]")
{
    Song song;
    const DeviceId stack =
        song.project.add_device(main_track, StackDevice::of(StackRole::effect));
    const LayerId layer = song.project.add_layer(main_track, stack);
    const MacroId macro = song.project.main().device<StackDevice>(stack)->macros[3].id;
    song.play();
    const double before = song.settled();
    // Over the whole range, the Macro where the volume is: nothing changes.
    const LayerSettingDestination volume{layer, LayerSetting::volume};
    song.set(macro, DestinationRange::volume().travel_of_setting(0.0));
    (void)song.map(macro, volume, MixerStrip::min_volume_db, MixerStrip::max_volume_db);
    song.engine.update(song.project);
    const RenderedChannels heard = song.renderer.render(4800);
    CHECK(static_cast<double>(*std::ranges::min_element(heard[0])) == Approx(before));
    CHECK(static_cast<double>(*std::ranges::max_element(heard[0])) == Approx(before));
}
