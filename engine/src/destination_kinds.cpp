// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/destination_kinds.hpp>

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/plugin_parameters.hpp>
#include <evenflow/engine/project.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <type_traits>
#include <variant>

namespace evenflow::engine {

namespace {

// One entry per kind, each with the same members:
//
//   key                  its key in the project file
//   exists(project, d)   whether it is in the Project and can be modulated there
//   copied(d, copies)    what it is on the copy, or none
//   in_decibels(project, d)
//   refusal(project, d, end)
//   reach(project, surroundings, d)
template <typename Kind>
struct Entry;

template <typename Id>
std::optional<Id> copy_of(std::span<const std::pair<Id, Id>> copies, Id original)
{
    const auto found = std::ranges::find(copies, original, &std::pair<Id, Id>::first);
    return found == copies.end() ? std::nullopt : std::optional<Id>(found->second);
}

const Track* track_of(const Project& project, TrackId id) noexcept
{
    const auto& tracks = project.tracks();
    const auto found = std::ranges::find(tracks, id, &Track::id);
    return found == tracks.end() ? nullptr : &*found;
}

template <typename Kind>
const Kind* device_of(const Project& project, DeviceId id) noexcept
{
    for (const Track& track : project.tracks()) {
        if (const Device* const device = track.device(id)) {
            return std::get_if<Kind>(device);
        }
    }
    return nullptr;
}

std::optional<std::string> unless(bool fine, const char* refusal)
{
    return fine ? std::nullopt : std::optional<std::string>(refusal);
}

// A number, not NaN or infinite.
std::optional<std::string> finite(double end)
{
    return unless(std::isfinite(end), "a Range mapping's ends are numbers");
}

template <>
struct Entry<MainVolumeDestination> {
    static constexpr std::string_view key = "main_volume";

    static bool exists(const Project&, const MainVolumeDestination&) noexcept { return true; }

    // Nothing copies Main.
    static std::optional<MainVolumeDestination> copied(const MainVolumeDestination&,
                                                       const DestinationCopies&)
    {
        return std::nullopt;
    }

    static bool in_decibels(const Project&, const MainVolumeDestination&) noexcept { return true; }

    static std::optional<std::string> refusal(const Project&, const MainVolumeDestination&,
                                              double end)
    {
        return unless(end <= MixerStrip::max_volume_db, "a volume is at most +6 dB");
    }

    static double kept(double end) noexcept { return std::min(end, MixerStrip::max_volume_db); }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings&,
                                                 const MainVolumeDestination&)
    {
        return DestinationReach{DestinationRange::volume(), project.main_volume_db()};
    }
};

template <>
struct Entry<CrossfaderDestination> {
    static constexpr std::string_view key = "crossfader";

    static bool exists(const Project&, const CrossfaderDestination&) noexcept { return true; }

    static std::optional<CrossfaderDestination> copied(const CrossfaderDestination&,
                                                       const DestinationCopies&)
    {
        return std::nullopt; // as Main's volume
    }

    static bool in_decibels(const Project&, const CrossfaderDestination&) noexcept
    {
        return false;
    }

    static std::optional<std::string> refusal(const Project&, const CrossfaderDestination&,
                                              double end)
    {
        return unless(end >= Crossfader::at_a && end <= Crossfader::at_b,
                      "the crossfader is from -1 to +1");
    }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings&,
                                                 const CrossfaderDestination&)
    {
        return DestinationReach{DestinationRange::crossfader(), project.crossfader().position};
    }
};

template <>
struct Entry<GrooveAmountDestination> {
    static constexpr std::string_view key = "groove_amount";

    static bool exists(const Project&, const GrooveAmountDestination&) noexcept { return true; }

    static std::optional<GrooveAmountDestination> copied(const GrooveAmountDestination&,
                                                       const DestinationCopies&)
    {
        return std::nullopt; // as Main's volume
    }

    static bool in_decibels(const Project&, const GrooveAmountDestination&) noexcept
    {
        return false;
    }

    static std::optional<std::string> refusal(const Project&, const GrooveAmountDestination&,
                                              double end)
    {
        return unless(end >= groove_least_amount && end <= groove_most_amount,
                      "the amount of groove is from 0 to 1.3");
    }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings&,
                                                 const GrooveAmountDestination&)
    {
        return DestinationReach{DestinationRange::groove_amount(), project.groove_amount()};
    }
};

template <>
struct Entry<NotesJackDestination> {
    static constexpr std::string_view key = "notes_jack";

