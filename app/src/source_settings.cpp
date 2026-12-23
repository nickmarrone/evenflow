// SPDX-License-Identifier: AGPL-3.0-or-later

#include "source_settings.hpp"

#include "tap_points.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace evenflow::app {

namespace {

using Type = SettingCell::Setting::Type;
using What = SourceSetting::What;

const char* tooltip(ModulationModel::LfoSetting setting)
{
    using enum ModulationModel::LfoSetting;
    switch (setting) {
    case shape:
        return "Shape: above 0 what the cycle starts with takes longer, below 0 shorter "
               "(double-click to reset)";
    case steps: return "Steps: how many levels the LFO goes through (double-click to turn off)";
    case jitter: return "Jitter: how much of the LFO is random (double-click to turn off)";
    case smooth:
        return "Smooth: turns sudden changes into slopes (double-click to turn off)";
    case level: return "Level: how far the LFO goes, for all its mappings (double-click to reset)";
    case bias: return "Bias: moves the LFO's centre up or down (double-click to reset)";
    case phase: break;
    }
    return "Phase: where in the waveform the cycle starts (double-click to reset)";
}

const char* tooltip(ModulationModel::EnvelopeSetting setting)
{
    using enum ModulationModel::EnvelopeSetting;
    switch (setting) {
    case delay: return "Delay: how long it waits before it rises (double-click to reset)";
    case attack: return "Attack: how long it takes to rise to its peak (double-click to reset)";
    case hold: return "Hold: how long it stays at its peak (double-click to reset)";
    case decay:
        return "Decay: how long it takes to fall to the sustain level (double-click to reset)";
    case sustain:
        return "Sustain: the level it stays at while it is held (double-click to reset)";
    case release:
        return "Release: how long it takes to fall to 0 once let go (double-click to reset)";
    case attack_curve:
    case decay_curve:
    case release_curve:
        return "Curve: above 0 it goes most of its way early, below 0 late (double-click to "
               "reset)";
    case velocity:
        return "Velocity: how much a note's velocity scales its peak (double-click to turn off)";
    case level:
        return "Level: how far the envelope goes, for all its mappings (double-click to reset)";
    case bias: break;
    }
    return "Bias: moves the envelope up or down (double-click to reset)";
}

const char* tooltip(ModulationModel::SequencerSetting setting)
{
    using enum ModulationModel::SequencerSetting;
    switch (setting) {
    case rate: return "Rate: steps a second, when it is not synced (double-click to reset)";
    case glide:
        return "Glide: the part of each step spent sliding from the one before (double-click to "
               "turn off)";
    case randomness:
        return "Randomness: how much of each step is a random value, the same each time the "
               "song is played from the start (double-click to turn off)";
    case level:
        return "Level: how far the sequencer goes, for all its mappings (double-click to reset)";
    case bias: break;
    }
    return "Bias: moves the sequencer up or down (double-click to reset)";
}

const char* tooltip(ModulationModel::RandomSetting setting)
{
    using enum ModulationModel::RandomSetting;
    switch (setting) {
    case rate: return "Rate: new values a second, when it is not synced (double-click to reset)";
    case glide:
        return "Glide: with Hold, the part of each step spent sliding from the value before "
               "(double-click to turn off)";
    case step_size:
        return "Step Size: with Wander, the furthest it goes from one value to the next "
               "(double-click to reset)";
    case level:
        return "Level: how far it goes, for all its mappings (double-click to reset)";
    case bias: break;
    }
    return "Bias: moves it up or down (double-click to reset)";
}

const char* follower_tooltip(std::size_t setting)
{
    using engine::FollowerSetting;
    switch (setting) {
    case FollowerSetting::gain: return "Gain: raises or lowers the sound before it is measured";
    case FollowerSetting::low_cut_hz:
        return "Low cut: below this the sound is left out, when Cut lows is on";
    case FollowerSetting::high_cut_hz:
        return "High cut: above this the sound is left out, when Cut highs is on";
    case FollowerSetting::rise: return "Rise: how fast it follows the sound getting louder";
    case FollowerSetting::fall: return "Fall: how fast it follows the sound getting quieter";
    case FollowerSetting::floor: return "Floor: the level that gives 0, on the Decibels scale";
    case FollowerSetting::ceiling:
        return "Ceiling: the level that gives the most, on the Decibels scale";
    case FollowerSetting::delay: return "Delay: how long after the sound it moves, when not synced";
    case engine::ModulatorSetting::level:
        return "Level: how far the follower goes, for all its mappings (double-click to reset)";
    default: break;
    }
    return "Bias: moves the follower up or down (double-click to reset)";
}

// Where `value` is in a table of words.
template <class Words, class Value>
double place_in(const Words& words, const Value& value)
{
    const auto found = std::ranges::find(words, value, [](const auto& word) { return word.value; });
    return static_cast<double>(found - words.begin());
}

// The item of a list, whose value is its place.
std::size_t item(double value)
{
    return static_cast<std::size_t>(std::max(0L, std::lround(value)));
}

std::vector<std::string> cycle_names()
{
    std::vector<std::string> names;
    for (const auto& word : engine::lfo_cycle_words) {
        names.emplace_back(word.word);
    }
    return names;
}

using Set = std::function<std::string(double, Gesture)>;
using Map = std::function<std::string()>;

// Collects the settings, column by column.
class Table {
public:
    // `source` is the one shown: what is its own cannot be moved by it.
    Table(ModulationModel& of, const ModulationModel::View& view,
          const engine::ModulationSource& source)
        : model(of), own_waits_(view.mapping == source)
    {
    }

