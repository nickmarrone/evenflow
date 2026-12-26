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

// The item of a list, whose value is its place.
std::size_t item(double value)
{
    return static_cast<std::size_t>(std::max(0L, std::lround(value)));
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
    [[nodiscard]] bool own_waits() const { return own_waits_; }
    void enable(bool enabled) { settings.back().enabled = enabled; }

    // One of the module's own settings, as its strip has it (TOOL-41). Only numbers are mapped
    // to here.
    void setting(const engine::Modulator& module, std::size_t which, const char* tip,
                 const char* name = nullptr)
    {
        ModulationModel::SettingView view = model.setting(module, which);
        SourceSetting& made =
            add(view.shown.type, name != nullptr ? name : view.shown.name, tip,
                [&it = model, id = module.id, which](double value, Gesture gesture) {
                    return it.set_setting(id, which, value, gesture);
                });
        view.shown.name = made.setting.name;
        made.setting = std::move(view.shown);
        if (made.setting.type == Type::number) {
            made.setting.modulatable = !own_waits_;
            made.map = [&it = model, id = module.id, which] { return it.click_setting(id, which); };
        } else {
            made.setting.value = engine::modulator_setting(module, which);
            made.setting.modulatable = false;
            made.setting.modulation = {};
        }
    }
    [[nodiscard]] SourceSetting& last() { return settings.back(); }
    // Shows the last one, a number up to 1, in percent, as all such are here.
    void in_percent()
    {
        ControlSpec& control = last().setting.control;
        control.share = true;
        control.unit = "%";
        control.decimals = 0;
    }

    // What starts it (TOOL-47).
    void trigger(const ModulationModel::ModuleView& module, const char* tip)
    {
        ModulationModel::Triggers triggers = model.triggers(module.id);
        std::vector<std::string> names;
        for (const auto& trigger : triggers.all) {
            names.push_back(trigger.name);
        }
        list("Trigger", std::move(names), static_cast<double>(triggers.now), tip,
             [&it = model, target = module.target, id = module.id,
              all = std::move(triggers.all)](double value, Gesture) {
                 return item(value) < all.size()
                            ? it.set_trigger(target, id, all[item(value)].trigger)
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

using Module = ModulationModel::ModuleView;

void add_level_and_bias(Table& table, const Module& module)
{
    table.setting(module.modulator, engine::ModulatorSetting::level,
                  "Level: how far it goes, for all its mappings (double-click to reset)");
    table.setting(module.modulator, engine::ModulatorSetting::bias,
                  "Bias: moves it up or down (double-click to reset)");
}

// The LFO's steps, on a slider whose lowest value is off; the setting is the place among off, the
// fewest, ... the most.
void add_steps(Table& table, const Module& module, const engine::Lfo& lfo)
{
    constexpr double off = engine::Lfo::min_steps - 1;
    const auto from_place = [](double place) { return place < 0.5 ? off : place + off; };
    table.setting(module.modulator, engine::LfoSetting::steps,
                  "Steps: how many levels the LFO goes through (double-click to turn off)");
    SourceSetting& steps = table.last();
    const ControlModulation moved =
        table.model.modulation_of(engine::ModulatorSettingDestination{
            .modulator = module.id, .setting = engine::LfoSetting::steps});
    steps.setting = {.name = steps.setting.name,
                     .type = Type::number,
                     .control = {.min = off,
                                 .max = engine::Lfo::max_steps,
                                 .default_value = off,
                                 .unit = {},
                                 .decimals = 0,
                                 .min_text = "Off"},
                     .choices = {},
                     .value = std::max(static_cast<double>(lfo.steps), off),
                     .modulatable = !table.own_waits(),
                     .modulation = moved.in_units(from_place)};
    steps.set = [&model = table.model, id = module.id](double value, Gesture gesture) {
        return model.set_setting(id, engine::LfoSetting::steps, std::round(value) - off, gesture);
    };
    steps.map = [&model = table.model, id = module.id] {
        return model.click_setting(id, engine::LfoSetting::steps);
    };
    table.enable(engine::takes_steps(lfo.waveform)); // LFO-4
}

void add_settings(Table& table, const Module& module, const engine::Lfo& lfo, bool per_voice)
{
    using S = engine::LfoSetting;
    ModulationModel& model = table.model;
    const auto id = module.id;
    const auto target = module.target;
    const auto cell = [&](std::size_t which, const char* tip, const char* name = nullptr) {
        table.setting(module.modulator, which, tip, name);
    };
    cell(S::synced, "Keeps the LFO in step with the transport, a cycle in a note value or bars");
    if (lfo.synced) {
        cell(S::cycle, "Rate: how long a cycle takes, in step with the transport", "Rate");
    } else {
        // As far as its range goes, ten times as far with x10. It is mapped to on its strip.
        cell(S::rate, "Rate (double-click to reset)");
        SettingCell::Setting& rate = table.last().setting;
        rate.control = ModulationModel::rate_control(lfo.on_times_ten());
        rate.value = lfo.rate_hz;
        rate.modulatable = false;
        rate.modulation = {};
        table.last().map = {};
        table.last().set = [&model, id, control = rate.control](double value, Gesture gesture) {
            return model.set_setting(id, S::rate, std::clamp(value, control.min, control.max),
                                     gesture);
        };
    }
    cell(S::shape, "Shape: above 0 what the cycle starts with takes longer, below 0 shorter "
                   "(double-click to reset)");
    table.enable(engine::takes_shape(lfo.waveform)); // LFO-4
    add_steps(table, module, lfo);
    table.column();
    cell(S::jitter, "Jitter: how much of the LFO is random (double-click to turn off)");
    cell(S::smooth, "Smooth: turns sudden changes into slopes (double-click to turn off)");
    add_level_and_bias(table, module);
    table.column();
    cell(S::phase, "Phase: where in the waveform the cycle starts (double-click to reset)");
    cell(S::hold, "Freezes the LFO where it is, until this is switched off again");
    table.toggle("x10", lfo.on_times_ten(),
                 "Runs an LFO that is not synced ten times as fast, up to 400 Hz",
                 [&model, target, id](double on, Gesture) {
                     return model.set_lfo_times_ten(target, id, on >= 0.5);
                 });
    table.enable(!lfo.synced);
    table.button(What::press, !lfo.synced && !lfo.hold && !per_voice);
}

void add_settings(Table& table, const Module& module, const engine::Envelope&, bool per_voice)
{
    using S = engine::EnvelopeSetting;
    const auto cell = [&](std::size_t which, const char* tip, const char* name = nullptr) {
        table.setting(module.modulator, which, tip, name);
    };
    cell(S::mode, "Mode: the stages it has. AD goes up and down however long it is held, AR and "
                  "ASR up and, let go, down, ADSR has a sustain level, and DAHDSR a delay and a "
                  "hold too");
    cell(S::loop, "While it is held it starts again instead of waiting");
    table.trigger(module, "Trigger: what starts it, and holds it until it lets go");
    table.enable(!per_voice); // its notes start it, and each has its own
    table.button(What::press, !per_voice);
    cell(S::from_zero, "Started again, it rises from 0 rather than from where it is", "From zero");
    cell(S::legato,
         "Notes that overlap start it once, with the first, and let it go with the last");
    table.enable(!per_voice);
    table.column();
    cell(S::delay, "Delay: how long it waits before it rises (double-click to reset)");
    cell(S::attack, "Attack: how long it takes to rise to its peak (double-click to reset)");
    cell(S::hold, "Hold: how long it stays at its peak (double-click to reset)");
    cell(S::decay, "Decay: how long it takes to fall to the sustain level (double-click to reset)");
    cell(S::sustain, "Sustain: the level it stays at while it is held (double-click to reset)");
    table.column();
    cell(S::release, "Release: how long it takes to fall to 0 once let go (double-click to reset)");
    constexpr auto curve = "Curve: above 0 it goes most of its way early, below 0 late "
                           "(double-click to reset)";
    for (const std::size_t each : {S::attack_curve, S::decay_curve, S::release_curve}) {
        cell(each, curve);
        table.in_percent();
    }
    cell(S::velocity,
         "Velocity: how much a note's velocity scales its peak (double-click to turn off)");
    table.column();
    add_level_and_bias(table, module);
}

void add_settings(Table& table, const Module& module, const engine::StepSequencer& sequencer,
                  bool per_voice)
{
    using S = engine::StepSequencerSetting;
    const auto cell = [&](std::size_t which, const char* tip) {
        table.setting(module.modulator, which, tip);
    };
    cell(S::synced, "Keeps the steps in step with the transport, each a note value or bars long");
    if (sequencer.synced) {
        cell(S::length, "Length: how long a step lasts, in step with the transport");
    } else {
        cell(S::rate, "Rate: steps a second, when it is not synced (double-click to reset)");
    }
    table.column();
    cell(S::direction, "Direction: the order it plays its steps in");
    std::vector<std::string>& directions = table.last().setting.choices;
    directions.clear();
    for (const auto& [direction, word] : engine::step_direction_words) {
        directions.push_back(ModulationModel::direction_name(direction));
    }
    table.trigger(module, "Trigger: what starts it from its first step, when it is not synced");
    table.enable(!per_voice);
    table.column();
    cell(S::glide, "Glide: the part of each step spent sliding from the one before (double-click "
                   "to turn off)");
    cell(S::randomness, "Randomness: how much of each step is a random value, the same each time "
                        "the song is played from the start (double-click to turn off)");
    table.column();
    add_level_and_bias(table, module);
}

void add_settings(Table& table, const Module& module, const engine::RandomModulator& random,
                  bool per_voice)
{
    using S = engine::RandomSetting;
    const auto cell = [&](std::size_t which, const char* tip) {
        table.setting(module.modulator, which, tip);
        // Glide and Step Size do nothing for some algorithms, and say so.
        table.enable(ModulationModel::uses(random.algorithm, which));
    };
    cell(S::algorithm,
         "Algorithm: how it moves. Drift is slow and smooth, Wander stays near where it was, "
         "Turbulence has fast motion on top, and Hold jumps. Bell jumps too, mostly near the "
         "middle, Shuffle takes each value once, Loop repeats a pattern, Bursts jumps now and "
         "then, and Chaos circles round one side and then the other");
    cell(S::synced,
         "Keeps it in step with the transport, a new value each note value or some bars");
    if (random.synced) {
        cell(S::length, "Length: how long it takes to a new value, in step with the transport");
    } else {
        cell(S::rate, "Rate: new values a second, when it is not synced (double-click to reset)");
    }
    table.column();
    table.trigger(module, "Trigger: what starts its sequence again, when it is not synced");
    table.enable(!per_voice);
    table.button(What::press, !random.synced && !per_voice);
    table.button(What::reseed, true);
    table.column();
    cell(S::step_size, "Step Size: with Wander, the furthest it goes from one value to the next "
                       "(double-click to reset)");
    table.in_percent();
    cell(S::glide, "Glide: the part of each step spent sliding from the value before "
                   "(double-click to turn off)");
    for (const auto& [which, tip] :
         {std::pair{S::values, "Values: how many Shuffle goes through, or how long the pattern of "
                               "Loop is (double-click to reset)"},
          std::pair{S::change, "Change: how likely a value of the pattern is another the next time "
                               "round (double-click to turn off)"},
          std::pair{S::density,
                    "Density: how many of the steps are a burst (double-click to reset)"}}) {
        if (ModulationModel::uses(random.algorithm, which)) {
            cell(which, tip);
        }
    }
    table.setting(module.modulator, engine::ModulatorSetting::level,
                  "Level: how far it goes, for all its mappings (double-click to reset)");
    table.column();
    table.setting(module.modulator, engine::ModulatorSetting::bias,
                  "Bias: moves it up or down (double-click to reset)");
}

void add_settings(Table& table, const Module& module, const engine::Follower& follower, bool)
{
    using S = engine::FollowerSetting;
    const auto cell = [&](std::size_t which, const char* tip) {
        table.setting(module.modulator, which, tip);
    };
    const std::vector<ModulationModel::Choice> choices = table.model.choices(module.modulator);
    const auto choice = [&](const ModulationModel::Choice& of, std::string name,
                            std::vector<std::string> names, const char* tip) {
        table.list(std::move(name), std::move(names), static_cast<double>(of.value), tip,
                   [of](double value, Gesture) {
                       return item(value) < of.choices.size() ? of.choose(item(value))
                                                              : std::string();
                   });
    };
    choice(choices.at(0), "Follows", choices.at(0).choices,
           "Follows: the track whose sound it measures, or Main");
    std::vector<std::string> taps;
    for (const juce::String& name : tap_names()) {
        taps.push_back(name.toStdString());
    }
    choice(choices.at(1), "Tap point", std::move(taps),
           "Tap point: where on that track it listens");
    cell(S::detect, "Detect: Peak follows the sound's peaks, RMS its average power");
    cell(S::scale,
         "Scale: Linear gives the level as it is, Decibels from the floor to the ceiling");
    cell(S::gain, "Gain: raises or lowers the sound before it is measured");
    table.column();
    cell(S::rise, "Rise: how fast it follows the sound getting louder");
    cell(S::fall, "Fall: how fast it follows the sound getting quieter");
    cell(S::floor, "Floor: the level that gives 0, on the Decibels scale");
    cell(S::ceiling, "Ceiling: the level that gives the most, on the Decibels scale");
    table.setting(module.modulator, S::low_cut, "Leaves out the sound below the low cut",
                  "Cut lows");
    table.column();
    cell(S::low_cut_hz, "Low cut: below this the sound is left out, when Cut lows is on");
    table.last().shown_name = "Low cut"; // their names are too long for their place
    table.setting(module.modulator, S::high_cut, "Leaves out the sound above the high cut",
                  "Cut highs");
    cell(S::high_cut_hz, "High cut: above this the sound is left out, when Cut highs is on");
    table.last().shown_name = "High cut";
    table.setting(module.modulator, S::delay_synced,
                  "Keeps the delay in step with the transport, a note value long", "Sync");
    if (follower.delay_synced) {
        cell(S::delay_note, "Delay: how long after the sound it moves, in step with the transport");
    } else {
        cell(S::delay, "Delay: how long after the sound it moves, when not synced");
    }
    table.column();
    add_level_and_bias(table, module);
}

void add_settings(Table& table, const Module& module, const engine::ClipModulation&, bool)
{
    table.setting(module.modulator, engine::ModulatorSetting::level,
                  "Level: how far the clips' curves go, for all its mappings (double-click to "
                  "reset)");
    table.column();
    table.setting(module.modulator, engine::ModulatorSetting::bias,
                  "Bias: moves the clips' curves up or down (double-click to reset)");
    table.column();
}

} // namespace

std::vector<SourceSetting> source_settings(ModulationModel& model,
                                           const ModulationModel::View& view)
{
    if (!view.selected) {
        return {};
    }
    Table table(model, view, *view.selected);
    if (const Module* const module = view.selected_module()) {
        std::visit(
            [&]<class Kind>(const Kind& kind) {
                // The others have all theirs on their strips (TOOL-41).
                if constexpr (requires { add_settings(table, *module, kind, view.per_voice); }) {
                    add_settings(table, *module, kind, view.per_voice);
                }
            },
            module->modulator.kind);
    } else if (const auto macro = std::ranges::find_if(
                   view.macros,
                   [&view](const auto& each) {
                       return view.selected == engine::ModulationSource{each.id};
                   });
               macro != view.macros.end()) {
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