    static bool exists(const Project& project, const NotesJackDestination& jack) noexcept
    {
        return project.has_notes_jacks(jack.to);
    }

    static std::optional<NotesJackDestination> copied(const NotesJackDestination& jack,
                                                      const DestinationCopies& copies)
    {
        const auto to = copied_notes_input(jack.to, copies);
        return to ? std::optional<NotesJackDestination>(
                        NotesJackDestination{.to = *to, .jack = jack.jack})
                  : std::nullopt;
    }

    static bool in_decibels(const Project&, const NotesJackDestination&) noexcept { return false; }

    static std::optional<std::string> refusal(const Project&, const NotesJackDestination& jack,
                                              double end)
    {
        const DestinationRange range = DestinationRange::notes_jack(jack.jack);
        return unless(end >= range.min && end <= range.max, "a jack takes from -10 to +10 V");
    }

    // It has no control of its own: nothing patched is 0 V.
    static std::optional<DestinationReach> reach(const Project&, const DestinationSurroundings&,
                                                 const NotesJackDestination& jack)
    {
        return DestinationReach{DestinationRange::notes_jack(jack.jack), 0.0};
    }
};

// The kinds that are a value of a track: its volume, pan and mute.
template <typename Kind>
struct OfTrack {
    static bool exists(const Project& project, const Kind& kind) noexcept
    {
        return track_of(project, kind.track) != nullptr;
    }

    static std::optional<Kind> copied(const Kind& kind, const DestinationCopies& copies)
    {
        const auto track = copy_of(copies.tracks, kind.track);
        return track ? std::optional<Kind>(Kind{*track}) : std::nullopt;
    }
};

template <>
struct Entry<TrackVolumeDestination> : OfTrack<TrackVolumeDestination> {
    static constexpr std::string_view key = "track_volume";

    static bool in_decibels(const Project&, const TrackVolumeDestination&) noexcept
    {
        return true;
    }

    static std::optional<std::string> refusal(const Project&, const TrackVolumeDestination&,
                                              double end)
    {
        return unless(end <= MixerStrip::max_volume_db, "a volume is at most +6 dB");
    }

    // The Project takes a louder end as the loudest (MIX-1); a document is refused.
    static double kept(double end) noexcept { return std::min(end, MixerStrip::max_volume_db); }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings&,
                                                 const TrackVolumeDestination& volume)
    {
        const Track* const track = track_of(project, volume.track);
        return DestinationReach{DestinationRange::volume(),
                                track != nullptr ? track->mixer.volume_db : 0.0};
    }
};

template <>
struct Entry<TrackPanDestination> : OfTrack<TrackPanDestination> {
    static constexpr std::string_view key = "track_pan";

    static bool in_decibels(const Project&, const TrackPanDestination&) noexcept { return false; }

    static std::optional<std::string> refusal(const Project&, const TrackPanDestination&,
                                              double end)
    {
        return unless(end >= MixerStrip::min_pan && end <= MixerStrip::max_pan,
                      "a pan is from -1 to +1");
    }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings&,
                                                 const TrackPanDestination& pan)
    {
        const Track* const track = track_of(project, pan.track);
        return DestinationReach{DestinationRange::pan(),
                                track != nullptr ? track->mixer.pan : 0.0};
    }
};

template <>
struct Entry<TrackMuteDestination> : OfTrack<TrackMuteDestination> {
    static constexpr std::string_view key = "track_mute";

    static bool in_decibels(const Project&, const TrackMuteDestination&) noexcept
    {
        return false;
    }

    static std::optional<std::string> refusal(const Project&, const TrackMuteDestination&,
                                              double end)
    {
        return unless(end >= 0.0 && end <= 1.0, "a mute's range is within 0 and 1");
    }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings&,
                                                 const TrackMuteDestination& mute)
    {
        const Track* const track = track_of(project, mute.track);
        return DestinationReach{DestinationRange::mute(),
                                track != nullptr && track->mixer.mute ? 1.0 : 0.0};
    }
};

template <>
struct Entry<SendLevelDestination> {
    static constexpr std::string_view key = "send_level";

    static bool exists(const Project& project, const SendLevelDestination& send) noexcept
    {
        const Track* const track = track_of(project, send.track);
        return track != nullptr && std::ranges::count(track->sends, send.to, &Send::to) > 0;
    }

    // It goes to the same Return, also where that is what is copied.
    static std::optional<SendLevelDestination> copied(const SendLevelDestination& send,
                                                      const DestinationCopies& copies)
    {
        const auto track = copy_of(copies.tracks, send.track);
        return track ? std::optional<SendLevelDestination>(
                           SendLevelDestination{.track = *track, .to = send.to})
                     : std::nullopt;
    }

