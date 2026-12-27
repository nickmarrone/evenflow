// SPDX-License-Identifier: AGPL-3.0-or-later

// Acceptance scenarios of milestone 2 with plugins (docs/spec/m2/08-acceptance.md). The
// test plugins record what they are sent in their Sandboxes (TEST-5). Those without
// plugins are in tests/engine/milestone_2_scenarios_test.cpp.

#include "../engine/wav_writer.hpp"
#include "../support/arrange.hpp"
#include "../support/device.hpp"
#include "playback_support.hpp"
#include "plugin_state_support.hpp"

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/hardware_outputs.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/main_outputs.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include "common/plugin_spec.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::set_track_group;
using evenflow::test::float_wav_file;
using evenflow::test::found_plugin;
using evenflow::test::problems_of;
using evenflow::test::TempFolder;
using evenflow::test::test_clip;
using evenflow::test::plugin_state::gain_of;
using evenflow::test::plugin_state::write_state_file;
using evenflow::test::set_outputs;
using namespace std::chrono_literals;

namespace {

using Samples = std::vector<float>;

constexpr std::size_t block = 256;
constexpr Tick quarter = ticks_per_quarter_note; // 24000 frames at 120 BPM

PluginDevice plugin(tp::Kind kind, tp::Format format = tp::Format::clap)
{
    const PluginInfo info = found_plugin(kind, format);
    return {.role = is_instrument(info) ? PluginRole::instrument : PluginRole::effect,
            .format = info.format,
            .plugin_id = info.id,
            .name = info.name};
}

double furthest(const Samples& a, const Samples& b)
{
    double most = a.size() == b.size() ? 0.0 : 1.0e9;
    for (std::size_t n = 0; n < std::min(a.size(), b.size()); ++n) {
        most = std::max(most, std::abs(static_cast<double>(a[n]) - static_cast<double>(b[n])));
    }
    return most;
}

double loudest(const Samples& samples)
{
    double most = 0.0;
    for (const float sample : samples) {
        most = std::max(most, std::abs(static_cast<double>(sample)));
    }
    return most;
}

// `sound`, `frames` later, as long as it is.
Samples later(const Samples& sound, std::size_t frames)
{
    Samples moved(sound.size(), 0.0f);
    std::copy(sound.begin(), sound.end() - static_cast<std::ptrdiff_t>(frames),
              moved.begin() + static_cast<std::ptrdiff_t>(frames));
    return moved;
}

// A Project with tracks whose first clips are launched at once.
struct Session {
    tp::ScopedLog log; // before the Sandboxes start
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    OfflineRenderer renderer;
    std::vector<std::pair<TrackId, ClipId>> playing;

    explicit Session(std::uint32_t channels = 2, std::chrono::nanoseconds wait = 10s,
                     SandboxMode sandboxes = SandboxMode::each_alone)
        : renderer(engine, {.sample_rate = 48000.0,
                            .max_block_frames = block,
                            .output_channels = channels})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        std::vector<PluginInfo> known;
        for (const tp::Kind kind :
             {tp::Kind::recorder_instrument, tp::Kind::recorder_effect, tp::Kind::latent_effect,
              tp::Kind::several_outputs, tp::Kind::sidechain, tp::Kind::crash}) {
            for (const tp::Format format : {tp::Format::clap, tp::Format::vst3}) {
                known.push_back(found_plugin(kind, format));
            }
        }
        engine.plugins().set_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                   .plugins = std::move(known),
                                                   .wait = wait,
                                                   .loading = PluginLoading::blocking,
                                                   .sandbox_mode = sandboxes});
        engine.plugins().set_state_folders({folder.path() / "state"});
    }
    TrackId audio(const std::string& name, const std::vector<Samples>& sound)
    {
        const TrackId track = project.add_audio_track(name);
        const auto file = sources.write(name + ".wav", float_wav_file(48000, sound));
        playing.emplace_back(track, project.import_audio_clip(track, 0, file).id);
        return track;
    }
    TrackId midi(const std::string& name, const std::vector<MidiNote>& notes)
    {
        const TrackId track = project.add_midi_track(name);
        playing.emplace_back(track, project.create_midi_clip(track, 0).id);
        for (const MidiNote& note : notes) {
            project.add_midi_note(project.clip_at(track, 0), note);
        }
        return track;
    }
    void launch()
    {
        engine.update(project);
        for (const auto& [track, clip] : playing) {
            REQUIRE(engine.launch_clip(track, clip));
        }
    }
    RenderedChannels play(std::size_t frames)
    {
        launch();
        return renderer.render(frames);
    }
    [[nodiscard]] std::vector<tp::LoggedEvent> events() const
    {
        return tp::read_recorder_log(log.path());
    }
};

