// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-6: what one parametric EQ, one compressor and one reverb cost. The same tracks play
// with one on each and without, in turns, on one thread.

#include "benchmark.hpp"
#include "cost.hpp"

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/project.hpp>

#include <array>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

namespace evenflow::benchmark {

engine::EffectDevice working_eq()
{
    using Setting = engine::ParametricEqSetting;
    using Types = engine::ParametricEqTypes;
    auto eq = engine::EffectDevice::of(engine::EffectKind::parametric_eq);
    constexpr std::array<std::size_t, Setting::band_count> types{
        Types::low_cut_48, Types::low_shelf, Types::bell,       Types::bell,
        Types::bell,       Types::notch,     Types::high_shelf, Types::high_cut_48};
    double frequency = 40.0;
    for (std::size_t band = 0; band < types.size(); ++band) {
        eq.values[Setting::band(band, Setting::on)] = 1.0;
        eq.values[Setting::band(band, Setting::type)] = static_cast<double>(types[band]);
        eq.values[Setting::band(band, Setting::frequency)] = frequency;
        eq.values[Setting::band(band, Setting::gain)] = band % 2 == 0 ? 3.0 : -3.0;
        frequency *= 2.3;
    }
    return eq;
}

engine::EffectDevice working_compressor()
{
    auto compressor = engine::EffectDevice::of(engine::EffectKind::compressor);
    compressor.values[engine::CompressorSetting::threshold] = -40.0;
    return compressor;
}

namespace {

struct Case {
    std::string_view name;
    engine::EffectDevice device;
    double target; // % of one core
};

Result cost_of_each(const std::vector<Case>& cases, const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    const auto file = folder.path() / "loop.wav";
    // Longer than each of the three plays.
    test::write_file(file, loop_file(48000, 120.0, options.brief ? 4 : 140, 0));
    // Several of each, so that they share the caches as in a mix.
    const std::size_t copies = options.brief ? 2 : 8;
    const auto player = [&](const std::optional<engine::EffectDevice>& effect) {
        engine::Project project(
            folder.path() / "project", engine::Project::default_scene_count,
            {.cache = std::make_shared<engine::DecodeCache>(folder.path() / "cache")});
        project.set_launch_quantization(engine::LaunchQuantization::none());
        for (std::size_t t = 0; t < copies; ++t) {
            const engine::TrackId track = project.add_audio_track("Loop");
            (void)project.import_audio_clip(track, 0, file);
            if (effect) {
                (void)project.add_device(track, *effect);
            }
        }
        return std::make_unique<Player>(project);
    };

    std::ostringstream measured;
    measured << std::fixed << std::setprecision(3);
    bool passed = true;
    double before = 0.0;
    for (const Case& each : cases) {
        const auto without = player(std::nullopt);
        const auto with = player(each.device);
        const Cost cost = compare(*without, *with, options.brief ? 20 : 20000, [&](double done) {
            progress.update((before + done) / static_cast<double>(cases.size()));
        });
        before += 1.0;
        const double one = cost.more / static_cast<double>(copies);
        passed = passed && one < each.target;
        measured << (before > 1.0 ? "; " : "") << each.name << ' ' << one
                 << " % of one core (target: under " << std::setprecision(1) << each.target
                 << " %)" << std::setprecision(3);
    }
    return {.passed = passed, .measured = measured.str()};
}

} // namespace

Result effects(const Options& options, JobProgress& progress)
{
    return cost_of_each({{"parametric EQ with eight bands", working_eq(), 0.5},
                         {"compressor", working_compressor(), 0.3},
                         {"reverb", engine::EffectDevice::of(engine::EffectKind::reverb), 2.0}},
                        options, progress);
}

// PERF-22: at their defaults, and the two that distort at eight times the rate.
Result later_effects(const Options& options, JobProgress& progress)
{
    using engine::EffectDevice;
    using engine::EffectKind;
    std::vector<Case> cases;
    // Made in its place: GCC 14 warns of a Case that is moved.
    const auto add = [&cases](const char* name, const EffectDevice& device, double target) {
        Case& made = cases.emplace_back();
        made.name = name;
        made.device = device;
        made.target = target;
    };
    for (const auto& [name, kind] :
         {std::pair{"limiter", EffectKind::limiter}, std::pair{"gate", EffectKind::gate},
          std::pair{"saturator", EffectKind::saturator},
          std::pair{"distortion", EffectKind::distortion}, std::pair{"chorus", EffectKind::chorus},
          std::pair{"phaser", EffectKind::phaser}, std::pair{"flanger", EffectKind::flanger}}) {
        add(name, EffectDevice::of(kind), 1.5);
    }
    auto saturator = EffectDevice::of(EffectKind::saturator);
    saturator.values[engine::SaturatorSetting::quality] = engine::EffectQuality::eight_times;
    add("saturator at eight times the rate", saturator, 4.0);
    auto distortion = EffectDevice::of(EffectKind::distortion);
    distortion.values[engine::DistortionSetting::quality] = engine::EffectQuality::eight_times;
    add("distortion at eight times the rate", distortion, 4.0);
    return cost_of_each(cases, options, progress);
}

// PERF-27: each character at its default settings.
Result classic_filter(const Options& options, JobProgress& progress)
{
    using Setting = engine::ClassicFilterSetting;
    const auto& characters = engine::effect_type(engine::EffectKind::classic_filter)
                                 .settings[Setting::character]
                                 .choices;
    std::vector<Case> cases;
    for (std::size_t character = 0; character < characters.size(); ++character) {
        Case& made = cases.emplace_back();
        made.name = characters[character].name;
        made.device = engine::EffectDevice::of(engine::EffectKind::classic_filter);
        made.device.values[Setting::character] = static_cast<double>(character);
        made.target = 3.0;
    }
    return cost_of_each(cases, options, progress);
}

} // namespace evenflow::benchmark