    static bool in_decibels(const Project&, const SendLevelDestination&) noexcept
    {
        return true;
    }

    static std::optional<std::string> refusal(const Project&, const SendLevelDestination&,
                                              double end)
    {
        return unless(end <= Send::max_level_db, "a Send's level is at most 0 dB");
    }

    static double kept(double end) noexcept { return std::min(end, Send::max_level_db); }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings&,
                                                 const SendLevelDestination& send)
    {
        return DestinationReach{DestinationRange::send_level(),
                                exists(project, send)
                                    ? project.send(send.track, send.to).level_db
                                    : -std::numeric_limits<double>::infinity()};
    }
};

template <>
struct Entry<CvLevelDestination> {
    static constexpr std::string_view key = "cv_level";

    static bool exists(const Project& project, const CvLevelDestination& level) noexcept
    {
        return device_of<CvLevelDevice>(project, level.device) != nullptr;
    }

    static std::optional<CvLevelDestination> copied(const CvLevelDestination& level,
                                                    const DestinationCopies& copies)
    {
        const auto device = copy_of(copies.devices, level.device);
        return device ? std::optional<CvLevelDestination>(CvLevelDestination{*device})
                      : std::nullopt;
    }

    static bool in_decibels(const Project&, const CvLevelDestination&) noexcept { return false; }

    // Its CV output's span may change after, so that does not limit it.
    static std::optional<std::string> refusal(const Project&, const CvLevelDestination&,
                                              double end)
    {
        return finite(end);
    }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings& surroundings,
                                                 const CvLevelDestination& level)
    {
        const auto* const device = device_of<CvLevelDevice>(project, level.device);
        const double span = surroundings.cv_span && device != nullptr
                                ? surroundings.cv_span(device->output)
                                : default_cv_span_volts;
        return DestinationReach{DestinationRange::cv_level(span),
                                device != nullptr ? device->level_volts : 0.0};
    }
};

template <>
struct Entry<AmountDestination> {
    static constexpr std::string_view key = "amount";

    static const ModulationAmount* amount_of(const Project& project, AmountId id) noexcept
    {
        const auto& amounts = project.amounts();
        const auto found = std::ranges::find(amounts, id, &ModulationAmount::id);
        return found == amounts.end() ? nullptr : &*found;
    }

    static bool exists(const Project& project, const AmountDestination& strength) noexcept
    {
        return amount_of(project, strength.amount) != nullptr;
    }

    static std::optional<AmountDestination> copied(const AmountDestination& strength,
                                                   const DestinationCopies& copies)
    {
        const auto amount = copy_of(copies.amounts, strength.amount);
        return amount ? std::optional<AmountDestination>(AmountDestination{*amount})
                      : std::nullopt;
    }

    static bool in_decibels(const Project&, const AmountDestination&) noexcept { return false; }

    static std::optional<std::string> refusal(const Project&, const AmountDestination&,
                                              double end)
    {
        return unless(end >= ModulationAmount::min_strength
                          && end <= ModulationAmount::max_strength,
                      "an Amount's strength is from -100 % to +100 %");
    }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings&,
                                                 const AmountDestination& strength)
    {
        const ModulationAmount* const amount = amount_of(project, strength.amount);
        return DestinationReach{DestinationRange::strength(),
                                amount != nullptr ? amount->strength : 0.0};
    }
};

// The plugin alone knows its parameters, and it may not be installed here: the
// Project holds any parameter of a plugin it has.
template <>
struct Entry<PluginParameterDestination> {
    static constexpr std::string_view key = "plugin_parameter";

    static bool exists(const Project& project, const PluginParameterDestination& moved) noexcept
    {
        const Track* const track = project.track_with(moved.device);
        return track != nullptr && track->device<PluginDevice>(moved.device) != nullptr;
    }

    static std::optional<PluginParameterDestination>
    copied(const PluginParameterDestination& moved, const DestinationCopies& copies)
    {
        const auto device = copy_of(copies.devices, moved.device);
        return device ? std::optional<PluginParameterDestination>(
                            PluginParameterDestination{*device, moved.parameter})
                      : std::nullopt;
    }

    static bool in_decibels(const Project&, const PluginParameterDestination&) noexcept
    {
        return false;
    }