MidiNote note(int pitch, Tick start, Tick length, int velocity = 100)
{
    return {.pitch = static_cast<std::uint8_t>(pitch),
            .start = start,
            .length = length,
            .velocity = static_cast<std::uint8_t>(velocity)};
}

std::int64_t frame_of(const tp::LoggedEvent& event)
{
    return event.integer("block") * static_cast<std::int64_t>(block) + event.integer("offset");
}

} // namespace

TEST_CASE("Eight tracks in Groups in a Group sound as the same mix made by hand",
          "[engine][GRP-1][GRP-3][LAT-4][test_plugins][acceptance][scenario-11]")
{
    constexpr std::size_t length = 24'000;
    constexpr std::size_t reported = 1'000; // samples of latency
    constexpr std::size_t before = 400 * block;
    const auto sound = [](std::size_t number) {
        Samples samples(length);
        for (std::size_t n = 0; n < length; ++n) {
            samples[n] = 0.2f
                         * static_cast<float>(std::sin(0.01 * static_cast<double>(number + 1)
                                                       * static_cast<double>(n)));
        }
        return std::vector<Samples>{samples, samples};
    };
    const auto squeeze = [](Session& session, TrackId on) {
        const DeviceId effect =
            session.project.add_device(on, EffectDevice::of(EffectKind::compressor));
        session.project.set_effect_setting(on, effect, CompressorSetting::threshold, -20.0);
    };

    const auto mixed = [&](bool late) {
        Session session;
        const TrackId all = session.project.add_group("All");
        TrackId halves[]{session.project.add_group("Left half"),
                         session.project.add_group("Right half")};
        DeviceId slow{};
        for (std::size_t half = 0; half < 2; ++half) {
            set_track_group(session.project, halves[half], all);
            squeeze(session, halves[half]);
            for (std::size_t n = 0; n < 4; ++n) {
                const std::size_t number = 4 * half + n;
                const TrackId track = session.audio("Track " + std::to_string(number),
                                                    sound(number));
                set_track_group(session.project, track, halves[half]);
                if (late && number == 5) {
                    slow = session.project.add_plugin_effect(
                        track, found_plugin(tp::Kind::latent_effect));
                }
            }
        }
        const DeviceId quieter =
            session.project.add_device(all, EffectDevice::of(EffectKind::utility));
        session.project.set_effect_setting(all, quieter, UtilitySetting::gain, -3.0);
        if (late) {
            // The plugin says so while the Project is still silent.
            session.engine.update(session.project);
            (void)session.renderer.render(block);
            REQUIRE(session.engine.plugins().set_parameter(slow, tp::param_latency,
                                                           static_cast<double>(reported)));
            for (std::size_t n = 0; n < before / block; ++n) {
                (void)session.renderer.render(block);
                (void)session.engine.poll_plugins();
                if (session.engine.compensated_latency() == reported) {
                    break;
                }
                std::this_thread::sleep_for(5ms);
            }
            REQUIRE(session.engine.compensated_latency() == reported);
            (void)session.renderer.render(8 * block);
        }
        const RenderedChannels heard = session.play(length);
        CHECK(problems_of(session.engine).empty());
        return heard;
    };

    // By hand: each track alone, in Main; the halves summed, each through the same effect
    // on a track of its own; and both summed.
    std::vector<std::vector<Samples>> sums(2, std::vector<Samples>(2, Samples(length, 0.0f)));
    for (std::size_t number = 0; number < 8; ++number) {
        Session session;
        (void)session.audio("Alone", sound(number));
        const RenderedChannels alone = session.play(length);
        for (std::size_t side = 0; side < 2; ++side) {
            for (std::size_t n = 0; n < length; ++n) {
                sums[number / 4][side][n] += alone[side][n];
            }
        }
    }
    std::vector<Samples> by_hand(2, Samples(length, 0.0f));
    // What a strip at 0 dB in the centre makes of a sample: the outer Group has one too.
    const double strip = [] {
        Session session;
        (void)session.audio("One", {Samples(480, 0.5f), Samples(480, 0.5f)});
        session.project.set_clip_declick(session.project.clip_at(session.playing[0].first, 0),
            false);
        return static_cast<double>(session.play(240)[0][200]) / 0.5;
    }();
    for (const std::vector<Samples>& half : sums) {
        Session session;
        const TrackId track = session.audio("Half", half);
        session.project.set_clip_declick(session.project.clip_at(track, 0), false);
        squeeze(session, track);
        const RenderedChannels heard = session.play(length);
        for (std::size_t side = 0; side < 2; ++side) {
            for (std::size_t n = 0; n < length; ++n) {
                by_hand[side][n] += static_cast<float>(static_cast<double>(heard[side][n])
                                                       * strip * db_to_gain(-3.0));
            }
        }
    }

    const RenderedChannels heard = mixed(false);
    REQUIRE(loudest(heard[0]) > 0.1);
    const RenderedChannels held_back = mixed(true);
    for (std::size_t side = 0; side < 2; ++side) {
        CAPTURE(side);
        CHECK(furthest(heard[side], by_hand[side]) < 1.0e-6);
        CHECK(furthest(held_back[side], later(heard[side], reported)) < 1.0e-6);
    }
}