    void column() { ++column_; }

    void number(std::string name, ControlSpec control, double value, std::string tip, Set set)
    {
        SourceSetting& made = add(Type::number, std::move(name), std::move(tip), std::move(set));
        made.setting.control = std::move(control);
        made.setting.value = value;
    }
    void toggle(std::string name, bool on, std::string tip, Set set)
    {
        add(Type::flag, std::move(name), std::move(tip), std::move(set)).setting.value =
            on ? 1.0 : 0.0;
    }
    void list(std::string name, std::vector<std::string> choices, double chosen, std::string tip,
              Set set)
    {
        SourceSetting& made = add(Type::list, std::move(name), std::move(tip), std::move(set));
        made.setting.choices = std::move(choices);
        made.setting.value = chosen;
    }
    void button(What what, bool enabled)
    {
        settings.push_back({.what = what, .column = column_, .setting = {}, .shown_name = {},
                            .tip = {}, .enabled = enabled, .set = {}, .map = {}});
    }

    // Of the last one: what moves it, with where it is now as its control shows it, and
    // what maps the waiting Source to it.
    template <class FromNow>
    void moved(const ControlModulation& modulation, const FromNow& from_now, Map map)
    {
        SourceSetting& last = settings.back();
        last.setting.modulation = modulation.in_units(from_now);
        last.setting.modulatable = !own_waits_;
        last.map = std::move(map);
    }
    void enable(bool enabled) { settings.back().enabled = enabled; }

    // What starts it (MOD-21).
    void trigger(const ModulationModel::Target& target, engine::ModulatorId id,
                 const std::vector<ModulationModel::TriggerView>& triggers,
                 const engine::ModulatorTrigger& chosen, const char* tip)
    {
        std::vector<std::string> names;
        for (const auto& trigger : triggers) {
            names.push_back(trigger.name);
        }
        const auto at = std::ranges::find(triggers, chosen, &ModulationModel::TriggerView::trigger);
        list("Trigger", std::move(names), static_cast<double>(at - triggers.begin()), tip,
             [&it = model, target, id, triggers](double value, Gesture) {
                 return item(value) < triggers.size()
                            ? it.set_trigger(target, id, triggers[item(value)].trigger)
                            : std::string();
             });
    }

    ModulationModel& model;
    std::vector<SourceSetting> settings;

private:
    SourceSetting& add(Type type, std::string name, std::string tip, Set set)
    {
        SourceSetting made{.what = What::cell, .column = column_, .setting = {}, .shown_name = name,
                           .tip = std::move(tip), .enabled = true, .set = std::move(set), .map = {}};
        made.setting.name = std::move(name);
        made.setting.type = type;
        made.setting.modulatable = false;
        settings.push_back(std::move(made));
        return settings.back();
    }

