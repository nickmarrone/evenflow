// SPDX-License-Identifier: AGPL-3.0-or-later

// Effect Stacks (STK-1, STK-3..5, STK-10, STK-11): Layers in the document, and in the
// chains the engine plays. A crash in one Layer is in
// tests/plugins/effect_stack_plugin_test.cpp.

#include "wav_writer.hpp"
#include "../support/mappings.hpp"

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
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using evenflow::test::mappings_of;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
constexpr std::size_t settled_after = 2880; // 60 ms: every ramp has ended
using Channels = std::vector<std::vector<float>>;

Channels steady(float left, float right)
{
    return {std::vector<float>(96000, left), std::vector<float>(96000, right)};
}

Channels impulse(float height)
{
    Channels sides(2, std::vector<float>(48000, 0.0f));
    sides[0][0] = height;
    sides[1][0] = height;
    return sides;
}

// A track playing a clip, and its Stacks.
struct Song {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    OfflineRenderer renderer{engine, stereo};
    TrackId track{};
    ClipId clip{};

    explicit Song(const Channels& sound)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        track = project.add_audio_track("Audio");
        const auto file = sources.write("sound.wav", float_wav_file(48000, sound));
        clip = project.import_audio_clip(track, 0, file).id;
    }
    DeviceId add_stack() { return project.add_device(track, StackDevice{}); }
    LayerId add_layer(DeviceId stack) { return project.add_layer(track, stack); }
    void play()
    {
        engine.update(project);
        REQUIRE(engine.launch_clip(track, clip));
    }
    RenderedChannels render(std::size_t frames) { return renderer.render(frames); }
    std::pair<double, double> settled()
    {
        (void)render(settled_after);
        const RenderedChannels heard = render(64);
        return {static_cast<double>(heard[0].back()), static_cast<double>(heard[1].back())};
    }
    void set_strip(LayerId layer, auto change)
    {
        MixerStrip strip = project.layer(layer)->strip;
        change(strip);
        project.set_layer_strip(layer, strip);
    }
};

// What the track plays of a steady sound, with or without what `build` adds.
std::pair<double, double> heard(const auto& build)
{
    Song song(steady(0.25f, -0.5f));
    build(song);
    song.play();
    return song.settled();
}

// A compressor that changes nothing but delays the sound by its look-ahead.
EffectDevice late_compressor()
{
    EffectDevice compressor = EffectDevice::of(EffectKind::compressor);
    compressor.values[CompressorSetting::ratio] = 1.0;
    compressor.values[CompressorSetting::makeup_auto] = 0.0;
    compressor.values[CompressorSetting::makeup] = 0.0;
    compressor.values[CompressorSetting::look_ahead] = LookAheadChoice::ten_ms;
    return compressor;
}

} // namespace

TEST_CASE("A Stack with no Layers, or Layers left empty, passes the dry signal",
          "[engine][STK-5][STK-4]")
{
    const auto dry = heard([](Song&) {});
    REQUIRE(dry.first != 0.0);

    SECTION("no Layers")
    {
        const auto stacked = heard([](Song& song) { (void)song.add_stack(); });
        CHECK(stacked.first == Approx(dry.first));
        CHECK(stacked.second == Approx(dry.second));
    }
    SECTION("one empty Layer")
    {
        const auto stacked = heard([](Song& song) { (void)song.add_layer(song.add_stack()); });
        CHECK(stacked.first == Approx(dry.first));
        CHECK(stacked.second == Approx(dry.second));
    }
    SECTION("two empty Layers sum")
    {
        const auto stacked = heard([](Song& song) {
            const DeviceId stack = song.add_stack();
            (void)song.add_layer(stack);
            (void)song.add_layer(stack);
        });
        CHECK(stacked.first == Approx(2.0 * dry.first));
        CHECK(stacked.second == Approx(2.0 * dry.second));
    }
    SECTION("switched off, it passes its input whatever its Layers hold")
    {
        const auto stacked = heard([](Song& song) {
            const DeviceId stack = song.add_stack();
            const LayerId layer = song.add_layer(stack);
            const DeviceId utility =
                song.project.add_device_to_layer(layer, EffectDevice::of(EffectKind::utility));
            song.project.set_effect_setting(song.track, utility, UtilitySetting::gain, -12.0);
            (void)song.add_layer(stack);
            song.project.set_device(song.track, stack, &StackDevice::enabled, false);
        });
        CHECK(stacked.first == Approx(dry.first));
        CHECK(stacked.second == Approx(dry.second));
    }
    SECTION("Layers in Layers, to any depth (STK-3)")
    {
        const auto stacked = heard([](Song& song) {
            const LayerId outer = song.add_layer(song.add_stack());
            const DeviceId inner = song.project.add_device_to_layer(outer, StackDevice{});
            (void)song.add_layer(inner);
            (void)song.add_layer(inner);
            (void)song.add_layer(inner);
        });
        CHECK(stacked.first == Approx(3.0 * dry.first));
        CHECK(stacked.second == Approx(3.0 * dry.second));
    }
}