    // The plugin may have changed its range by the time it is loaded.
    static std::optional<std::string> refusal(const Project&, const PluginParameterDestination&,
                                              double end)
    {
        return finite(end);
    }

    static std::optional<DestinationReach> reach(const Project&,
                                                 const DestinationSurroundings& surroundings,
                                                 const PluginParameterDestination& moved)
    {
        const auto parameter = surroundings.plugins != nullptr
                                   ? surroundings.plugins->parameter(moved.device,
                                                                     moved.parameter)
                                   : std::nullopt;
        if (!parameter || !is_destination(*parameter)) {
            return std::nullopt;
        }
        return DestinationReach{destination_range(*parameter), parameter->value};
    }
};

template <>
struct Entry<VoicePitchDestination> {
    static constexpr std::string_view key = "voice_pitch";

    static bool exists(const Project& project, const VoicePitchDestination& pitch) noexcept
    {
        const auto* const device = device_of<PitchGateDevice>(project, pitch.device);
        return device != nullptr && pitch.voice < device->voices.size();
    }

    static std::optional<VoicePitchDestination> copied(const VoicePitchDestination& pitch,
                                                       const DestinationCopies& copies)
    {
        const auto device = copy_of(copies.devices, pitch.device);
        return device ? std::optional<VoicePitchDestination>(
                            VoicePitchDestination{*device, pitch.voice})
                      : std::nullopt;
    }

    static bool in_decibels(const Project&, const VoicePitchDestination&) noexcept
    {
        return false;
    }

    static std::optional<std::string> refusal(const Project&, const VoicePitchDestination&,
                                              double end)
    {
        return unless(std::abs(end) <= VoicePitchDestination::max_semitones,
                      "modulation moves a voice's pitch by up to 12 semitones");
    }

    // What is added to the notes, which nothing else sets: its Base Value is 0.
    static std::optional<DestinationReach> reach(const Project&, const DestinationSurroundings&,
                                                 const VoicePitchDestination&)
    {
        return DestinationReach{DestinationRange::voice_pitch(), 0.0};
    }
};

// Only the settings that its table marks as modulated.
template <>
struct Entry<EffectSettingDestination> {
    static constexpr std::string_view key = "effect_setting";

    static bool exists(const Project& project, const EffectSettingDestination& set) noexcept
    {
        const EffectSetting* const setting = project.effect_setting(set);
        return setting != nullptr && setting->modulated;
    }

    static std::optional<EffectSettingDestination> copied(const EffectSettingDestination& set,
                                                          const DestinationCopies& copies)
    {
        const auto device = copy_of(copies.devices, set.device);
        return device ? std::optional<EffectSettingDestination>(
                            EffectSettingDestination{*device, set.setting})
                      : std::nullopt;
    }

    static bool in_decibels(const Project& project, const EffectSettingDestination& set) noexcept
    {
        const EffectSetting* const setting = project.effect_setting(set);
        return setting != nullptr && setting->type == EffectSetting::Type::decibels;
    }

    static std::optional<std::string> refusal(const Project& project,
                                              const EffectSettingDestination& set, double end)
    {
        const EffectSetting* const setting = project.effect_setting(set);
        return setting != nullptr ? setting->range_end_refusal(end)
                                  : std::optional<std::string>("there is no such setting");
    }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings&,
                                                 const EffectSettingDestination& set)
    {
        const EffectSetting* const setting = project.effect_setting(set);
        const Track* const track = project.track_with(set.device);
        if (setting == nullptr || track == nullptr) {
            return std::nullopt;
        }
        const auto* const device = track->device<EffectDevice>(set.device);
        const auto* const gates = track->device<PitchGateDevice>(set.device);
        return DestinationReach{setting->range(),
                                (device != nullptr ? device->values
                                                   : audio_input_of(*gates).values)[set.setting]};
    }
};

// Each setting in its kind's table (MOD-19).
template <>
struct Entry<ModulatorSettingDestination> {
    static constexpr std::string_view key = "modulator_setting";

    static const EffectSetting* setting_of(const Project& project,
                                           const ModulatorSettingDestination& set) noexcept
    {
        const Modulator* const modulator = project.find_modulator(set.modulator);
        if (modulator == nullptr) {
            return nullptr;
        }
        const auto settings = modulator_settings(modulator->kind);
        return set.setting < settings.size() ? &settings[set.setting] : nullptr;
    }

    static bool exists(const Project& project, const ModulatorSettingDestination& set) noexcept
    {
        return setting_of(project, set) != nullptr;
    }