    bool own_waits_ = false;
    int column_ = 0;
};

void add_lfo(Table& table, const ModulationModel::LfoView& lfo, bool per_voice)
{
    using enum ModulationModel::LfoSetting;
    ModulationModel& model = table.model;
    const engine::Lfo& settings = lfo.settings();
    const auto target = lfo.target;
    const auto id = lfo.id;
    const auto number = [&](ModulationModel::LfoSetting setting) {
        table.number(ModulationModel::lfo_setting_name(setting),
                     ModulationModel::lfo_control(setting),
                     ModulationModel::lfo_control_value(lfo.modulator, setting), tooltip(setting),
                     [&model, target, id, setting](double value, Gesture gesture) {
                         return model.set_lfo(target, id, setting, value, gesture);
                     });
        const auto place = std::ranges::find(ModulationModel::lfo_settings, setting)
                           - ModulationModel::lfo_settings.begin();
        table.moved(
            lfo.modulation[static_cast<std::size_t>(place)],
            [setting](double now) { return ModulationModel::lfo_control_from_setting(setting, now); },
            [&model, id, setting] { return model.click_lfo_setting(id, setting); });
        // LFO-4: not every waveform takes them all.
        table.enable(ModulationModel::takes(settings, setting));
    };
    table.toggle("Sync", settings.synced,
                 "Keeps the LFO in step with the transport, a cycle in a note value or bars",
                 [&model, target, id](double on, Gesture) {
                     return model.set_lfo_synced(target, id, on >= 0.5);
                 });
    if (settings.synced) {
        table.list("Rate", cycle_names(), place_in(engine::lfo_cycle_words, settings.cycle),
                   "Rate: how long a cycle takes, in step with the transport",
                   [&model, target, id](double value, Gesture) {
                       return model.set_lfo_cycle(target, id,
                                                  engine::lfo_cycle_words.at(item(value)).value);
                   });
    } else {
        table.number("Rate", ModulationModel::rate_control(settings.on_times_ten()),
                     settings.rate_hz, "Rate (double-click to reset)",
                     [&model, target, id](double value, Gesture gesture) {
                         return model.set_lfo_rate(target, id, value, gesture);
                     });
    }
    number(shape);
    number(steps);
    table.column();
    number(jitter);
    number(smooth);
    number(level);
    number(bias);
    table.column();
    number(phase);
    table.toggle("Hold", settings.hold,
                 "Freezes the LFO where it is, until this is switched off again",
                 [&model, target, id](double on, Gesture) {
                     return model.set_lfo_hold(target, id, on >= 0.5);
                 });
    table.toggle("x10", settings.on_times_ten(),
                 "Runs an LFO that is not synced ten times as fast, up to 400 Hz",
                 [&model, target, id](double on, Gesture) {
                     return model.set_lfo_times_ten(target, id, on >= 0.5);
                 });
    table.enable(!settings.synced);
    table.button(What::press, !settings.synced && !settings.hold && !per_voice);
}

void add_envelope(Table& table, const ModulationModel::EnvelopeView& envelope, bool per_voice)
{
    using enum ModulationModel::EnvelopeSetting;
    ModulationModel& model = table.model;
    const engine::Envelope& settings = envelope.settings();
    const auto target = envelope.target;
    const auto id = envelope.id;
    std::vector<std::string> modes;
    for (const auto& word : engine::envelope_mode_words) {
        modes.push_back(ModulationModel::mode_name(word.value));
    }
    table.list("Mode", std::move(modes), place_in(engine::envelope_mode_words, settings.mode),
               "Mode: Held waits at the sustain level until it is let go, Once goes through every "
               "other stage, Loop repeats its attack, hold and decay",
               [&model, target, id](double value, Gesture) {
                   return model.set_envelope_mode(target, id,
                                                  engine::envelope_mode_words.at(item(value)).value);
               });
    table.trigger(target, id, envelope.triggers, envelope.modulator.trigger,
                  "Trigger: what starts it, and holds it until it lets go");
    table.enable(!per_voice); // its notes start it, and each has its own
    table.button(What::press, !per_voice);
    table.toggle("From zero", settings.from_zero,
                 "Started again, it rises from 0 rather than from where it is",
                 [&model, target, id](double on, Gesture) {
                     return model.set_envelope_from_zero(target, id, on >= 0.5);
                 });
    table.toggle("Legato", settings.legato,
                 "Notes that overlap start it once, with the first, and let it go with the last",
                 [&model, target, id](double on, Gesture) {
                     return model.set_envelope_legato(target, id, on >= 0.5);
                 });
    table.enable(!per_voice);
    for (std::size_t n = 0; n < ModulationModel::envelope_settings.size(); ++n) {
        const auto setting = ModulationModel::envelope_settings[n];
        if (setting == delay || setting == release || setting == level) {
            table.column();
        }
        table.number(ModulationModel::envelope_setting_name(setting),
                     ModulationModel::envelope_control(setting),
                     ModulationModel::envelope_control_value(envelope.modulator, setting),
                     tooltip(setting),
                     [&model, target, id, setting](double value, Gesture gesture) {
                         return model.set_envelope(target, id, setting, value, gesture);
                     });
        table.moved(
            envelope.modulation[n],
            [setting](double now) {
                return ModulationModel::envelope_control_from_setting(setting, now);
            },
            [&model, id, setting] { return model.click_envelope_setting(id, setting); });
    }
}

void add_sequencer(Table& table, const ModulationModel::SequencerView& sequencer, bool per_voice)
{
    using enum ModulationModel::SequencerSetting;
    ModulationModel& model = table.model;
    const engine::StepSequencer& settings = sequencer.settings();
    const auto target = sequencer.target;
    const auto id = sequencer.id;
    const auto number = [&](ModulationModel::SequencerSetting setting) {
        table.number(ModulationModel::sequencer_setting_name(setting),
                     ModulationModel::sequencer_control(setting),
                     ModulationModel::sequencer_control_value(sequencer.modulator, setting),
                     tooltip(setting),
                     [&model, target, id, setting](double value, Gesture gesture) {
                         return model.set_sequencer(target, id, setting, value, gesture);
                     });
        const auto place = std::ranges::find(ModulationModel::sequencer_settings, setting)
                           - ModulationModel::sequencer_settings.begin();
        table.moved(
            sequencer.modulation[static_cast<std::size_t>(place)],
            [setting](double now) {
                return ModulationModel::sequencer_control_from_setting(setting, now);
            },
            [&model, id, setting] { return model.click_sequencer_setting(id, setting); });
    };
    table.toggle("Sync", settings.synced,
                 "Keeps the steps in step with the transport, each a note value or bars long",
                 [&model, target, id](double on, Gesture) {
                     return model.set_sequencer_synced(target, id, on >= 0.5);
                 });
    if (settings.synced) {
        table.list("Length", cycle_names(), place_in(engine::lfo_cycle_words, settings.length),
                   "Length: how long a step lasts, in step with the transport",
                   [&model, target, id](double value, Gesture) {
                       return model.set_sequencer_length(
                           target, id, engine::lfo_cycle_words.at(item(value)).value);
                   });
    } else {
        number(rate);
    }
    table.column();
    std::vector<std::string> directions;
    for (const auto& word : engine::step_direction_words) {
        directions.push_back(ModulationModel::direction_name(word.value));
    }
    table.list("Direction", std::move(directions),
               place_in(engine::step_direction_words, settings.direction),
               "Direction: the order it plays its steps in",
               [&model, target, id](double value, Gesture) {
                   return model.set_sequencer_direction(
                       target, id, engine::step_direction_words.at(item(value)).value);
               });
    table.trigger(target, id, sequencer.triggers, sequencer.modulator.trigger,
                  "Trigger: what starts it from its first step, when it is not synced");
    table.enable(!per_voice);
    table.column();
    number(glide);
    number(randomness);
    table.column();
    number(level);
    number(bias);
}

void add_random(Table& table, const ModulationModel::RandomView& random, bool per_voice)
{
    using enum ModulationModel::RandomSetting;
    ModulationModel& model = table.model;
    const engine::RandomModulator& settings = random.settings();
    const auto target = random.target;
    const auto id = random.id;
    const auto number = [&](ModulationModel::RandomSetting setting) {
        table.number(ModulationModel::random_setting_name(setting),
                     ModulationModel::random_control(setting),
                     ModulationModel::random_control_value(random.modulator, setting),
                     tooltip(setting),
                     [&model, target, id, setting](double value, Gesture gesture) {
                         return model.set_random(target, id, setting, value, gesture);
                     });
        const auto place = std::ranges::find(ModulationModel::random_settings, setting)
                           - ModulationModel::random_settings.begin();
        table.moved(
            random.modulation[static_cast<std::size_t>(place)],
            [setting](double now) {
                return ModulationModel::random_control_from_setting(setting, now);
            },
            [&model, id, setting] { return model.click_random_setting(id, setting); });
        // Glide and Step Size do nothing for some Characters, and say so.
        table.enable(ModulationModel::uses(settings.character, setting));
    };
    std::vector<std::string> characters;
    for (const auto& word : engine::random_character_words) {
        characters.push_back(ModulationModel::character_name(word.value));
    }
    table.list("Character", std::move(characters),
               place_in(engine::random_character_words, settings.character),
               "Character: how it moves. Drift is slow and smooth, Wander stays near where it was, "
               "Turbulence has fast motion on top, and Hold jumps",
               [&model, target, id](double value, Gesture) {
                   return model.set_random_character(
                       target, id, engine::random_character_words.at(item(value)).value);
               });
    table.toggle("Sync", settings.synced,
                 "Keeps it in step with the transport, a new value each note value or some bars",
                 [&model, target, id](double on, Gesture) {
                     return model.set_random_synced(target, id, on >= 0.5);
                 });
    if (settings.synced) {
        table.list("Length", cycle_names(), place_in(engine::lfo_cycle_words, settings.length),
                   "Length: how long it takes to a new value, in step with the transport",
                   [&model, target, id](double value, Gesture) {
                       return model.set_random_length(
                           target, id, engine::lfo_cycle_words.at(item(value)).value);
                   });
    } else {
        number(rate);
    }
    table.column();
    table.trigger(target, id, random.triggers, random.modulator.trigger,
                  "Trigger: what starts its sequence again, when it is not synced");
    table.enable(!per_voice);
    table.button(What::press, !settings.synced && !per_voice);
    table.button(What::reseed, true);
    table.column();
    number(step_size);
    number(glide);
    number(level);
    table.column();
    number(bias);
}

void add_follower(Table& table, const ModulationModel::FollowerView& follower)
{
    using engine::FollowerSetting;
    ModulationModel& model = table.model;
    const engine::Follower& settings = follower.settings();
    const auto target = follower.target;
    const auto id = follower.id;
    const auto set = [&model, target, id](std::size_t setting) -> Set {
        return [&model, target, id, setting](double value, Gesture gesture) {
            return model.set_follower(target, id, setting, value, gesture);
        };
    };
    const auto number = [&](std::size_t setting) {
        table.number(ModulationModel::follower_setting_name(setting),
                     ModulationModel::follower_control(setting),
                     ModulationModel::follower_control_value(follower.modulator, setting),
                     follower_tooltip(setting), set(setting));
        // The frequencies' names are too long for their place.
        if (setting == FollowerSetting::low_cut_hz) {
            table.settings.back().shown_name = "Low cut";
        } else if (setting == FollowerSetting::high_cut_hz) {
            table.settings.back().shown_name = "High cut";
        }
        const auto place = std::ranges::find(ModulationModel::follower_controls, setting)
                           - ModulationModel::follower_controls.begin();
        table.moved(
            follower.modulation[static_cast<std::size_t>(place)],
            [setting](double now) {
                return ModulationModel::follower_control_from_setting(setting, now);
            },
            [&model, id, setting] { return model.click_follower_setting(id, setting); });
    };
    const auto list = [&](std::size_t setting, double chosen, const char* tip) {
        table.list(ModulationModel::follower_setting_name(setting),
                   ModulationModel::follower_choices(setting), chosen, tip, set(setting));
    };

    // Its own track, or Main for one on the Project, then Main and each track.
    std::vector<std::optional<engine::TrackId>> sources;
    std::vector<std::string> names;
    std::size_t chosen = 0;
    if (follower.target.track) {
        sources.emplace_back(std::nullopt);
        names.emplace_back("Own track");
    }
    for (const TrackChoice& choice : model.follower_sources()) {
        if (settings.source == choice.id) {
            chosen = names.size();
        }
        sources.emplace_back(choice.id);
        names.push_back(choice.name);
    }
    table.list("Follows", std::move(names), static_cast<double>(chosen),
               "Follows: the track whose sound it measures, or Main",
               [&model, target, id, sources](double value, Gesture) {
                   return item(value) < sources.size()
                              ? model.set_follower_source(target, id, sources[item(value)])
                              : std::string();
               });
    std::vector<std::string> taps;
    for (const juce::String& name : tap_names()) {
        taps.push_back(name.toStdString());
    }
    table.list("Tap point", std::move(taps), tap_item(settings.tap) - 1,
               "Tap point: where on that track it listens",
               [&model, target, id](double value, Gesture) {
                   return model.set_follower_tap(target, id,
                                                 tap_of(static_cast<int>(item(value)) + 1));
               });
    list(FollowerSetting::detect, static_cast<double>(settings.detect),
         "Detect: Peak follows the sound's peaks, RMS its average power");
    list(FollowerSetting::scale, static_cast<double>(settings.scale),
         "Scale: Linear gives the level as it is, Decibels from the floor to the ceiling");
    number(FollowerSetting::gain);
    table.column();
    number(FollowerSetting::rise);
    number(FollowerSetting::fall);
    number(FollowerSetting::floor);
    number(FollowerSetting::ceiling);
    table.toggle("Cut lows", settings.low_cut, "Leaves out the sound below the low cut",
                 set(FollowerSetting::low_cut));
    table.column();
    number(FollowerSetting::low_cut_hz);
    table.toggle("Cut highs", settings.high_cut, "Leaves out the sound above the high cut",
                 set(FollowerSetting::high_cut));
    number(FollowerSetting::high_cut_hz);
    table.toggle("Sync", settings.delay_synced,
                 "Keeps the delay in step with the transport, a note value long",
                 set(FollowerSetting::delay_synced));
    if (settings.delay_synced) {
        list(FollowerSetting::delay_note,
             place_in(engine::follower_delay_words, settings.delay_note),
             "Delay: how long after the sound it moves, in step with the transport");
    } else {
        number(FollowerSetting::delay);
    }
    table.column();
    number(engine::ModulatorSetting::level);
    number(engine::ModulatorSetting::bias);
}

void add_clip_modulation(Table& table, const ModulationModel::ClipModulationView& shown)
{
    ModulationModel& model = table.model;
    const auto id = shown.id;
    for (std::size_t n = 0; n < shown.modulation.size(); ++n) {
        const std::size_t setting = ModulationModel::clip_modulation_controls[n];
        const bool level = setting == engine::ModulatorSetting::level;
        const auto units = [setting](double value) {
            return ModulationModel::follower_control_from_setting(setting, value);
        };
        table.number(
            level ? "Level" : "Bias", ModulationModel::follower_control(setting),
            units(level ? shown.modulator.level : shown.modulator.bias),
            level ? "Level: how far the clips' curves go, for all its mappings (double-click to "
                    "reset)"
                  : "Bias: moves the clips' curves up or down (double-click to reset)",
            [&model, id, setting](double value, Gesture gesture) {
                return model.set_setting(id, setting, value / 100.0, gesture);
            });
        table.moved(shown.modulation[n], units, [&model, id, setting] {
            return model.click_clip_modulation_setting(id, setting);
        });
        table.column();
    }
}

template <class Views>
auto selected(const Views& views, const ModulationModel::View& view)
{
    return std::ranges::find_if(views, [&view](const auto& each) {
        return view.selected == engine::ModulationSource{each.id};
    });
}

} // namespace