TEST_CASE("Layers whose latencies differ are summed in phase", "[engine][STK-4][LAT-4]")
{
    const auto play = [](bool latent_layer, std::size_t layers) {
        Song song(impulse(0.5f));
        const DeviceId stack = song.add_stack();
        for (std::size_t n = 0; n < layers; ++n) {
            const LayerId layer = song.add_layer(stack);
            if (latent_layer && n == 0) {
                (void)song.project.add_device_to_layer(layer, late_compressor());
            }
        }
        song.play();
        return song.render(4800);
    };
    const auto peaks = [](const RenderedChannels& heard) {
        std::vector<std::size_t> at;
        for (std::size_t n = 0; n < heard[0].size(); ++n) {
            if (std::abs(heard[0][n]) > 1e-4f) {
                at.push_back(n);
            }
        }
        return at;
    };

    const RenderedChannels alone = play(true, 1);
    const std::vector<std::size_t> one = peaks(alone);
    REQUIRE(one.size() == 1);
    CHECK(one.front() >= 480); // the look-ahead's 10 ms

    // The empty Layer waits for the compressor's: one impulse, twice as high.
    const RenderedChannels both = play(true, 2);
    const std::vector<std::size_t> summed = peaks(both);
    REQUIRE(summed.size() == 1);
    CHECK(summed.front() == one.front());
    CHECK(both[0][summed.front()] == Approx(2.0f * alone[0][one.front()]).epsilon(1e-4));
}

TEST_CASE("Each Layer has a strip of its own, and its solo stays in its Stack",
          "[engine][STK-10][STK-11]")
{
    const auto dry = heard([](Song&) {});

    SECTION("volume and mute")
    {
        const auto stacked = heard([](Song& song) {
            const DeviceId stack = song.add_stack();
            song.set_strip(song.add_layer(stack), [](MixerStrip& strip) { strip.volume_db = -6.0; });
            song.set_strip(song.add_layer(stack), [](MixerStrip& strip) { strip.mute = true; });
        });
        CHECK(stacked.first == Approx(db_to_gain(-6.0) * dry.first));
    }
    SECTION("pan is a balance: at the centre unity, hard left silences the right")
    {
        const auto stacked = heard([](Song& song) {
            song.set_strip(song.add_layer(song.add_stack()),
                           [](MixerStrip& strip) { strip.pan = -1.0; });
        });
        CHECK(stacked.first == Approx(dry.first));
        CHECK(stacked.second == Approx(0.0).margin(1e-9));
    }
    SECTION("soloing one Layer silences the others of its Stack only")
    {
        const auto stacked = heard([](Song& song) {
            const DeviceId first = song.add_stack();
            (void)song.add_layer(first);
            song.set_strip(song.add_layer(first), [](MixerStrip& strip) {
                strip.volume_db = -6.0;
                strip.solo = true;
            });
            const DeviceId second = song.add_stack();
            (void)song.add_layer(second);
            (void)song.add_layer(second);
        });
        CHECK(stacked.first == Approx(2.0 * db_to_gain(-6.0) * dry.first));
    }
    SECTION("nor does it silence another track (MIX-4)")
    {
        Song song(steady(0.25f, -0.5f));
        const TrackId other = song.project.add_audio_track("Other");
        const auto file = song.sources.write("other.wav", float_wav_file(48000, steady(0.25f, 0.25f)));
        const ClipId clip = song.project.import_audio_clip(other, 0, file).id;
        const DeviceId stack = song.add_stack();
        (void)song.add_layer(stack);
        song.set_strip(song.add_layer(stack), [](MixerStrip& strip) { strip.solo = true; });
        song.play();
        REQUIRE(song.engine.launch_clip(other, clip));
        const auto both = song.settled();
        CHECK(both.second > dry.second); // the other track's right side is heard
    }
}