    static std::optional<ModulatorSettingDestination>
    copied(const ModulatorSettingDestination& set, const DestinationCopies& copies)
    {
        const auto modulator = copy_of(copies.modulators, set.modulator);
        return modulator ? std::optional<ModulatorSettingDestination>(
                               ModulatorSettingDestination{*modulator, set.setting})
                         : std::nullopt;
    }

    static bool in_decibels(const Project&, const ModulatorSettingDestination&) noexcept
    {
        return false;
    }

    static std::optional<std::string> refusal(const Project& project,
                                              const ModulatorSettingDestination& set, double end)
    {
        const EffectSetting* const setting = setting_of(project, set);
        return setting != nullptr ? setting->range_end_refusal(end)
                                  : std::optional<std::string>("there is no such setting");
    }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings&,
                                                 const ModulatorSettingDestination& set)
    {
        const EffectSetting* const setting = setting_of(project, set);
        if (setting == nullptr) {
            return std::nullopt;
        }
        return DestinationReach{setting->range(),
                                modulator_setting(project.modulator(set.modulator), set.setting)};
    }
};

template <>
struct Entry<LayerSettingDestination> {
    static constexpr std::string_view key = "layer";

    static bool exists(const Project& project, const LayerSettingDestination& set) noexcept
    {
        return project.layer(set.layer) != nullptr;
    }

    static std::optional<LayerSettingDestination> copied(const LayerSettingDestination& set,
                                                         const DestinationCopies& copies)
    {
        const auto layer = copy_of(copies.layers, set.layer);
        return layer ? std::optional<LayerSettingDestination>(
                           LayerSettingDestination{.layer = *layer, .setting = set.setting})
                     : std::nullopt;
    }

    static bool in_decibels(const Project&, const LayerSettingDestination& set) noexcept
    {
        return set.setting == LayerSetting::volume;
    }

    static std::optional<std::string> refusal(const Project&, const LayerSettingDestination& set,
                                              double end)
    {
        switch (set.setting) {
        case LayerSetting::volume:
            return unless(end <= MixerStrip::max_volume_db, "a volume is at most +6 dB");
        case LayerSetting::pan:
            return unless(end >= MixerStrip::min_pan && end <= MixerStrip::max_pan,
                          "a pan is from -1 to +1");
        case LayerSetting::mute: break;
        }
        return unless(end >= 0.0 && end <= 1.0, "a mute's range is within 0 and 1");
    }

    // A louder volume as the loudest, as a track's; a pan or a mute never comes near.
    static double kept(double end) noexcept { return std::min(end, MixerStrip::max_volume_db); }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings&,
                                                 const LayerSettingDestination& set)
    {
        const Layer* const layer = project.layer(set.layer);
        const MixerStrip strip = layer != nullptr ? layer->strip : MixerStrip{};
        switch (set.setting) {
        case LayerSetting::volume:
            return DestinationReach{DestinationRange::volume(), strip.volume_db};
        case LayerSetting::pan: return DestinationReach{DestinationRange::pan(), strip.pan};
        case LayerSetting::mute: break;
        }
        return DestinationReach{DestinationRange::mute(), strip.mute ? 1.0 : 0.0};
    }
};

template <>
struct Entry<LayerSelectorDestination> {
    static constexpr std::string_view key = "layer_selector";

    static const StackDevice* stack_of(const Project& project,
                                       const LayerSelectorDestination& selector) noexcept
    {
        const Track* const track = project.track_with(selector.stack);
        return track != nullptr ? track->device<StackDevice>(selector.stack) : nullptr;
    }

    static bool exists(const Project& project, const LayerSelectorDestination& selector) noexcept
    {
        return stack_of(project, selector) != nullptr;
    }

    static std::optional<LayerSelectorDestination>
    copied(const LayerSelectorDestination& selector, const DestinationCopies& copies)
    {
        const auto stack = copy_of(copies.devices, selector.stack);
        return stack ? std::optional<LayerSelectorDestination>(LayerSelectorDestination{*stack})
                     : std::nullopt;
    }

    static bool in_decibels(const Project&, const LayerSelectorDestination&) noexcept
    {
        return false;
    }

    static std::optional<std::string> refusal(const Project&, const LayerSelectorDestination&,
                                              double end)
    {
        return unless(end >= 0.0 && end <= StackDevice::max_selector,
                      "a Layer Selector is from 0 to 127");
    }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings&,
                                                 const LayerSelectorDestination& selector)
    {
        const StackDevice* const stack = stack_of(project, selector);
        return DestinationReach{DestinationRange::layer_selector(),
                                stack != nullptr ? static_cast<double>(stack->selector) : 0.0};
    }
};