std::vector<SourceSetting> source_settings(ModulationModel& model,
                                           const ModulationModel::View& view)
{
    if (!view.selected) {
        return {};
    }
    Table table(model, view, *view.selected);
    if (const auto lfo = selected(view.lfos, view); lfo != view.lfos.end()) {
        add_lfo(table, *lfo, view.per_voice);
    } else if (const auto envelope = selected(view.envelopes, view);
               envelope != view.envelopes.end()) {
        add_envelope(table, *envelope, view.per_voice);
    } else if (const auto sequencer = selected(view.sequencers, view);
               sequencer != view.sequencers.end()) {
        add_sequencer(table, *sequencer, view.per_voice);
    } else if (const auto follower = selected(view.followers, view);
               follower != view.followers.end()) {
        add_follower(table, *follower);
    } else if (const auto random = selected(view.randoms, view); random != view.randoms.end()) {
        add_random(table, *random, view.per_voice);
    } else if (const auto of_clips = selected(view.clip_modulations, view);
               of_clips != view.clip_modulations.end()) {
        add_clip_modulation(table, *of_clips);
    } else if (const auto macro = selected(view.macros, view); macro != view.macros.end()) {
        const auto id = macro->id;
        table.number("Value", ModulationModel::macro_control(macro->default_value), macro->value,
                     "The Macro: moves all that is mapped to it (double-click to reset)",
                     [&model, id](double value, Gesture gesture) {
                         return model.set_macro_value(id, value, gesture);
                     });
        table.moved(
            macro->modulation, [](double now) { return 100.0 * now; },
            [&model, id] { return model.click_macro(id); });
    }
    return std::move(table.settings);
}

} // namespace evenflow::app