TEST_CASE("A Layer's volume, pan and mute are Destinations, and it has a meter",
          "[engine][STK-10][MOD-12]")
{
    Song song(steady(0.25f, -0.5f));
    const LayerId layer = song.add_layer(song.add_stack());
    const ModulatorId lfo = song.project.add_lfo(song.track);
    const LayerSettingDestination volume{.layer = layer, .setting = LayerSetting::volume};
    (void)song.project.add_offset(lfo, volume, 0.25);
    song.play();
    CHECK_FALSE(song.engine.modulated(volume));
    (void)song.settled();
    CHECK(song.engine.modulated(volume));
    CHECK(song.engine.layer_level(layer).peak_left > 0.0);
    CHECK(song.engine.layer_level(LayerId{999}).peak_left == 0.0);
}

TEST_CASE("A Device's level goes on across an edit, and falls when it is switched off",
          "[engine][UI-82][RT-2]")
{
    Song song(steady(0.25f, -0.5f));
    const DeviceId utility =
        song.project.add_device(song.track, EffectDevice::of(EffectKind::utility));
    song.play();
    (void)song.settled();
    const LevelReading before = song.engine.device_level(utility);
    CHECK(before.peak_left == Approx(0.25));
    CHECK(before.peak_right == Approx(0.5));
    CHECK(song.engine.device_level(DeviceId{999}) == LevelReading{});

    // Another Device after it: the window of 300 ms does not begin anew.
    (void)song.project.add_device(song.track, EffectDevice::of(EffectKind::utility));
    song.engine.update(song.project);
    (void)song.renderer.render(64);
    CHECK(song.engine.device_level(utility).rms_left >= before.rms_left * 0.99);

    song.project.set_device(song.track, utility, &EffectDevice::enabled, false);
    song.engine.update(song.project);
    (void)song.renderer.render(24000);
    (void)song.engine.device_level(utility);
    (void)song.renderer.render(64);
    CHECK(song.engine.device_level(utility) == LevelReading{});
}

TEST_CASE("Layers are added, removed, duplicated, reordered, named and coloured",
          "[engine][STK-5][STK-3]")
{
    TempFolder folder;
    Project project{folder.path()};
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId stack = project.add_device(track, StackDevice{});
    const LayerId first = project.add_layer(track, stack);
    const LayerId second = project.add_layer(track, stack);
    CHECK(project.layer(first)->name == "Layer 1");
    CHECK(project.layer(second)->name == "Layer 2");
    CHECK(project.stack_of(first)->id == stack);
    CHECK(project.track_with(second)->id == track);

    const DeviceId utility =
        project.add_device_to_layer(second, EffectDevice::of(EffectKind::utility));
    const ModulatorId lfo = project.add_lfo(track);
    (void)project.add_offset(lfo, EffectSettingDestination{.device = utility,
                                                           .setting = UtilitySetting::width},
                             0.25);
    (void)project.add_offset(lfo, LayerSettingDestination{.layer = second}, 0.25);
    const std::size_t mapped = mappings_of(project).size();

    SECTION("a copy of a Layer has copies of what it holds and of its mappings")
    {
        project.set_layer_strip(second, MixerStrip{.solo = true});
        const LayerId copy = project.duplicate_layer(second);
        const auto& layers = project.stack_of(copy)->layers;
        REQUIRE(layers.size() == 3);
        CHECK(layers[2].id == copy);
        CHECK(layers[2].name == "Layer 3");
        CHECK_FALSE(layers[2].strip.solo);
        REQUIRE(layers[2].devices.size() == 1);
        CHECK(id_of(layers[2].devices[0]) != utility);
        CHECK(mappings_of(project).size() == mapped + 2);
    }
    SECTION("removing one removes what reaches it")
    {
        project.remove_layer(second);
        CHECK(project.layer(second) == nullptr);
        CHECK(mappings_of(project).size() == mapped - 2);
        CHECK(project.add_layer(track, stack) != second);
        CHECK(project.stack_of(first)->layers.back().name == "Layer 2");
    }
    SECTION("moved, named and coloured")
    {
        project.move_layer(second, 0);
        CHECK(project.stack_of(first)->layers.front().id == second);
        project.rename_layer(first, "Wet");
        project.set_layer_colour(first, Colour{.red = 1, .green = 2, .blue = 3});
        CHECK(project.layer(first)->name == "Wet");
        CHECK(project.layer(first)->colour == Colour{.red = 1, .green = 2, .blue = 3});
    }
    SECTION("a device in a Layer is changed and removed as any is")
    {
        project.set_effect_setting(track, utility, UtilitySetting::gain, -3.0);
        CHECK(std::get<EffectDevice>(project.layer(second)->devices[0])
                  .values[UtilitySetting::gain]
              == -3.0);
        project.remove_device(track, utility);
        CHECK(project.layer(second)->devices.empty());
    }
    SECTION("what cannot be there is refused")
    {
        CHECK_THROWS_AS(project.set_layer_strip(first, MixerStrip{.volume_db = 7.0}),
                        std::invalid_argument);
        CHECK_THROWS_AS(project.set_layer_strip(first, MixerStrip{.solo_safe = true}),
                        std::invalid_argument);
        CHECK_THROWS_AS(project.add_device_to_layer(
                            first, PluginDevice{.role = PluginRole::instrument, .plugin_id = "x"}),
                        std::invalid_argument);
        CHECK_THROWS_AS(project.add_layer(track, utility), std::invalid_argument);
        CHECK_THROWS_AS(project.rename_layer(LayerId{999}, "x"), std::out_of_range);
        // Main takes audio effects only (MIX-7), and so do its Stacks (STK-1).
        const DeviceId on_main = project.add_device(main_track, StackDevice{});
        const LayerId main_layer = project.add_layer(main_track, on_main);
        CHECK_THROWS_AS(project.add_device_to_layer(main_layer, CvLevelDevice{}),
                        std::invalid_argument);
    }
    SECTION("saved and opened, it is as it was")
    {
        project.set_layer_strip(first, MixerStrip{.volume_db = -3.0, .pan = 0.5, .mute = true});
        project.set_layer_colour(second, Colour{.red = 9});
        const std::string document = project_document(project);
        const Project opened = read_project_document(document, project.folder());
        CHECK(opened.track(track).devices == project.track(track).devices);
        CHECK(opened.amounts() == project.amounts());
        CHECK(project_document(opened) == document);
    }
    SECTION("a copied track has copies of its Stacks, with Layer mappings of their own")
    {
        const TrackId copy = project.duplicate_track(track);
        const auto& stacks = project.track(copy).devices;
        REQUIRE(stacks.size() == 1);
        const auto& layers = std::get<StackDevice>(stacks[0]).layers;
        REQUIRE(layers.size() == 2);
        CHECK(layers[1].id != second);
        CHECK(project.has(LayerSettingDestination{.layer = layers[1].id}));
        CHECK(mappings_of(project).size() == 2 * mapped);
    }
}