TEST_CASE("A kick pumps the bass from the sample it is heard on, muted or not",
          "[engine][CMP-6][SIDE-1][SIDE-5][MIX-5][LAT-4][test_plugins][acceptance][scenario-14]")
{
    constexpr std::size_t length = 24'000;
    constexpr std::size_t kick_at = 5'000;
    constexpr std::size_t latency = 512; // two of the latent effect's 256
    const int late = GENERATE(0, 1, 2);  // none, the bass, the kick
    const bool muted = GENERATE(false, true);
    CAPTURE(late, muted);

    Session session;
    Samples hit(length, 0.0f);
    std::fill(hit.begin() + kick_at, hit.begin() + kick_at + 6'000, 0.9f);
    const TrackId bass = session.audio("Bass", {Samples(length, 0.25f), Samples(length, 0.25f)});
    const TrackId kick = session.audio("Kick", {hit, hit});
    session.project.set_clip_declick(session.project.clip_at(kick, 0), false);
    session.project.set_track_pan(bass, -1.0);
    session.project.set_track_pan(kick, 1.0);
    session.project.set_track_mute(kick, muted);
    for (int n = 0; n < 2 && late != 0; ++n) {
        (void)session.project.add_plugin_effect(late == 1 ? bass : kick,
                                                found_plugin(tp::Kind::latent_effect));
    }
    const DeviceId pump =
        session.project.add_device(bass, EffectDevice::of(EffectKind::compressor));
    session.project.set_effect_setting(bass, pump, CompressorSetting::threshold, -30.0);
    session.project.set_effect_setting(bass, pump, CompressorSetting::ratio, 8.0);
    session.project.set_effect_setting(bass, pump, CompressorSetting::knee, 0.0);
    session.project.set_effect_setting(bass, pump, CompressorSetting::makeup_auto, 0.0);
    session.project.set_device(bass, pump, &EffectDevice::sidechain, Sidechain{.source = kick});

    const RenderedChannels heard = session.play(length);
    CHECK(problems_of(session.engine).empty());
    const std::size_t at = kick_at + (late != 0 ? latency : 0);
    // Steady until then, and lower from that sample on.
    const float steady = heard[0][at - 1];
    CHECK(steady > 0.1f);
    CHECK(std::abs(heard[0][at - 1000] - steady) < 1.0e-6f);
    CHECK(heard[0][at] < steady);
    CHECK(heard[0][at + 5'000] < 0.5f * steady);
    CHECK(heard[0].back() > heard[0][at + 5'000]); // and it comes back
    CHECK((heard[1][at] != 0.0f) == !muted);
    CHECK(heard[1][at - 1] == 0.0f);
}

TEST_CASE("A keyboard split between two CLAP instruments, with a VST3 one over the top",
          "[engine][STK-20][STK-22][MAC-1][MAC-5][test_plugins][acceptance][scenario-15]")
{
    // In one Sandbox, so that the log numbers the plugins apart.
    Session session(2, 10s, SandboxMode::shared);
    // Low, high, and high and loud.
    const TrackId keys = session.midi("Keys", {note(40, 0, quarter / 2, 80),
                                               note(72, quarter, quarter / 2, 80),
                                               note(76, 2 * quarter, quarter / 2, 120)});
    Project& project = session.project;
    const DeviceId stack = project.add_device(keys, StackDevice::of(StackRole::instrument));
    const auto layer = [&](tp::Format format, const NoteZones& zones) {
        const LayerId added = project.add_layer(keys, stack);
        project.set_layer_zones(added, zones);
        return project.add_device_to_layer(added, plugin(tp::Kind::recorder_instrument, format));
    };
    const DeviceId low = layer(tp::Format::clap, {.keys = {.low = 0, .high = 59}});
    const DeviceId high = layer(tp::Format::clap, {.keys = {.low = 60, .high = 127}});
    const DeviceId top = layer(tp::Format::vst3, {.velocities = {.low = 101, .high = 127}});

    // Behind it, two ways for the sound: as it is, and much quieter.
    const DeviceId behind = project.add_device(keys, StackDevice::of(StackRole::effect));
    const LayerId as_it_is = project.add_layer(keys, behind);
    const LayerId quieter = project.add_layer(keys, behind);
    const DeviceId down =
        project.add_device_to_layer(quieter, EffectDevice::of(EffectKind::utility));
    project.set_effect_setting(keys, down, UtilitySetting::gain, -20.0);
    project.set_layer_selector_zone(as_it_is, {.low = 0, .high = 63});
    project.set_layer_selector_zone(quieter, {.low = 64, .high = 127});

    const auto macro = [&](std::size_t number) {
        return project.track(keys).device<StackDevice>(stack)->macros.at(number).id;
    };
    const MacroId tone = macro(0);
    const MacroId way = macro(1);
    const std::map<DeviceId, std::pair<double, double>> ranges{
        {low, {0.0, 1.0}}, {high, {0.0, 0.5}}, {top, {1.0, 0.0}}};
    for (const auto& [device, range] : ranges) {
        const AmountId amount =
            project.add_offset(tone, PluginParameterDestination{device, tp::param_tone}, 1.0);
        project.set_amount_range(amount, range.first, range.second);
    }
    const AmountId choice = project.add_offset(way, LayerSelectorDestination{behind}, 1.0);
    project.set_amount_range(choice, 0.0, 127.0);
    const auto turn = [&](MacroId id, double value) {
        Macro changed = *project.macro(id);
        changed.value = value;
        project.set_macro(changed);
        session.engine.update(project);
    };

    session.launch();
    RenderedChannels heard = session.renderer.render(39'936); // the first two notes
    turn(tone, 0.8);
    turn(way, 1.0);
    const RenderedChannels rest = session.renderer.render(36'000);
    CHECK(problems_of(session.engine).empty());

    // Just the notes of their zones. The two CLAP plugins are numbered 0 and 1, and the VST3
    // one is 0 as well; that each counts its own notes from 0 tells it from the first.
    using Played = std::vector<std::pair<std::int64_t, std::int64_t>>; // pitch, note id
    std::map<std::int64_t, Played> played;
    std::map<std::int64_t, double> moved; // CLAP: how far from its own value Tone was at last
    double value = 0.0;                   // VST3: Tone at last
    for (const tp::LoggedEvent& event : session.events()) {
        const std::int64_t instance = event.integer("instance");
        if (event.kind == "note_on") {
            played[instance].emplace_back(event.integer("key"), event.integer("note_id"));
        } else if (event.kind == "param_mod" && event.integer("param") == tp::param_tone) {
            moved[instance] = event.real("amount");
        } else if (event.kind == "param_value" && event.integer("param") == tp::param_tone) {
            value = event.real("value");
        }
    }
    CHECK(played == std::map<std::int64_t, Played>{{0, {{40, 0}, {76, 0}}},
                                                   {1, {{72, 0}, {76, 1}}}});
    constexpr double base = 0.5; // Tone's own value
    REQUIRE(moved.size() == 2);
    CHECK(std::abs(base + moved[0] - 0.8) < 1.0e-6);
    CHECK(std::abs(base + moved[1] - 0.4) < 1.0e-6);
    CHECK(std::abs(value - 0.2) < 1.0e-6);

    // The second Macro sent the sound the other way: two instruments play the last note,
    // and all the same it is far quieter than the note of one.
    CHECK(loudest(heard[0]) > 0.01);
    CHECK(loudest(rest[0]) > 0.0);
    CHECK(loudest(rest[0]) < 0.4 * loudest(heard[0]));
}

TEST_CASE("Each note of a chord has its own envelope in CLAP, and VST3 follows the last one",
          "[engine][VOX-1][VOX-3][VOX-4][VOX-9][test_plugins][acceptance][scenario-16]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    const bool clap = format == tp::Format::clap;
    CAPTURE(clap);
    Session session;
    // Held together, each from its own start.
    const std::vector<std::int64_t> starts{0, 6'000, 12'000};
    const TrackId keys = session.midi("Keys", {note(60, 0, 2 * quarter),
                                               note(64, quarter / 4, 2 * quarter),
                                               note(67, quarter / 2, 2 * quarter)});
    const DeviceId device = session.project.set_instrument(
        keys, found_plugin(tp::Kind::recorder_instrument, format));
    const ModulatorId envelope = session.project.add_envelope(keys);
    Modulator changed = session.project.modulator(envelope);
    changed.per_voice = true;
    changed.kind = Envelope{.attack_s = 0.5, .attack_curve = 0.0};
    session.project.set_modulator(changed);
    const double strength = 0.4;
    (void)session.project.add_offset(envelope, PluginParameterDestination{device, tp::param_tone},
                                     strength);
    (void)session.play(24'000);
    CHECK(problems_of(session.engine).empty());

    constexpr double base = 0.5; // Tone's own value
    const auto risen = [&](std::int64_t frame, std::int64_t start) {
        return strength * static_cast<double>(frame - start) / 24'000.0;
    };
    std::map<std::int64_t, std::int64_t> began; // by note id
    std::map<std::int64_t, std::size_t> sent;   // by when the note began
    double off = 0.0;
    for (const tp::LoggedEvent& event : session.events()) {
        if (event.kind == "note_on") {
            began[event.integer("note_id")] = frame_of(event);
        } else if (event.kind == "param_mod" && event.integer("note_id") >= 0) {
            const std::int64_t start = began.at(event.integer("note_id"));
            off = std::max(off, std::abs(event.real("amount") - risen(frame_of(event), start)));
            ++sent[start];
        } else if (!clap && event.kind == "param_value"
                   && event.integer("param") == tp::param_tone) {
            const std::int64_t frame = frame_of(event);
            const auto last = std::ranges::upper_bound(starts, frame);
            const std::int64_t start = *std::prev(last);
            if (frame - start < 480 && start != 0) {
                continue; // it goes over to the next note in a few milliseconds
            }
            off = std::max(off, std::abs(event.real("value") - base - risen(frame, start)));
            ++sent[start];
        }
    }
    CHECK(off < 2.0e-3);
    // By this a mapping is shown as per voice, or as mono (VOX-5).
    const auto parameter = session.engine.plugins().parameter(device, tp::param_tone);
    REQUIRE(parameter);
    CHECK(parameter->per_note == clap);
    REQUIRE(sent.size() == 3);
    for (const std::int64_t start : starts) {
        CAPTURE(start);
        CHECK(sent[start] > 100);
    }
}

TEST_CASE("A plugin's three outputs feed three tracks, and two tracks play it on two channels",
          "[engine][PLG-60][TRK-26][TRK-20][LAT-4][test_plugins][acceptance][scenario-21]")
{
    constexpr std::size_t length = 48'000;
    constexpr std::size_t start = 6'000;
    const bool late = GENERATE(false, true);
    CAPTURE(late);
    Session session(4);
    set_outputs(session.engine, {}, {}, {{"Out 3/4", 2, 3}});
    Project& project = session.project;
    const TrackId drums = session.midi("Drums", {note(36, quarter / 4, quarter / 2)});
    const DeviceId device =
        project.set_instrument(drums, found_plugin(tp::Kind::several_outputs));
    const TrackId more = session.midi("More", {note(48, quarter / 4, quarter / 2)});
    project.set_track_midi_output(more, MidiOutputTarget::to_track(drums, 2));
    const TrackId low = project.add_audio_track("Low");
    const TrackId high = project.add_audio_track("High");
    project.set_track_input(low, drums, PluginOutput{.device = device, .number = 1});
    project.set_track_input(high, drums, PluginOutput{.device = device, .number = 2});
    project.set_track_output(high, AudioOutput::to_hardware("Out 3/4"));
    for (const TrackId track : {drums, low, high}) {
        project.set_track_pan(track, -1.0);
    }
    if (late) {
        (void)project.add_plugin_effect(low, found_plugin(tp::Kind::latent_effect));
    }
    const RenderedChannels heard = session.play(length);
    CHECK(problems_of(session.engine).empty());

    std::set<std::pair<std::int64_t, std::int64_t>> notes; // channel and pitch
    for (const tp::LoggedEvent& event : session.events()) {
        if (event.kind == "note_on") {
            CHECK(frame_of(event) == static_cast<std::int64_t>(start));
            notes.emplace(event.integer("channel"), event.integer("key"));
        }
    }
    CHECK(notes == std::set<std::pair<std::int64_t, std::int64_t>>{{0, 36}, {1, 48}});

    // Main has the first output and half of it from the second; the hardware output has a
    // quarter of it, at the same time.
    const std::size_t at = start + (late ? 256 : 0);
    REQUIRE(loudest(heard[0]) > 0.01);
    double off = 0.0;
    for (std::size_t n = 0; n < length; ++n) {
        off = std::max(off, std::abs(static_cast<double>(heard[2][n]) * 6.0
                                     - static_cast<double>(heard[0][n])));
    }
    CHECK(off < 1.0e-5);
    const auto silent_before = [&](std::size_t channel) {
        return std::all_of(heard[channel].begin(),
                           heard[channel].begin() + static_cast<std::ptrdiff_t>(at),
                           [](float sample) { return sample == 0.0f; });
    };
    CHECK(silent_before(0));
    CHECK(silent_before(2));
    CHECK(heard[0][at + 100] != 0.0f);
    CHECK(heard[2][at + 100] != 0.0f);
}

TEST_CASE("A plugin that crashes in a Layer silences that Layer alone, until it is reloaded",
          "[engine][PLG-12][STK-1][PRJ-13][test_plugins][acceptance][scenario-23]")
{
    constexpr std::size_t length = 200 * block;
    // The crash note, for its Layer alone, and a chord for the other.
    const std::vector<MidiNote> notes{note(tp::crash_note_key, quarter / 4, quarter / 4),
                                      note(48, 0, 2 * quarter), note(55, quarter, quarter)};
    const auto build = [&](Session& session, bool with_crash) {
        const TrackId keys = session.midi("Keys", notes);
        const DeviceId stack =
            session.project.add_device(keys, StackDevice::of(StackRole::instrument));
        const LayerId steady = session.project.add_layer(keys, stack);
        session.project.set_layer_zones(steady, {.keys = {.low = 0, .high = 100}});
        (void)session.project.add_device_to_layer(steady,
                                                  plugin(tp::Kind::recorder_instrument));
        const LayerId doomed = session.project.add_layer(keys, stack);
        session.project.set_layer_zones(doomed, {.keys = {.low = 101, .high = 127}});
        return with_crash ? session.project.add_device_to_layer(doomed, plugin(tp::Kind::crash))
                          : DeviceId{};
    };
    Session without;
    (void)build(without, false);
    const RenderedChannels expected = without.play(length);
    REQUIRE(loudest(expected[0]) > 0.01);

    // The block of the crash waits this long. The other Layer's Sandbox has no more than that
    // either, on a machine that is busy with the crash.
    Session session(2, 2s);
    const DeviceId crash = build(session, true);
    session.engine.update(session.project);
    REQUIRE(session.engine.plugins().set_parameter(crash, tp::param_gain, -9.0));
    (void)session.renderer.render(block);
    const auto state = session.engine.plugins().state(crash).state;
    REQUIRE(state);
    write_state_file(session.folder.path(), crash, *state);
    CHECK(session.engine.plugins().crashed().empty());

    session.launch();
    RenderedChannels heard = session.renderer.render(length / 2);
    REQUIRE(tp::events_of_kind(session.events(), "crash").size() == 1);
    const auto give_up = std::chrono::steady_clock::now() + 10s;
    while (session.engine.plugins().crashed().empty()
           && std::chrono::steady_clock::now() < give_up) {
        (void)session.engine.poll_plugins();
        std::this_thread::sleep_for(1ms);
    }
    CHECK(session.engine.plugins().crashed() == std::vector{crash});

    CHECK(session.engine.plugins().reload({{.device = crash}}));
    (void)session.engine.poll_plugins();
    CHECK(session.engine.plugins().crashed().empty());
    CHECK(gain_of(session.engine, crash) == -9.0);
    const RenderedChannels rest = session.renderer.render(length / 2);
    for (std::size_t side = 0; side < 2; ++side) {
        heard[side].insert(heard[side].end(), rest[side].begin(), rest[side].end());
        REQUIRE(heard[side].size() == expected[side].size());
        const auto differs = std::ranges::mismatch(heard[side], expected[side], [](float x, float y) {
            return std::abs(x - y) < 1.0e-6f;
        });
        INFO("first differs in block "
             << (differs.in1 - heard[side].begin()) / static_cast<std::ptrdiff_t>(block));
        CHECK(differs.in1 == heard[side].end());
    }
}