template <>
struct Entry<MacroDestination> {
    static constexpr std::string_view key = "macro";

    static bool exists(const Project& project, const MacroDestination& set) noexcept
    {
        return project.macro(set.macro) != nullptr;
    }

    static std::optional<MacroDestination> copied(const MacroDestination& set,
                                                  const DestinationCopies& copies)
    {
        const auto macro = copy_of(copies.macros, set.macro);
        return macro ? std::optional<MacroDestination>(MacroDestination{*macro}) : std::nullopt;
    }

    static bool in_decibels(const Project&, const MacroDestination&) noexcept { return false; }

    static std::optional<std::string> refusal(const Project&, const MacroDestination&, double end)
    {
        return unless(end >= 0.0 && end <= 1.0, "a Macro is from 0 to 1");
    }

    static std::optional<DestinationReach> reach(const Project& project,
                                                 const DestinationSurroundings&,
                                                 const MacroDestination& set)
    {
        const Macro* const macro = project.macro(set.macro);
        return DestinationReach{DestinationRange::macro(), macro != nullptr ? macro->value : 0.0};
    }
};

template <typename Kind>
using EntryOf = Entry<std::remove_cvref_t<Kind>>;

template <typename Alternatives>
struct Keys;

template <typename... Kinds>
struct Keys<std::variant<Kinds...>> {
    static constexpr std::array<std::string_view, sizeof...(Kinds)> all{Entry<Kinds>::key...};
};

} // namespace

std::string_view destination_key(const ModulationDestination& destination) noexcept
{
    return std::visit([](const auto& kind) { return EntryOf<decltype(kind)>::key; },
                      destination);
}

std::span<const std::string_view> destination_keys() noexcept
{
    return Keys<ModulationDestination>::all;
}

bool destination_exists(const Project& project,
                        const ModulationDestination& destination) noexcept
{
    return std::visit(
        [&project](const auto& kind) { return EntryOf<decltype(kind)>::exists(project, kind); },
        destination);
}

std::optional<ModulationDestination> copied_destination(const ModulationDestination& destination,
                                                        const DestinationCopies& copies)
{
    return std::visit(
        [&copies](const auto& kind) -> std::optional<ModulationDestination> {
            const auto copy = EntryOf<decltype(kind)>::copied(kind, copies);
            return copy ? std::optional<ModulationDestination>(*copy) : std::nullopt;
        },
        destination);
}

bool in_decibels(const Project& project, const ModulationDestination& destination) noexcept
{
    return std::visit(
        [&project](const auto& kind) {
            return EntryOf<decltype(kind)>::in_decibels(project, kind);
        },
        destination);
}

std::optional<std::string> range_end_refusal(const Project& project,
                                             const ModulationDestination& destination,
                                             double end)
{
    // Each is written so that it refuses a NaN too.
    return std::visit(
        [&](const auto& kind) { return EntryOf<decltype(kind)>::refusal(project, kind, end); },
        destination);
}

bool is_pitched(const Project& project, const ModulationDestination& destination)
{
    // Whether it is does not depend on what is loaded.
    const std::optional<DestinationReach> reach = destination_reach(project, {}, destination);
    return reach && reach->range.pitched;
}

double kept_range_end(const ModulationDestination& destination, double end) noexcept
{
    return std::visit(
        [end](const auto& kind) {
            if constexpr (requires { EntryOf<decltype(kind)>::kept(end); }) {
                return EntryOf<decltype(kind)>::kept(end);
            } else {
                return end;
            }
        },
        destination);
}

std::optional<DestinationReach> destination_reach(const Project& project,
                                                  const DestinationSurroundings& surroundings,
                                                  const ModulationDestination& destination)
{
    return std::visit(
        [&](const auto& kind) {
            return EntryOf<decltype(kind)>::reach(project, surroundings, kind);
        },
        destination);
}

std::optional<NotesInput> copied_notes_input(const NotesInput& input,
                                             const DestinationCopies& copies)
{
    std::optional<NotesInput> copy;
    if (const auto* const track = std::get_if<TrackId>(&input)) {
        copy = copy_of(copies.tracks, *track);
    } else if (const auto* const layer = std::get_if<LayerId>(&input)) {
        copy = copy_of(copies.layers, *layer);
    } else {
        copy = copy_of(copies.modulators, std::get<ModulatorId>(input));
    }
    return copy;
}

} // namespace evenflow::engine