TEST_CASE("A document with an Instrument in a Layer does not open", "[engine][STK-1][PRJ-2]")
{
    TempFolder folder;
    Project project{folder.path()};
    const TrackId track = project.add_midi_track("Notes");
    const DeviceId stack = project.add_device(track, StackDevice{});
    const LayerId layer = project.add_layer(track, stack);
    (void)project.add_device_to_layer(layer, EffectDevice::of(EffectKind::utility));
    std::string document = project_document(project);
    const auto at = document.find("\"kind\": \"effect\"");
    REQUIRE(at != std::string::npos);
    const auto line = document.rfind('{', at);
    const auto end = document.find('}', at);
    document.replace(line, end - line + 1,
                     R"({"id": 50, "kind": "plugin", "role": "instrument", "format": "clap", )"
                     R"("plugin": "a.synth", "name": "Synth", "enabled": true})");
    CHECK_THROWS_AS(read_project_document(document, project.folder()), ProjectFileError);
}

TEST_CASE("The Layer Selector opens a Layer's input by its zone, the fade as its level",
          "[engine][STK-22][STK-24]")
{
    const double dry = heard([](Song&) {}).first;
    const auto at = [](int selector) {
        return heard([selector](Song& song) {
            const DeviceId stack = song.add_stack();
            // One that falls where the other rises, and one of which only this is heard.
            const LayerId falls = song.add_layer(stack);
            const LayerId rises = song.add_layer(stack);
            song.project.set_layer_selector_zone(falls, {.low = 0, .high = 60, .fade_high = 20});
            song.project.set_layer_selector_zone(rises,
                                                 {.low = 40, .high = 100, .fade_low = 20});
            song.set_strip(rises, [](MixerStrip& strip) { strip.pan = -1.0; });
            song.project.set_device(song.track, stack, &StackDevice::selector, selector);
        });
    };
    const auto check = [&](int selector, double falls, double rises) {
        CAPTURE(selector);
        const auto [left, right] = at(selector);
        CHECK(left == Approx((falls + rises) * dry).margin(1e-7));
        CHECK(right == Approx(-2.0 * falls * dry).margin(1e-7));
    };
    check(0, 1.0, 0.0);
    check(40, 1.0, 0.0);
    check(45, 0.75, 0.25);
    check(60, 0.0, 1.0);
    check(100, 0.0, 1.0);
    check(101, 0.0, 0.0);
}

TEST_CASE("A Layer's input opens and closes without a click, moved by hand or by an LFO",
          "[engine][STK-22][STK-24][MOD-12][RT-1]")
{
    Song song(steady(0.5f, 0.5f));
    const DeviceId stack = song.add_stack();
    const LayerId first = song.add_layer(stack);
    const LayerId second = song.add_layer(stack);
    song.set_strip(second, [](MixerStrip& strip) { strip.volume_db = -12.0; });
    song.project.spread_selector_zones(song.track, stack);
    song.play();
    const double loud = song.settled().first;
    float last = static_cast<float>(loud);
    // The most that one sample differs from the one before, and how far it goes.
    const auto play = [&](std::size_t frames, float& low, float& high) {
        float step = 0.0f;
        const RenderedChannels heard = song.render(frames);
        for (const float sample : heard[0]) {
            step = std::max(step, std::abs(sample - last));
            low = std::min(low, sample);
            high = std::max(high, sample);
            last = sample;
        }
        return step;
    };
    const float smooth = static_cast<float>(loud) / 180.0f; // 4 ms are 192 frames
    float low = last;
    float high = last;

    SECTION("by hand, as a mixer control moves: no new graph")
    {
        song.project.set_device(song.track, stack, &StackDevice::selector, 100);
        song.engine.update_mixer(song.project);
        CHECK(play(1920, low, high) < smooth);
        CHECK(static_cast<double>(last) == Approx(db_to_gain(-12.0) * loud));
        song.project.set_device(song.track, stack, &StackDevice::selector, 0);
        song.engine.update(song.project);
        CHECK(play(1920, low, high) < smooth);
        CHECK(static_cast<double>(last) == Approx(loud));
    }
    SECTION("by a square LFO over the whole range, into the Layers and back")
    {
        const ModulatorId lfo = song.project.add_lfo(song.track);
        Lfo settings;
        settings.waveform = LfoWaveform::square;
        settings.rate_hz = 20.0;
        song.project.set_lfo(lfo, settings);
        const AmountId amount =
            song.project.add_offset(lfo, LayerSelectorDestination{stack}, 1.0);
        song.project.set_amount_range(amount, 0.0, 127.0);
        song.engine.update(song.project);
        CHECK(play(24000, low, high) < smooth);
        CHECK(static_cast<double>(low) == Approx(db_to_gain(-12.0) * loud));
        CHECK(static_cast<double>(high) == Approx(loud));
        CHECK(song.engine.modulated(LayerSelectorDestination{stack}));
    }
    SECTION("the first Layer closed for good, the second never opened")
    {
        song.project.set_layer_selector_zone(first, {.low = 1, .high = 2});
        song.engine.update(song.project);
        CHECK(play(1920, low, high) < smooth);
        CHECK(last == 0.0f);
    }
}

TEST_CASE("A Layer that closes rings out", "[engine][STK-24][STK-25][FX-5]")
{
    Song song(steady(0.5f, 0.5f));
    const DeviceId stack = song.add_stack();
    const LayerId wet = song.add_layer(stack);
    (void)song.project.add_device_to_layer(wet, EffectDevice::of(EffectKind::reverb));
    song.project.set_layer_selector_zone(wet, {.low = 0, .high = 0});
    song.play();
    (void)song.render(24000);
    song.project.set_device(song.track, stack, &StackDevice::selector, 1);
    song.engine.update_mixer(song.project);
    const auto loudest = [&](std::size_t frames) {
        float most = 0.0f;
        const RenderedChannels heard = song.render(frames);
        for (const float sample : heard[0]) {
            most = std::max(most, std::abs(sample));
        }
        return most;
    };
    (void)song.render(960); // the input is closed
    const float ringing = loudest(4800);
    CHECK(ringing > 0.001f);
    (void)song.render(24000);
    // The clip plays on for a second more; it gets none of that, and in the end is silent.
    CHECK(loudest(4800) < 0.5f * ringing);
    float last = ringing;
    for (int second = 0; second < 60 && last != 0.0f; ++second) {
        last = loudest(48000);
    }
    CHECK(last == 0.0f);
    // And back.
    REQUIRE(song.engine.launch_clip(song.track, song.clip));
    song.project.set_device(song.track, stack, &StackDevice::selector, 0);
    song.engine.update_mixer(song.project);
    CHECK(loudest(24000) > 0.001f);
}
