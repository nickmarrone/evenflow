// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/media_copies.hpp>
#include <evenflow/engine/project_file.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/midi_note.hpp>

#include "setting_limits.hpp"
#include "json.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace evenflow::engine {
namespace {

namespace fs = std::filesystem;
using json::Value;

// What the document's "format" says: this is an Evenflow Project.
constexpr std::string_view format_name = "evenflow-project";
// How -infinity dB (silence) is written: JSON has no infinity.
constexpr std::string_view minus_infinity_text = "-inf";

// The launch quantization grids by name, in the order of QuantizationGrid.
constexpr std::array<std::string_view, 10> grid_names = {
    "none",       "eight_bars",   "four_bars",   "two_bars",       "one_bar",
    "half_note",  "quarter_note", "eighth_note", "sixteenth_note", "thirty_second_note",
};
static_assert(static_cast<std::size_t>(QuantizationGrid::thirty_second_note) + 1 ==
              grid_names.size());

// What a voice puts out, as a Source (CV-17).
constexpr std::array<std::pair<std::string_view, NoteValue>, 8> note_value_kinds = {{
    {"note_velocity", NoteValue::velocity},
    {"note_pitch", NoteValue::pitch},
    {"note_random", NoteValue::random},
    {"note_gate", NoteValue::gate},
    {"note_bend", NoteValue::bend},
    {"note_pressure", NoteValue::pressure},
    {"note_slide", NoteValue::slide},
    {"note_release", NoteValue::release},
}};

constexpr std::array<std::pair<std::string_view, VoiceOutput>, 3> voice_source_kinds = {{
    {"voice_pitch", VoiceOutput::pitch},
    {"voice_gate", VoiceOutput::gate},
    {"voice_velocity", VoiceOutput::velocity},
}};

// ---- Writing --------------------------------------------------------------

Value decibels_value(double db)
{
    if (std::isinf(db) && db < 0) {
        return Value::string(std::string(minus_infinity_text));
    }
    return Value::number(db);
}

Value colour_value(const std::optional<Colour>& colour)
{
    if (!colour) {
        return {};
    }
    static constexpr char hex[] = "0123456789abcdef";
    std::string text = "#";
    for (const std::uint8_t part : {colour->red, colour->green, colour->blue}) {
        text += hex[part >> 4];
        text += hex[part & 0xf];
    }
    return Value::string(std::move(text));
}

Value time_signature_value(TimeSignature signature)
{
    Value value = Value::object(true);
    value.add("numerator", Value::integer(static_cast<std::uint64_t>(signature.numerator)));
    value.add("denominator", Value::integer(static_cast<std::uint64_t>(signature.denominator)));
    return value;
}

// In the order of LaunchMode.
constexpr std::array<std::string_view, 4> launch_mode_names{"trigger", "gate", "toggle",
                                                            "repeat"};

// Only one that is not the default (GRID-30): older files have none.
void add_launch_mode(Value& clip, LaunchMode mode)
{
    if (mode != LaunchMode::trigger) {
        clip.add("launch_mode",
                 Value::string(std::string(launch_mode_names[static_cast<std::size_t>(mode)])));
    }
}

Value quantization_value(LaunchQuantization quantization)
{
    Value value = Value::object(true);
    value.add("grid", Value::string(std::string(grid_names[static_cast<std::size_t>(quantization.grid)])));
    value.add("triplet", Value::boolean(quantization.triplet));
    return value;
}

// The tempo in BPM, exactly: its whole hundredths written as a decimal
// ("120", "120.5", "98.76"), never through a double.
Value tempo_value(Tempo tempo)
{
    const std::int32_t hundredths = tempo.hundredths_of_bpm();
    std::string text = std::to_string(hundredths / 100);
    if (const std::int32_t fraction = hundredths % 100; fraction != 0) {
        text += '.';
        text += static_cast<char>('0' + fraction / 10);
        if (fraction % 10 != 0) {
            text += static_cast<char>('0' + fraction % 10);
        }
    }
    return Value::number_text(std::move(text));
}

// A media path as written: UTF-8 with '/' between names on every platform.
Value path_value(const fs::path& path)
{
    return Value::string(utf8_generic(path));
}

Value id_value(auto id)
{
    return Value::integer(static_cast<std::uint64_t>(id));
}

Value tick_value(const std::optional<Tick>& tick)
{
    return tick ? Value::integer(static_cast<std::uint64_t>(*tick)) : Value{};
}

// In the order of NextChoice.
constexpr std::array<std::string_view, 10> next_choice_names{
    "play_on", "stop", "again", "previous", "next", "first", "last", "any", "other", "jump"};

// Only one that is not as in a new clip or Scene (NEXT-1).
void add_next_action(Value& clip, const NextAction& action, const NextAction& as_new = {})
{
    if (action == as_new) {
        return;
    }
    const auto choice = [](const NextAction::Choice& from) {
        Value value = Value::object(true);
        value.add("what", Value::string(std::string(
                              next_choice_names[static_cast<std::size_t>(from.what)])));
        if (from.what == NextChoice::jump) {
            value.add("scene", id_value(from.scene));
        }
        return value;
    };
    Value& value = clip.add("next_action", Value::object());
    value.add("on", Value::boolean(action.on));
    value.add("a", choice(action.a));
    value.add("b", choice(action.b));
    value.add("chance", Value::integer(static_cast<std::uint64_t>(action.chance)));
    value.add("fixed", Value::boolean(action.fixed));
    value.add("times", Value::integer(static_cast<std::uint64_t>(action.times)));
    value.add("length", tick_value(action.length));
}

void add_points(Value& entry, const AutomationPoints& all, bool level);

// What the curves of a note are called.
constexpr std::array<std::pair<NoteExpressionKind, std::string_view>, note_expression_kinds>
    note_curve_keys{{{NoteExpressionKind::bend, "bend"},
                     {NoteExpressionKind::pressure, "pressure"},
                     {NoteExpressionKind::slide, "slide"}}};

// Where the clip is comes first in it: its Scene, or its position on the Timeline and how
// long it goes on looping there.
using Placed = std::variant<SceneId, const TimelineClip*>;

void add_place(Value& value, const Placed& placed)
{
    if (const SceneId* const scene = std::get_if<SceneId>(&placed)) {
        value.add("scene", id_value(*scene));
        return;
    }
    const TimelineClip& on = *std::get<const TimelineClip*>(placed);
    value.add("position", Value::integer(static_cast<std::uint64_t>(on.position)));
    if (on.loops()) {
        value.add("plays_for", Value::integer(static_cast<std::uint64_t>(on.length)));
    }
    const auto add_fade = [&value](const char* name, const Fade& fade) {
        if (fade != Fade{}) {
            Value& to = value.add(name, Value::object());
            to.add("length", Value::integer(static_cast<std::uint64_t>(fade.length)));
            to.add("curve", Value::number(fade.curve));
        }
    };
    add_fade("fade_in", on.fade_in);
    add_fade("fade_out", on.fade_out);
    if (on.crossfade) {
        Value& to = value.add("crossfade", Value::object());
        to.add("length", tick_value(on.crossfade->length));
        to.add("shape", Value::string(on.crossfade->shape == Crossfade::Shape::equal_gain
                                          ? "equal_gain"
                                          : "equal_power"));
    }
}

void add_anchors(Value& value, const std::vector<Anchor>& all)
{
    // One Anchor to a line (PRJ-3).
    Value& anchors = value.add("anchors", Value::array());
    for (const Anchor& anchor : all) {
        Value item = Value::object(true);
        item.add("sample", Value::integer(anchor.sample));
        item.add("tick", Value::integer(static_cast<std::uint64_t>(anchor.tick)));
        anchors.push(std::move(item));
    }
}

// What a clip of either kind has for its place in a Slot: how it looks and how it starts.
template <class Clip>
void add_launching(Value& value, const Clip& clip)
{
    value.add("active", Value::boolean(clip.active));
    value.add("colour", colour_value(clip.colour));
    value.add("time_signature",
              clip.time_signature ? time_signature_value(*clip.time_signature) : Value{});
    value.add("launch_quantization",
              clip.launch_quantization ? quantization_value(*clip.launch_quantization) : Value{});
    add_launch_mode(value, clip.launch_mode);
    if (clip.legato) {
        value.add("legato", Value::boolean(true));
    }
    if (clip.velocity_to_volume > 0.0) {
        value.add("velocity_to_volume", Value::number(clip.velocity_to_volume));
    }
    add_next_action(value, clip.next_action);
    if (clip.frozen) { // FRZ-9
        const FrozenSound& sound = *clip.frozen;
        Value& frozen = value.add("frozen", Value::object());
        frozen.add("file", path_value(sound.file));
        frozen.add("tempo", tempo_value(sound.tempo));
        frozen.add("begin", Value::integer(static_cast<std::uint64_t>(sound.begin)));
        frozen.add("end", Value::integer(static_cast<std::uint64_t>(sound.end)));
        frozen.add("tail", Value::integer(static_cast<std::uint64_t>(sound.tail)));
        if (sound.loop_begin) {
            frozen.add("loop_begin", Value::integer(static_cast<std::uint64_t>(*sound.loop_begin)));
        }
        add_anchors(frozen, sound.anchors);
    }
    if (clip.groove) { // GRV-3
        Value& groove = value.add("groove", Value::object());
        groove.add("groove", Value::integer(static_cast<std::uint64_t>(clip.groove->groove)));
        groove.add("timing", Value::number(clip.groove->timing));
        groove.add("velocity", Value::number(clip.groove->velocity));
        groove.add("quantize", Value::number(clip.groove->quantize));
        groove.add("random", Value::number(clip.groove->random));
    }
}

// The scale of a clip or the Project (NOTE-9), if it has one: its root and the semitones above.
void add_scale(Value& value, const std::optional<Scale>& scale)
{
    if (!scale) {
        return;
    }
    Value& there = value.add("scale", Value::object(true));
    there.add("root", Value::integer(scale->root));
    Value& steps = there.add("steps", Value::array(true));
    for (int above = 0; above < Scale::pitches; ++above) {
        if (((static_cast<unsigned>(scale->steps) >> above) & 1U) != 0) {
            steps.push(Value::integer(static_cast<std::uint64_t>(above)));
        }
    }
}

Value clip_value(const AudioClip& clip, const Placed& placed)
{
    Value value = Value::object();
    value.add("id", id_value(clip.id));
    add_place(value, placed);
    value.add("name", Value::string(clip.name));
    value.add("file", path_value(clip.file));
    value.add("start", Value::integer(clip.start));
    value.add("end", clip.end ? Value::integer(*clip.end) : Value{});
    value.add("gain_db", decibels_value(clip.gain_db));
    value.add("declick", Value::boolean(clip.declick));
    add_launching(value, clip);
    value.add("stretch", Value::boolean(clip.stretch));
    value.add("stretch_mode", Value::string(std::string(
                                  word_for(clip.stretch_mode, stretch_mode_words))));
    if (clip.slices != SliceSettings{}) {
        Value& slices = value.add("slices", Value::object());
        slices.add("cut_at",
                   Value::string(std::string(word_for(clip.slices.cut_at, cut_at_words))));
        slices.add("length", Value::number(clip.slices.length));
        slices.add("fill", Value::boolean(clip.slices.fill));
    }
    value.add("transpose", Value::number(clip.transpose));
    value.add("detune_cents", Value::number(clip.detune_cents));
    value.add("preserve_formants", Value::boolean(clip.preserve_formants));
    value.add("source_tempo", tempo_value(clip.source_tempo));
    if (clip.tempo_from != TempoFrom::unknown) { // how it was found (AUD-54)
        value.add("tempo_from",
                  Value::string(std::string(word_for(clip.tempo_from, tempo_from_words))));
        value.add("tempo_sure", Value::boolean(clip.tempo_sure));
    }
    add_anchors(value, clip.anchors);
    if (!clip.gaps.empty()) { // where the device lost some (REC-32)
        Value& gaps = value.add("gaps", Value::array());
        for (const RecordingGap& gap : clip.gaps) {
            Value& one = gaps.push(Value::object());
            one.add("frame", Value::integer(gap.frame));
            one.add("lost", Value::integer(gap.lost));
        }
    }
    if (const AudioClip plain; clip.transient_sensitivity != plain.transient_sensitivity
                               || clip.added_transients != plain.added_transients
                               || clip.removed_transients != plain.removed_transients) {
        // The user's own changes to what is found in the file (AUD-53).
        Value& transients = value.add("transients", Value::object());
        transients.add("sensitivity", Value::number(clip.transient_sensitivity));
        const auto add_frames = [&transients](const char* key, const auto& frames) {
            Value& list = transients.add(key, Value::array());
            for (const std::size_t frame : frames) {
                list.push(Value::integer(frame));
            }
        };
        add_frames("added", clip.added_transients);
        add_frames("removed", clip.removed_transients);
    }
    value.add("start_tick", Value::integer(static_cast<std::uint64_t>(clip.start_tick)));
    value.add("end_tick", tick_value(clip.end_tick));
    value.add("loop", Value::boolean(clip.loop));
    value.add("loop_start", tick_value(clip.loop_start));
    value.add("loop_length", tick_value(clip.loop_length));
    if (clip.reversed) {
        // Where all is before it is turned round (TED-10).
        const ClipPositions& before = *clip.reversed;
        Value& turned = value.add("reversed", Value::object());
        turned.add("start", Value::integer(before.start));
        turned.add("end", before.end ? Value::integer(*before.end) : Value{});
        add_anchors(turned, before.anchors);
        turned.add("start_tick", Value::integer(static_cast<std::uint64_t>(before.start_tick)));
        turned.add("end_tick", tick_value(before.end_tick));
        turned.add("loop_start", tick_value(before.loop_start));
        turned.add("loop_length", tick_value(before.loop_length));
    }
    return value;
}

// A MIDI clip: its properties, one key per line, then its notes, one to a
// line (PRJ-3). It keeps no file (MID-2).
Value midi_clip_value(const MidiClip& clip, const Placed& placed)
{
    Value value = Value::object();
    value.add("id", id_value(clip.id));
    add_place(value, placed);
    value.add("name", Value::string(clip.name));
    value.add("length", Value::integer(static_cast<std::uint64_t>(clip.length)));
    value.add("start", Value::integer(static_cast<std::uint64_t>(clip.start)));
    value.add("end", tick_value(clip.end));
    value.add("loop", Value::boolean(clip.loop));
    value.add("loop_start", tick_value(clip.loop_start));
    value.add("loop_length", tick_value(clip.loop_length));
    add_launching(value, clip);
    Value& notes = value.add("notes", Value::array());
    for (const MidiNote& note : clip.notes) {
        Value& item = notes.push(Value::object(true));
        item.add("pitch", Value::integer(note.pitch));
        item.add("start", Value::integer(static_cast<std::uint64_t>(note.start)));
        item.add("length", Value::integer(static_cast<std::uint64_t>(note.length)));
        item.add("velocity", Value::integer(note.velocity));
        if (note.off) {
            item.add("off", Value::boolean(true));
        }
        const MidiNote usual;
        if (note.chance != usual.chance) {
            item.add("chance", Value::integer(note.chance));
        }
        if (note.velocity_spread != usual.velocity_spread) {
            item.add("velocity_spread", Value::integer(note.velocity_spread));
        }
        if (note.repeats != usual.repeats) {
            item.add("repeats", Value::integer(note.repeats));
        }
        if (note.group != usual.group) {
            item.add("group", Value::integer(note.group));
        }
        if (note.release != usual.release) {
            item.add("release", Value::integer(note.release));
        }
        for (const auto& [kind, key] : note_curve_keys) {
            if (const AutomationPoints& points = note.curves.points(kind); !points.empty()) {
                add_points(item.add(std::string(key), Value::object(true)), points, false);
            }
        }
    }
    add_scale(value, clip.scale);
    return value;
}

// A value of an effect's setting (effects.hpp).
Value setting_value(const EffectSetting& setting, double value)
{
    switch (setting.type) {
    case EffectSetting::Type::decibels:
        return decibels_value(value);
    case EffectSetting::Type::flag:
        return Value::boolean(value != 0.0);
    case EffectSetting::Type::list:
        return Value::string(std::string(setting.choices[static_cast<std::size_t>(value)].word));
    case EffectSetting::Type::number:
        break;
    }
    return Value::number(value);
}

// Writes what something describes of its settings (settings.hpp).
class SettingWriter {
public:
    explicit SettingWriter(Value& entry) : entry_(entry) {}

    void output(std::string_view key, const std::optional<std::string>& name)
    {
        add(key, name ? Value::string(*name) : Value{});
    }
    void table(std::string_view key, const std::optional<std::string>& name)
    {
        if (name) {
            add(key, Value::string(*name));
        }
    }
    template <typename... Limits>
    void number(std::string_view key, double value, Limits...)
    {
        add(key, Value::number(value));
    }
    void whole(std::string_view key, int value, int, int) { add(key, Value::number(value)); }
    void whole_or_off(std::string_view key, int value, int, int most)
    {
        whole(key, value, 0, most);
    }
    void level(std::string_view key, double value, double) { add(key, decibels_value(value)); }
    template <typename Allowed>
    void choice(std::string_view key, int value, const Allowed&)
    {
        add(key, Value::number(value));
    }
    template <typename Word, std::size_t Count>
    void word(std::string_view key, Word value, const std::array<SettingWord<Word>, Count>& words)
    {
        add(key, Value::string(std::string(word_for(value, words))));
    }
    void name(std::string_view key, const std::string& value) { add(key, Value::string(value)); }
    void text(std::string_view key, const std::string& value) { add(key, Value::string(value)); }
    void own_name(std::string_view key, const std::string& value)
    {
        if (!value.empty()) {
            text(key, value);
        }
    }
    void parameters(std::string_view key, const std::vector<std::uint32_t>& ids, std::size_t)
    {
        if (ids.empty()) {
            return;
        }
        Value& list = entry_.add(std::string(key), Value::array(true));
        for (const std::uint32_t id : ids) {
            list.push(Value::number(id));
        }
    }
    void flag(std::string_view key, bool value, bool fallback)
    {
        if (value != fallback) {
            add(key, Value::boolean(value));
        }
    }
    void effect(std::string_view key, EffectKind effect, const std::vector<double>& values)
    {
        const EffectType& type = effect_type(effect);
        add(key, Value::string(std::string(type.key)));
        for (std::size_t n = 0; n < values.size(); ++n) {
            const EffectSetting& setting = type.settings[n];
            add(setting.key, setting_value(setting, values[n]));
        }
    }
    void track(std::string_view key, const std::optional<TrackId>& track)
    {
        if (track) {
            add(key, id_value(*track));
        }
    }
    void sidechain(std::string_view key, const Sidechain& sidechain)
    {
        if (sidechain == Sidechain{}) {
            return;
        }
        Value& entry = entry_.add(std::string(key), Value::object(true));
        if (sidechain.source) {
            entry.add("source", id_value(*sidechain.source));
        }
        SettingWriter(entry).word("tap", sidechain.tap, tap_point_words);
        entry.add("gain_db", decibels_value(sidechain.gain_db));
    }
    template <std::size_t Size>
    void numbers(std::string_view key, const std::array<double, Size>& values, int count,
                 double, double)
    {
        Value& list = entry_.add(std::string(key), Value::array(true));
        for (int n = 0; n < count; ++n) {
            list.push(Value::number(values[static_cast<std::size_t>(n)]));
        }
    }
    template <typename Item>
    void each(std::string_view key, const std::vector<Item>& items, std::size_t)
    {
        Value& list = entry_.add(std::string(key), Value::array(true));
        for (const Item& item : items) {
            SettingWriter writer(list.push(Value::object(true)));
            Item::describe(item, writer);
        }
    }
    void id(std::string_view key, int number)
    {
        whole(key, number, 0, std::numeric_limits<int>::max());
    }
    template <typename Item>
    void any(std::string_view key, const std::vector<Item>& items, std::size_t most)
    {
        if (!items.empty()) {
            each(key, items, most);
        }
    }

private:
    void add(std::string_view key, Value value)
    {
        entry_.add(std::string(key), std::move(value));
    }

    Value& entry_;
};

void add_chain(Value& value, const std::vector<Device>& devices);

// A track's or a Layer's volume, pan, mute and solo.
void add_strip(Value& value, const MixerStrip& strip)
{
    Value& mixer = value.add("mixer", Value::object(true));
    mixer.add("volume_db", decibels_value(strip.volume_db));
    mixer.add("pan", Value::number(strip.pan));
    mixer.add("mute", Value::boolean(strip.mute));
    mixer.add("solo", Value::boolean(strip.solo));
    // Only when it is (MIX-13).
    if (strip.solo_safe) {
        mixer.add("solo_safe", Value::boolean(true));
    }
    if (strip.side != CrossfadeSide::none) { // XFD-1
        mixer.add("crossfade", Value::string(strip.side == CrossfadeSide::a ? "a" : "b"));
    }
}

void add_zone(Value& value, const char* name, const NoteZone& zone)
{
    Value& entry = value.add(name, Value::object(true));
    entry.add("low", Value::number(zone.low));
    entry.add("high", Value::number(zone.high));
    entry.add("fade_low", Value::number(zone.fade_low));
    entry.add("fade_high", Value::number(zone.fade_high));
}

void add_modulators(Value& value, const std::vector<Modulator>& modulators);

void fill_device(Value& entry, const Device& device)
{
    entry.add("id", id_value(id_of(device)));
    std::visit(
        [&entry](const auto& kind) {
            using Kind = std::remove_cvref_t<decltype(kind)>;
            entry.add("kind", Value::string(std::string(Kind::kind)));
            SettingWriter writer(entry);
            Kind::describe(kind, writer);
        },
        device);
    // The settings of the state an effect is not in (DEV-1), once it has been in both.
    if (const auto* const effect = std::get_if<EffectDevice>(&device);
        effect != nullptr && !effect->other.empty()) {
        SettingWriter(entry.add("other", Value::object(true)))
            .effect("effect", effect->effect, effect->other);
    }
    // A Stack's colour, only when it has one, and its Layers (STK-1, STK-3).
    if (const auto* const stack = std::get_if<StackDevice>(&device)) {
        if (stack->colour) {
            entry.add("colour", colour_value(stack->colour));
        }
        if (!stack->macros.empty()) {
            Value& macros = entry.add("macros", Value::array(true));
            for (const Macro& macro : stack->macros) {
                Value& value = macros.push(Value::object(true));
                value.add("id", id_value(macro.id));
                value.add("tag", Value::number(macro.tag));
                if (!macro.name.empty()) {
                    value.add("name", Value::string(macro.name));
                }
                if (macro.colour) {
                    value.add("colour", colour_value(macro.colour));
                }
                value.add("value", Value::number(macro.value));
                value.add("default", Value::number(macro.default_value));
            }
        }
        add_modulators(entry, stack->modulators);
        Value& layers = entry.add("layers", Value::array());
        for (const Layer& layer : stack->layers) {
            Value& value = layers.push(Value::object(true));
            value.add("id", id_value(layer.id));
            value.add("name", Value::string(layer.name));
            if (layer.colour) {
                value.add("colour", colour_value(layer.colour));
            }
            add_strip(value, layer.strip);
            // Only one that is not the whole range (STK-20).
            if (layer.zones.keys != NoteZones{}.keys) {
                add_zone(value, "keys", layer.zones.keys);
            }
            if (layer.zones.velocities != NoteZones{}.velocities) {
                add_zone(value, "velocities", layer.zones.velocities);
            }
            if (layer.selector != NoteZone{}) {
                add_zone(value, "selector", layer.selector);
            }
            add_chain(value, layer.devices);
        }
    }
}

constexpr InputMonitor monitor_kinds[] = {InputMonitor::automatic, InputMonitor::on,
                                         InputMonitor::off};

std::string monitor_name(InputMonitor monitor)
{
    switch (monitor) {
    case InputMonitor::automatic: return "auto";
    case InputMonitor::on: return "on";
    case InputMonitor::off: break;
    }
    return "off";
}

// Adds the Modulators (LFO-1, MOD-17) of a track, Main or the Project to what
// describes it.
void add_modulators(Value& value, const std::vector<Modulator>& modulators)
{
    if (modulators.empty()) {
        return;
    }
    Value& list = value.add("modulators", Value::array());
    for (const Modulator& modulator : modulators) {
        Value& entry = list.push(Value::object(true));
        entry.add("id", id_value(modulator.id));
        entry.add("kind", Value::string(modulator_kind_word(modulator.kind)));
        entry.add("tag", Value::number(modulator.tag));
        if (modulator.colour) {
            entry.add("colour", colour_value(modulator.colour));
        }
        SettingWriter writer(entry);
        Modulator::describe(modulator, writer);
        if (!modulator.outputs.empty()) {
            writer.each("outputs", modulator.outputs, modulator.outputs.size());
        }
        std::visit(
            [&writer]<typename Kind>(const Kind& kind) { Kind::describe(kind, writer); },
            modulator.kind);
    }
}

// Says which voice: they count from 1 in the document, as they do on screen.
void add_voice(Value& value, DeviceId device, std::size_t voice)
{
    value.add("device", id_value(device));
    value.add("voice", Value::integer(static_cast<std::uint64_t>(voice + 1)));
}

// What says which one of its kind a Destination is, beside its kind: one of
// these for each kind.
void add_fields(Value&, const Project&, const MainVolumeDestination&) {} // there is one
void add_fields(Value&, const Project&, const CrossfaderDestination&) {}
void add_fields(Value&, const Project&, const GrooveAmountDestination&) {}
void add_fields(Value& value, const Project&, const TrackVolumeDestination& volume)
{
    value.add("track", id_value(volume.track));
}
void add_fields(Value& value, const Project&, const TrackPanDestination& pan)
{
    value.add("track", id_value(pan.track));
}
void add_fields(Value& value, const Project&, const TrackMuteDestination& mute)
{
    value.add("track", id_value(mute.track));
}
void add_fields(Value& value, const Project&, const SendLevelDestination& send)
{
    value.add("track", id_value(send.track));
    value.add("to", id_value(send.to));
}
void add_fields(Value& value, const Project&, const CvLevelDestination& level)
{
    value.add("device", id_value(level.device));
}
void add_fields(Value& value, const Project&, const AmountDestination& strength)
{
    value.add("amount", id_value(strength.amount));
}
void add_fields(Value& value, const Project&, const PluginParameterDestination& moved)
{
    value.add("device", id_value(moved.device));
    value.add("parameter", Value::integer(moved.parameter));
}
// By its key in the effect's table.
void add_fields(Value& value, const Project& project, const EffectSettingDestination& set)
{
    value.add("device", id_value(set.device));
    value.add("setting", Value::string(std::string(project.effect_setting(set)->key)));
}
void add_fields(Value& value, const Project&, const VoicePitchDestination& pitch)
{
    add_voice(value, pitch.device, pitch.voice);
}
// By its key in its kind's table.
void add_fields(Value& value, const Project& project, const ModulatorSettingDestination& set)
{
    value.add("modulator", id_value(set.modulator));
    const auto settings = modulator_settings(project.modulator(set.modulator).kind);
    value.add("setting", Value::string(std::string(settings[set.setting].key)));
}

constexpr std::pair<LayerSetting, std::string_view> layer_setting_words[] = {
    {LayerSetting::volume, "volume"},
    {LayerSetting::pan, "pan"},
    {LayerSetting::mute, "mute"},
};

void add_fields(Value& value, const Project&, const LayerSettingDestination& set)
{
    value.add("layer", id_value(set.layer));
    for (const auto& [setting, word] : layer_setting_words) {
        if (setting == set.setting) {
            value.add("setting", Value::string(std::string(word)));
        }
    }
}

void add_fields(Value& value, const Project&, const LayerSelectorDestination& selector)
{
    value.add("stack", id_value(selector.stack));
}

void add_fields(Value& value, const Project&, const MacroDestination& set)
{
    value.add("macro", id_value(set.macro));
}

constexpr std::pair<NotesJack, std::string_view> notes_jack_words[] = {
    {NotesJack::pitch, "pitch"},
    {NotesJack::gate, "gate"},
    {NotesJack::velocity, "velocity"},
};

// What takes notes, by its id: a track, a Layer or a module.
void add_notes_input(Value& value, const NotesInput& input)
{
    constexpr std::array<const char*, 3> keys{"track", "layer", "module"};
    std::visit([&](const auto id) { value.add(keys.at(input.index()), id_value(id)); }, input);
}

void add_fields(Value& value, const Project&, const NotesJackDestination& of)
{
    add_notes_input(value, of.to);
    for (const auto& [jack, word] : notes_jack_words) {
        if (jack == of.jack) {
            value.add("jack", Value::string(std::string(word)));
        }
    }
}

struct ControlKindWord {
    ControlKind kind;
    std::string_view word;
};
constexpr std::array<ControlKindWord, 6> control_kind_words{{
    {ControlKind::control_change, "control change"},
    {ControlKind::note, "note"},
    {ControlKind::pitch_bend, "pitch bend"},
    {ControlKind::channel_pressure, "channel pressure"},
    {ControlKind::program_change, "program change"},
    {ControlKind::fine_control_change, "control change of 14 bits"},
}};

// Which control a mapping is for.
void add_control(Value& entry, const ControlMessages& control)
{
    for (const auto& [kind, word] : control_kind_words) {
        if (kind == control.kind) {
            entry.add("control", Value::string(std::string(word)));
        }
    }
    entry.add("number", Value::integer(control.number));
    if (control.channel) { // without one: every channel
        entry.add("channel", Value::integer(*control.channel));
    }
}
constexpr std::array<std::pair<SwitchTarget::Kind, std::string_view>, 5> switch_words{{
    {SwitchTarget::Kind::solo, "solo"},
    {SwitchTarget::Kind::arm, "arm"},
    {SwitchTarget::Kind::cue, "cue"},
    {SwitchTarget::Kind::stop, "stop"},
    {SwitchTarget::Kind::device, "device"},
}};
constexpr std::array<std::pair<PickUpMode, std::string_view>, 3> pick_up_words{{
    {PickUpMode::wait, "wait"},
    {PickUpMode::jump, "jump"},
    {PickUpMode::scale, "scale"},
}};
constexpr std::array<std::pair<StepCoding, std::string_view>, 3> step_coding_words{{
    {StepCoding::twos_complement, "two's complement"},
    {StepCoding::sign_and_size, "sign and size"},
    {StepCoding::around_64, "around 64"},
}};
template <typename Words, typename Of>
std::string word_of(const Words& words, Of what)
{
    const auto found = std::ranges::find(words, what, &Words::value_type::first);
    return std::string(found->second);
}

// Adds an Amount's Destination: its kind, and which one of that kind it is.
void add_destination(Value& amount, const Project& project,
                     const ModulationDestination& destination)
{
    Value& value = amount.add("destination", Value::object(true));
    value.add("kind", Value::string(std::string(destination_key(destination))));
    std::visit([&](const auto& kind) { add_fields(value, project, kind); }, destination);
}

// Adds the points of a curve, each on a line of its own (PRJ-45): their values in decibels, or
// as they are.
void add_points(Value& entry, const AutomationPoints& all, bool level)
{
    Value& points = entry.add("points", Value::array());
    for (const AutomationPoint& point : all) {
        Value& line = points.push(Value::object(true));
        line.add("tick", Value::integer(static_cast<std::uint64_t>(point.tick)));
        line.add("value", level ? decibels_value(point.value) : Value::number(point.value));
        // Only where they are not as a point starts.
        if (point.curve != 0.0) {
            line.add("curve", Value::number(point.curve));
        }
        if (point.hold) {
            line.add("hold", Value::boolean(true));
        }
    }
}

void add_curve(Value& entry, const Project& project, const AutomationLane& lane)
{
    add_destination(entry, project, lane.destination);
    add_points(entry, lane.points(), in_decibels(project, lane.destination));
}

// Adds an Amount's Source: a Modulator's id, a Macro (MAC-1), what a voice puts out
// (CV-17), or what every note of a track has (VOX-2).
void add_source(Value& amount, const ModulationSource& source)
{
    Value& value = amount.add("source", Value::object(true));
    if (const auto* const output = std::get_if<ModuleOutput>(&source)) {
        value.add("module", id_value(output->module));
        value.add("output", Value::number(static_cast<double>(output->output)));
        return;
    }
    if (const auto* const macro = std::get_if<MacroId>(&source)) {
        value.add("kind", Value::string("macro"));
        value.add("macro", id_value(*macro));
        return;
    }
    if (const auto* const note = std::get_if<NoteValueSource>(&source)) {
        for (const auto& [name, of_note] : note_value_kinds) {
            if (of_note == note->value) {
                value.add("kind", Value::string(std::string(name)));
            }
        }
        value.add("track", id_value(note->track));
        return;
    }
    if (const auto* const launches = std::get_if<LaunchSource>(&source)) {
        value.add("kind", Value::string("launches"));
        value.add("track", id_value(launches->track));
        return;
    }
    if (std::holds_alternative<TransportSource>(source)) {
        value.add("kind", Value::string("transport"));
        return;
    }
    if (const auto* const gate = std::get_if<OpenGateSource>(&source)) {
        value.add("kind", Value::string("open_gate"));
        value.add("device", id_value(gate->device));
        return;
    }
    const VoiceSource& voice = std::get<VoiceSource>(source);
    for (const auto& [name, output] : voice_source_kinds) {
        if (output == voice.output) {
            value.add("kind", Value::string(std::string(name)));
        }
    }
    add_voice(value, voice.device, voice.voice);
}

// Without the signals that are no longer there.
void add_scope_group(Value& groups, const Project& project, const ScopeGroup& group)
{
    const ScopeSettings& scope = group.settings;
    const auto number = [](std::size_t trace) {
        return Value::integer(static_cast<std::uint64_t>(trace));
    };
    Value& value = groups.push(Value::object());
    value.add("name", Value::string(group.name));
    Value& signals = value.add("signals", Value::array());
    for (std::size_t trace = 0; trace < scope.signals.size(); ++trace) {
        const std::optional<ScopeSignal>& signal = scope.signals[trace];
        if (!signal || !project.has_signal(*signal)) {
            continue;
        }
        Value& entry = signals.push(Value::object(true));
        entry.add("trace", number(trace));
        if (const auto* const source = std::get_if<ModulationSource>(&*signal)) {
            add_source(entry, *source);
        } else if (const auto* const cable = std::get_if<AmountId>(&*signal)) {
            entry.add("cable", id_value(*cable));
        } else {
            entry.add("output", Value::string(std::get<std::string>(*signal)));
        }
        if (scope.as_notes[trace]) {
            entry.add("as_notes", Value::boolean(true));
        }
    }
    if (scope.fitted) {
        value.add("fitted", Value::boolean(true));
    }
    if (scope.follows) {
        value.add("follows", number(*scope.follows));
    }
    if (const auto* const seconds = std::get_if<ScopeSeconds>(&scope.span)) {
        value.add("seconds", Value::number(seconds->seconds));
    } else {
        const Tick ticks = std::get<ScopeTicks>(scope.span).ticks;
        value.add("ticks", Value::integer(static_cast<std::uint64_t>(ticks)));
    }
    if (scope.trigger) {
        Value& trigger = value.add("trigger", Value::object(true));
        trigger.add("trace", number(scope.trigger->trace));
        trigger.add("volts", Value::number(scope.trigger->volts));
    }
}
void add_scope(Value& root, const Project& project, const ScopeGroups& scope)
{
    Value& value = root.add("scope", Value::object());
    value.add("shown", Value::integer(static_cast<std::uint64_t>(scope.shown)));
    Value& groups = value.add("groups", Value::array());
    for (const ScopeGroup& group : scope.all) {
        add_scope_group(groups, project, group);
    }
}

// The Devices of a track or of Main in chain order (TRK-1), only when it has
// some.
void add_chain(Value& value, const std::vector<Device>& devices)
{
    if (devices.empty()) {
        return;
    }
    Value& chain = value.add("chain", Value::array());
    for (const Device& device : devices) {
        fill_device(chain.push(Value::object(true)), device);
    }
}

constexpr TrackKind track_kinds[] = {TrackKind::audio, TrackKind::midi, TrackKind::group,
                                     TrackKind::return_track};

constexpr std::string_view kind_name(TrackKind kind) noexcept
{
    switch (kind) {
    case TrackKind::audio: return "audio";
    case TrackKind::midi: return "midi";
    case TrackKind::group: return "group";
    case TrackKind::return_track: return "return";
    }
    return {};
}

// The files whole, so that the Project needs no other (SCL-3).
void add_tuning(Value& to, const ChosenTuning& chosen)
{
    const TuningSettings& settings = chosen.settings();
    Value& value = to.add("tuning", Value::object());
    value.add("reference", Value::number(settings.reference_hz));
    const auto add = [&value](const char* key, const std::optional<TuningSettings::File>& file) {
        if (file) {
            Value& there = value.add(key, Value::object());
            there.add("name", Value::string(file->name));
            there.add("text", Value::string(file->text));
        }
    };
    add("scale", settings.scale);
    add("mapping", settings.mapping);
}

Value track_value(const Track& track, bool folded, const std::vector<Scene>& scenes)
{
    Value value = Value::object();
    value.add("id", id_value(track.id));
    value.add("kind", Value::string(std::string(kind_name(track.kind))));
    // The Group it is in, only when it is in one (GRP-1).
    if (track.group) {
        value.add("group", id_value(*track.group));
    }
    // Only when it is (GRP-5).
    if (folded) {
        value.add("folded", Value::boolean(true));
    }
    value.add("name", Value::string(track.name));
    value.add("colour", colour_value(track.colour));
    add_strip(value, track.mixer);
    add_chain(value, track.devices);
    // A MIDI Track's output, only when it has one (TRK-12).
    if (track.midi_output) {
        Value& output = value.add("midi_output", Value::object(true));
        if (track.midi_output->track) {
            output.add("track", id_value(*track.midi_output->track));
        } else {
            output.add("port", Value::string(track.midi_output->port));
        }
        output.add("channel", Value::integer(track.midi_output->channel));
        if (const std::optional<MpeOutput>& mpe = track.midi_output->mpe) { // MPE-9
            Value& zone = output.add("mpe", Value::object(true));
            zone.add("zone", Value::string(mpe->upper ? "upper" : "lower"));
            zone.add("channels", Value::integer(mpe->channels));
            zone.add("range", Value::integer(mpe->range));
        }
    }
    // What a MIDI Track listens to, and when (TRK-10, TRK-11), only when that
    // is not every port and channel while it is selected. No port or channel
    // written is every one.
    if (track.midi_input != MidiInputSource{}) {
        Value& input = value.add("midi_input", Value::object(true));
        if (track.midi_input.track) {
            input.add("track", id_value(*track.midi_input.track));
            if (track.midi_input.before_effects) {
                input.add("before_effects", Value::boolean(true));
            }
        }
        if (track.midi_input.port) {
            input.add("port", Value::string(*track.midi_input.port));
        }
        if (track.midi_input.channel) {
            input.add("channel", Value::integer(*track.midi_input.channel));
        }
        input.add("monitor", Value::string(monitor_name(track.midi_input.monitor)));
    }
    // Where its audio goes, only when that is not Main or its Group (TRK-20).
    switch (track.audio_output.kind) {
    case AudioOutput::Kind::main_or_group: break;
    case AudioOutput::Kind::hardware: {
        Value& output = value.add("audio_output", Value::object(true));
        output.add("to", Value::string("hardware"));
        output.add("name", Value::string(track.audio_output.hardware));
        break;
    }
    case AudioOutput::Kind::sends_only:
        value.add("audio_output", Value::object(true)).add("to", Value::string("sends_only"));
        break;
    case AudioOutput::Kind::track: {
        Value& output = value.add("audio_output", Value::object(true));
        output.add("to", Value::string("track"));
        output.add("track", id_value(track.audio_output.track));
        break;
    }
    }
    // An Audio Track's input (TRK-23), only when it is not as it starts.
    if (track.audio_input != AudioInput{}) {
        Value& input = value.add("audio_input", Value::object(true));
        if (track.audio_input.track) {
            input.add("track", id_value(*track.audio_input.track));
        }
        if (!track.audio_input.hardware.empty()) {
            input.add("hardware", Value::string(track.audio_input.hardware));
        }
        if (track.audio_input.main) {
            input.add("main", Value::boolean(true));
        }
        SettingWriter(input).word("tap", track.audio_input.tap, tap_point_words);
        input.add("monitor", Value::string(monitor_name(track.audio_input.monitor)));
        if (const auto& output = track.audio_input.output) {
            input.add("device", id_value(output->device));
            input.add("output", Value::integer(output->number));
        }
    }
    // Its delay (TRK-30), only when it has one, in the unit it was typed in.
    if (track.delay.amount != 0.0) {
        Value& delay = value.add("delay", Value::object(true));
        if (track.delay.unit == TrackDelay::Unit::ms) {
            delay.add("ms", Value::number(track.delay.amount));
        } else {
            delay.add("samples", Value::number(track.delay.amount));
        }
    }
    if (track.tuning) { // SCL-3
        add_tuning(value, *track.tuning);
    }
    if (track.bend_range) { // SCL-6
        value.add("tuned_by_bend", Value::number(*track.bend_range));
    }
    if (track.frozen) {
        value.add("frozen", Value::boolean(true));
    }
    if (track.placed_as_heard) { // REC-13
        value.add("placed_as_heard", Value::boolean(true));
    }
    // The track's Modulators (LFO-1), only when it has some.
    add_modulators(value, track.modulators);
    // The Sends that are not as they start (SEND-3, SEND-4), one to a line. A
    // track has one to every Return whether or not it is here.
    if (std::ranges::any_of(track.sends,
                            [](const Send& send) { return send != Send{.to = send.to}; })) {
        Value& sends = value.add("sends", Value::array());
        for (const Send& send : track.sends) {
            if (send != Send{.to = send.to}) {
                Value& entry = sends.push(Value::object(true));
                entry.add("to", id_value(send.to));
                entry.add("level_db", decibels_value(send.level_db));
                entry.add("pre_fader", Value::boolean(send.pre_fader));
            }
        }
    }
    // Clips name their Scene by id, so moving a Scene changes only the
    // Scenes' order, not every track. The clips of an Audio Track are audio
    // clips and those of a MIDI Track MIDI clips.
    Value& clips = value.add("clips", Value::array());
    for (std::size_t n = 0; n < track.slots.size() && n < scenes.size(); ++n) {
        if (track.slots[n].clip.audio()) {
            clips.push(clip_value(*track.slots[n].clip.audio(), scenes[n].id));
        }
        if (track.slots[n].clip.midi()) {
            clips.push(midi_clip_value(*track.slots[n].clip.midi(), scenes[n].id));
        }
    }
    // Those on the Timeline (PRJ-45), only when there are some.
    const auto add_placed = [](Value& row, const TimelineClip& placed) -> Value& {
        return row.push(placed.clip.audio() ? clip_value(*placed.clip.audio(), &placed)
                                            : midi_clip_value(*placed.clip.midi(), &placed));
    };
    if (!track.timeline.empty()) {
        Value& row = value.add("timeline", Value::array());
        for (const TimelineClip& placed : track.timeline) {
            add_placed(row, placed);
        }
    }
    // The takes (PRJ-49) row after row, the lowest first, so that a new one comes last.
    if (!track.takes.empty()) {
        Value& takes = value.add("takes", Value::array());
        for (const std::vector<TimelineClip>& row : track.takes) {
            Value& to = takes.push(Value::array());
            for (const TimelineClip& take : row) {
                add_placed(to, take).add("broken_off", Value::boolean(take.broken_off));
            }
        }
    }
    // Those without their stop mark (GRID-40), by Scene.
    Value* unmarked = nullptr;
    for (std::size_t n = 0; n < track.slots.size() && n < scenes.size(); ++n) {
        if (!track.slots[n].stop_mark) {
            if (unmarked == nullptr) {
                unmarked = &value.add("no_stop_marks", Value::array(true));
            }
            unmarked->push(id_value(scenes[n].id));
        }
    }
    return value;
}

// ---- Reading --------------------------------------------------------------

[[noreturn]] void invalid(const Value& at, const std::string& message)
{
    throw ProjectFileError("line " + std::to_string(at.line()) + ": " + message);
}

const Value& member(const Value& object, std::string_view key)
{
    if (object.kind() != Value::Kind::object) {
        invalid(object, "expected an object holding \"" + std::string(key) + "\"");
    }
    const Value* value = object.find(key);
    if (value == nullptr) {
        invalid(object, "\"" + std::string(key) + "\" is missing");
    }
    return *value;
}

std::string quoted(std::string_view key)
{
    return "\"" + std::string(key) + "\"";
}

std::uint64_t as_whole_number(const Value& value, std::string_view key)
{
    std::uint64_t number = 0;
    if (value.kind() != Value::Kind::number || !json::to_unsigned(value.text(), number)) {
        invalid(value, quoted(key) + " must be a whole number");
    }
    return number;
}

std::uint64_t whole_number(const Value& object, std::string_view key)
{
    return as_whole_number(member(object, key), key);
}

std::optional<std::uint64_t> optional_whole_number(const Value& object, std::string_view key)
{
    if (member(object, key).is_null()) {
        return std::nullopt;
    }
    return whole_number(object, key);
}

Tick tick(const Value& object, std::string_view key)
{
    const std::uint64_t ticks = whole_number(object, key);
    if (ticks > static_cast<std::uint64_t>(std::numeric_limits<Tick>::max())) {
        invalid(member(object, key), quoted(key) + " is too large");
    }
    return static_cast<Tick>(ticks);
}

std::optional<Tick> optional_tick(const Value& object, std::string_view key)
{
    if (member(object, key).is_null()) {
        return std::nullopt;
    }
    return tick(object, key);
}

double number(const Value& object, std::string_view key)
{
    const Value& value = member(object, key);
    double number = 0.0;
    if (value.kind() != Value::Kind::number || !json::to_double(value.text(), number)) {
        invalid(value, quoted(key) + " must be a number");
    }
    return number;
}

bool boolean(const Value& object, std::string_view key)
{
    const Value& value = member(object, key);
    if (value.kind() != Value::Kind::boolean) {
        invalid(value, quoted(key) + " must be true or false");
    }
    return value.as_boolean();
}

const std::string& text(const Value& object, std::string_view key)
{
    const Value& value = member(object, key);
    if (value.kind() != Value::Kind::string) {
        invalid(value, quoted(key) + " must be text in quotes");
    }
    return value.text();
}

// The "monitor" of a track's input (TRK-11, TRK-34).
InputMonitor read_monitor(const Value& input)
{
    const auto found = std::ranges::find(monitor_kinds, text(input, "monitor"), monitor_name);
    if (found == std::end(monitor_kinds)) {
        invalid(member(input, "monitor"), "\"monitor\" must be \"auto\", \"on\" or \"off\"");
    }
    return *found;
}

const std::vector<Value>& array(const Value& object, std::string_view key)
{
    const Value& value = member(object, key);
    if (value.kind() != Value::Kind::array) {
        invalid(value, quoted(key) + " must be a list in [ ]");
    }
    return value.items();
}

std::optional<Scale> scale_in(const Value& object)
{
    if (object.find("scale") == nullptr) {
        return std::nullopt;
    }
    const Value& there = member(object, "scale");
    const std::uint64_t root = whole_number(there, "root");
    unsigned steps = 0;
    for (const Value& each : array(there, "steps")) {
        const std::uint64_t above = as_whole_number(each, "steps");
        if (above >= Scale::pitches) {
            invalid(each, "the \"steps\" of a scale are from 0 to 11");
        }
        steps |= 1U << above;
    }
    if (root >= Scale::pitches || steps == 0) {
        invalid(there, "a scale has a \"root\" from 0 to 11, and at least one of its \"steps\"");
    }
    return Scale{.root = static_cast<std::uint8_t>(root),
                 .steps = static_cast<std::uint16_t>(steps)};
}

// Decibels from -infinity up to `most`.
double decibels(const Value& object, std::string_view key, double most)
{
    const Value& value = member(object, key);
    if (value.kind() == Value::Kind::string && value.text() == minus_infinity_text) {
        return -std::numeric_limits<double>::infinity();
    }
    if (value.kind() != Value::Kind::number) {
        invalid(value, quoted(key) + " must be a number of decibels or \"-inf\"");
    }
    const double db = number(object, key);
    if (db > most) {
        invalid(value, quoted(key) + " must be at most " + std::to_string(static_cast<int>(most)) +
                           " dB");
    }
    return db;
}

std::optional<Colour> colour(const Value& object, std::string_view key)
{
    const Value& value = member(object, key);
    if (value.is_null()) {
        return std::nullopt;
    }
    const auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') {
            return c - '0';
        }
        if (c >= 'a' && c <= 'f') {
            return c - 'a' + 10;
        }
        return -1;
    };
    if (value.kind() == Value::Kind::string && value.text().size() == 7 && value.text()[0] == '#') {
        std::array<int, 6> digits{};
        bool good = true;
        for (std::size_t n = 0; n < digits.size(); ++n) {
            digits[n] = hex(value.text()[n + 1]);
            good = good && digits[n] >= 0;
        }
        if (good) {
            return Colour{.red = static_cast<std::uint8_t>(digits[0] * 16 + digits[1]),
                          .green = static_cast<std::uint8_t>(digits[2] * 16 + digits[3]),
                          .blue = static_cast<std::uint8_t>(digits[4] * 16 + digits[5])};
        }
    }
    invalid(value, quoted(key) + " must be a colour such as \"#ff8000\", or null");
}

std::optional<TimeSignature> time_signature(const Value& object, std::string_view key)
{
    const Value& value = member(object, key);
    if (value.is_null()) {
        return std::nullopt;
    }
    const std::uint64_t numerator = whole_number(value, "numerator");
    const std::uint64_t denominator = whole_number(value, "denominator");
    const TimeSignature signature{
        .numerator = static_cast<std::int32_t>(std::min<std::uint64_t>(numerator, 1'000)),
        .denominator = static_cast<std::int32_t>(std::min<std::uint64_t>(denominator, 1'000))};
    if (!signature.valid()) {
        invalid(value, "a time signature is 1 to 99 over 1, 2, 4, 8 or 16");
    }
    return signature;
}

NextAction next_action(const Value& clip, const NextAction& as_new = {})
{
    NextAction action = as_new;
    if (clip.find("next_action") == nullptr) {
        return action;
    }
    const Value& value = member(clip, "next_action");
    const auto choice = [&value](std::string_view key) {
        const Value& from = member(value, key);
        const std::string& name = text(from, "what");
        const auto found = std::ranges::find(next_choice_names, name);
        if (found == next_choice_names.end()) {
            invalid(member(from, "what"), "\"" + name + "\" is not a choice of a Next Action");
        }
        NextAction::Choice made{
            .what = static_cast<NextChoice>(found - next_choice_names.begin())};
        if (made.what == NextChoice::jump) {
            // It may be gone: that Next Action then does nothing.
            made.scene = SceneId{whole_number(from, "scene")};
        }
        return made;
    };
    const auto count = [&value](std::string_view key, std::uint64_t most) {
        // One above the most is refused below, whatever the number was.
        return static_cast<int>(std::min(whole_number(value, key), most + 1));
    };
    action.on = boolean(value, "on");
    action.a = choice("a");
    action.b = choice("b");
    action.chance = count("chance", 100);
    action.fixed = boolean(value, "fixed");
    action.times = count("times", NextAction::max_times);
    action.length = optional_tick(value, "length");
    if (!valid(action)) {
        invalid(value, "a Next Action's \"chance\" must be from 0 to 100, its \"times\" from 1 "
                       "to 999 and its \"length\" above 0");
    }
    return action;
}

LaunchMode launch_mode(const Value& clip)
{
    if (clip.find("launch_mode") == nullptr) {
        return LaunchMode::trigger;
    }
    const std::string& name = text(clip, "launch_mode");
    const auto found = std::ranges::find(launch_mode_names, name);
    if (found == launch_mode_names.end()) {
        invalid(member(clip, "launch_mode"), "\"" + name + "\" is not a launch mode");
    }
    return static_cast<LaunchMode>(found - launch_mode_names.begin());
}

std::optional<LaunchQuantization> quantization(const Value& object, std::string_view key)
{
    const Value& value = member(object, key);
    if (value.is_null()) {
        return std::nullopt;
    }
    const std::string& grid = text(value, "grid");
    for (std::size_t n = 0; n < grid_names.size(); ++n) {
        if (grid == grid_names[n]) {
            return LaunchQuantization{.grid = static_cast<QuantizationGrid>(n),
                                      .triplet = boolean(value, "triplet")};
        }
    }
    invalid(member(value, "grid"), "\"" + grid + "\" is not a launch quantization");
}

fs::path path(const Value& object, std::string_view key)
{
    const std::string& name = text(object, key);
    if (name.empty()) {
        invalid(member(object, key), quoted(key) + " must name a file");
    }
    return path_from_utf8(name);
}

// Reads what something describes of its settings (settings.hpp) over one that
// already has its defaults, which a setting left out keeps. A setting
// outside its limits is refused before it is narrowed to the setting's type.
class SettingReader {
    // First, as what it returns has to be known where it is used.
    [[nodiscard]] auto limits() const
    {
        return detail::SettingLimits([&object = object_](std::string_view key,
                                                        const std::string& message) {
            invalid(member(object, key), message);
        });
    }

public:
    explicit SettingReader(const Value& object) : object_(object) {}

    void output(std::string_view key, std::optional<std::string>& name) const
    {
        if (!has(key)) {
            return;
        }
        name.reset();
        if (!member(object_, key).is_null()) {
            name = engine::text(object_, key);
        }
        limits().output(key, name);
    }
    void table(std::string_view key, std::optional<std::string>& name) const
    {
        name.reset();
        if (has(key)) {
            name = engine::text(object_, key);
            limits().table(key, name);
        }
    }
    template <typename... Limits>
    void number(std::string_view key, double& value, Limits... least_most) const
    {
        if (has(key)) {
            value = engine::number(object_, key);
            limits().number(key, value, least_most...);
        }
    }
    void level(std::string_view key, double& value, double most) const
    {
        if (has(key)) {
            value = engine::decibels(object_, key, most);
        }
    }
    template <typename Whole>
    void whole(std::string_view key, Whole& value, int least, int most) const
    {
        if (has(key)) {
            const double read = engine::number(object_, key);
            limits().whole(key, read, least, most);
            value = static_cast<Whole>(read);
        }
    }
    // Off is any number below `least`.
    template <typename Whole>
    void whole_or_off(std::string_view key, Whole& value, int /*least*/, int most) const
    {
        whole(key, value, 0, most);
    }
    template <typename Whole, typename Allowed>
    void choice(std::string_view key, Whole& value, const Allowed& allowed) const
    {
        if (has(key)) {
            const double read = engine::number(object_, key);
            limits().choice(key, read, allowed);
            value = static_cast<Whole>(read);
        }
    }
    template <typename Word, std::size_t Count>
    void word(std::string_view key, Word& value,
              const std::array<SettingWord<Word>, Count>& words) const
    {
        if (!has(key)) {
            return;
        }
        if (const auto read = value_for(engine::text(object_, key), words)) {
            value = *read;
            return;
        }
        invalid(member(object_, key), quoted(key) + " must be " + limits().choices(words));
    }
    // It may not be empty, so it may not be left out either.
    void name(std::string_view key, std::string& value) const
    {
        value = engine::text(object_, key);
        limits().name(key, value);
    }
    void text(std::string_view key, std::string& value) const
    {
        if (has(key)) {
            value = engine::text(object_, key);
        }
    }
    void own_name(std::string_view key, std::string& value) const { text(key, value); }
    void parameters(std::string_view key, std::vector<std::uint32_t>& ids, std::size_t most) const
    {
        if (!has(key)) {
            return;
        }
        const std::vector<Value>& list = array(object_, key);
        limits().count(key, list.size(), most);
        ids.clear();
        for (const Value& each : list) {
            double read = 0.0;
            if (each.kind() != Value::Kind::number || !json::to_double(each.text(), read)
                || !(read >= 0.0 && read <= std::numeric_limits<std::uint32_t>::max())
                || read != std::floor(read)) {
                invalid(each, quoted(key) + " lists the numbers of parameters");
            }
            ids.push_back(static_cast<std::uint32_t>(read));
        }
        limits().parameters(key, ids, most);
    }
    void flag(std::string_view key, bool& value, bool) const
    {
        if (has(key)) {
            value = boolean(object_, key);
        }
    }
    // The document has to say which effect it is.
    void effect(std::string_view key, EffectKind& effect, std::vector<double>& values) const
    {
        const std::string& name = engine::text(object_, key);
        const auto types = effect_types();
        const auto type = std::ranges::find(types, name, &EffectType::key);
        if (type == types.end()) {
            invalid(member(object_, key), "there is no effect \"" + name + "\"");
        }
        effect = type->kind;
        values = type->initial();
        for (std::size_t n = 0; n < values.size(); ++n) {
            if (has(type->settings[n].key)) {
                values[n] = effect_value(type->settings[n]);
            }
        }
    }
    // Whether there is such a track is for when they have all been read.
    void track(std::string_view key, std::optional<TrackId>& track) const
    {
        if (has(key)) {
            track = TrackId{whole_number(object_, key)};
        }
    }
    void sidechain(std::string_view key, Sidechain& sidechain) const
    {
        if (!has(key)) {
            return;
        }
        const Value& entry = member(object_, key);
        if (entry.find("source") != nullptr) {
            sidechain.source = TrackId{whole_number(entry, "source")};
        }
        SettingReader(entry).word("tap", sidechain.tap, tap_point_words);
        if (entry.find("gain_db") != nullptr) {
            sidechain.gain_db = decibels(entry, "gain_db", Sidechain::max_gain_db);
        }
    }
    template <std::size_t Size>
    void numbers(std::string_view key, std::array<double, Size>& values, int& count, double least,
                 double most) const
    {
        if (!has(key)) {
            return;
        }
        const std::vector<Value>& list = array(object_, key);
        limits().count(key, list.size(), Size);
        for (std::size_t n = 0; n < list.size(); ++n) {
            double read = 0.0;
            if (list[n].kind() != Value::Kind::number || !json::to_double(list[n].text(), read)) {
                invalid(list[n], quoted(key) + " lists numbers");
            }
            if (!(read >= least && read <= most)) {
                limits().numbers(key, std::array<double, 1>{read}, 1, least, most);
            }
            values[n] = read;
        }
        count = static_cast<int>(list.size());
    }
    template <typename Item>
    void each(std::string_view key, std::vector<Item>& items, std::size_t most) const
    {
        if (!has(key)) {
            return;
        }
        const std::vector<Value>& list = array(object_, key);
        limits().count(key, list.size(), most);
        items.assign(list.size(), Item{});
        for (std::size_t n = 0; n < list.size(); ++n) {
            if (list[n].kind() != Value::Kind::object) {
                invalid(list[n], quoted(key) + " lists objects in { }");
            }
            const SettingReader reader(list[n]);
            Item::describe(items[n], reader);
        }
    }
    void id(std::string_view key, int& number) const
    {
        whole(key, number, 0, std::numeric_limits<int>::max());
    }
    template <typename Item>
    void any(std::string_view key, std::vector<Item>& items, std::size_t most) const
    {
        each(key, items, most);
    }

private:
    [[nodiscard]] bool has(std::string_view key) const { return object_.find(key) != nullptr; }

    [[nodiscard]] double effect_value(const EffectSetting& setting) const
    {
        const std::string_view key = setting.key;
        switch (setting.type) {
        case EffectSetting::Type::decibels:
            return decibels(object_, key, setting.max);
        case EffectSetting::Type::flag:
            return boolean(object_, key) ? 1.0 : 0.0;
        case EffectSetting::Type::list: {
            const std::string& read = engine::text(object_, key);
            const auto found =
                std::ranges::find(setting.choices, read, &EffectSettingChoice::word);
            if (found == setting.choices.end()) {
                invalid(member(object_, key),
                        quoted(key) + " has no choice \"" + read + "\"");
            }
            return static_cast<double>(found - setting.choices.begin());
        }
        case EffectSetting::Type::number:
            break;
        }
        const double value = engine::number(object_, key);
        limits().value(setting, value);
        return value;
    }

    const Value& object_;
};

// A Device of the kind the document names, with its defaults.
template <std::size_t Index = 0>
Device blank_device(const Value& value, const std::string& kind)
{
    if constexpr (Index == std::variant_size_v<Device>) {
        invalid(member(value, "kind"), "there is no kind of device \"" + kind + "\"");
    } else {
        using Kind = std::variant_alternative_t<Index, Device>;
        if (kind == "effect_stack") { // from before there were Instrument Stacks
            return StackDevice{};
        }
        return kind == Kind::kind ? Device{Kind{}} : blank_device<Index + 1>(value, kind);
    }
}

// Every id in the document, which must differ and be below next_id.
class Ids {
public:
    explicit Ids(std::uint64_t next) : next_(next) {}

    std::uint64_t take(const Value& object)
    {
        const std::uint64_t id = whole_number(object, "id");
        if (id == 0 || id >= next_) {
            invalid(member(object, "id"), "an id must be from 1 to below \"next_id\"");
        }
        if (!seen_.insert(id).second) {
            invalid(member(object, "id"), "the id " + std::to_string(id) + " is used twice");
        }
        return id;
    }

private:
    std::uint64_t next_;
    std::set<std::uint64_t> seen_;
};

std::string read_whole(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw fs::filesystem_error("could not read the file", file,
                                   std::make_error_code(std::errc::io_error));
    }
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Writes `text` to `file` durably (PRJ-10); does nothing if `file` already
// holds exactly `text`.
void write_if_changed(const fs::path& file, const std::string& text,
                      const DurableObserver& observer)
{
    std::error_code ignored;
    if (fs::is_regular_file(file, ignored) && fs::file_size(file, ignored) == text.size()) {
        try {
            if (read_whole(file) == text) {
                return;
            }
        } catch (const fs::filesystem_error&) {
            // Unreadable: written again below.
        }
    }
    write_file_durably(file, text, observer);
}

// Puts each plugin's state file into `folder`'s `state` folder (PRJ-13): what
// `states` gives, or else what a file already found in its folders holds.
void write_plugin_states(const Project& project, const fs::path& folder,
                         const PluginStateSource& states, const DurableObserver& observer)
{
    const fs::path state_folder = folder / "state";
    std::vector<fs::path> search = states.folders;
    if (search.empty()) {
        search.push_back(project.folder() / "state");
    }
    for (const PluginStateFile& wanted : plugin_state_files(project)) {
        const fs::path file = state_folder / wanted.name;
        if (const auto& give = wanted.present ? states.current : states.other) {
            if (const std::optional<std::string> state = give(wanted.device)) {
                write_if_changed(file, *state, observer);
                continue;
            }
        }
        // No state of its own to give: its file is never written or deleted,
        // only carried here if it is somewhere else.
        std::error_code ec;
        for (const fs::path& from_folder : search) {
            const fs::path from = from_folder / file.filename();
            if (!fs::is_regular_file(from, ec)) {
                continue;
            }
            if (!fs::exists(file, ec) || !fs::equivalent(from, file, ec)) {
                copy_file_durably(from, file, observer);
            }
            break;
        }
    }
}

// Writes the document for `project` into `folder` (PRJ-1), after the state of
// its plugins.
void save_into(const Project& project, const fs::path& folder, const DurableObserver& observer,
               const PluginStateSource& states)
{
    const std::string document = project_document(project);
    for (const char* sub : {"media", "state", "autosave"}) {
        make_folders_durably(folder / sub, observer);
    }
    write_plugin_states(project, folder, states, observer);
    write_if_changed(folder / project_document_name, document, observer);
}

// ---- Migration (PRJ-2) --------------------------------------------------------
//
// One function for each step from a version to the next, run in order on the
// parsed document before it is read, so the reader only knows the newest
// layout. A step that meets a shape it does not expect leaves it, for the
// reader to refuse with its line.

// Step n takes a document of version n + 1 to n + 2: the entry at index 0 is
// from version 1. There are none yet: version 1 is the only layout so far. A
// rise in project_schema_version needs its step here, or this does not build.
constexpr std::array<detail::Migration, project_schema_version - 1> migrations{};

// The stand-in for an older layout, while a test has one (SchemaForTests).
const detail::SchemaForTests* schema_for_tests = nullptr;

int current_schema_version() noexcept
{
    return schema_for_tests != nullptr ? schema_for_tests->current() : project_schema_version;
}

void migrate(Value& root, int from)
{
    for (int version = from; version < current_schema_version(); ++version) {
        const auto step = static_cast<std::size_t>(version - 1);
        if (schema_for_tests != nullptr) {
            schema_for_tests->steps().at(step)(root);
        } else {
            migrations.at(step)(root);
        }
    }
}

} // namespace

namespace detail {

// Reads and writes the Project's private state for the document.
struct ProjectFileAccess {
    static std::uint64_t next_id(const Project& project) noexcept { return project.contents_.next_id; }

    // New ids come after this one, which leaves the document as it is.
    static void skip_id(Project& project, std::uint64_t id) noexcept
    {
        project.unmade_id_ = std::max(project.unmade_id_, id + 1);
    }

    static void move_to(Project& project, fs::path folder)
    {
        project.folder_ = std::move(folder);
        project.read_from_own_files();
    }

    static Project read(Value& root, fs::path folder, MediaServices services,
                        std::optional<int>& migrated_from)
    {
        if (root.kind() != Value::Kind::object) {
            invalid(root, "the document must be an object in { }");
        }
        const Value* format = root.find("format");
        if (format == nullptr || format->kind() != Value::Kind::string ||
            format->text() != format_name) {
            invalid(root, "this is not an Evenflow Project document");
        }
        const std::uint64_t version = whole_number(root, "schema_version");
        if (version > static_cast<std::uint64_t>(current_schema_version())) {
            throw NewerProjectError(static_cast<int>(
                std::min<std::uint64_t>(version, std::numeric_limits<int>::max())));
        }
        // Documents of older versions are migrated here, in memory, one
        // version at a time (PRJ-2); version 1 is the first.
        if (version < 1) {
            invalid(member(root, "schema_version"), "unknown schema version " + std::to_string(version));
        }
        if (version < static_cast<std::uint64_t>(current_schema_version())) {
            migrated_from = static_cast<int>(version);
            migrate(root, static_cast<int>(version));
        }
        if (whole_number(root, "ticks_per_quarter_note") !=
            static_cast<std::uint64_t>(ticks_per_quarter_note)) {
            invalid(member(root, "ticks_per_quarter_note"),
                    "\"ticks_per_quarter_note\" must be " + std::to_string(ticks_per_quarter_note));
        }

        Project project(std::move(folder), 0, std::move(services));
        project.contents_.next_id = whole_number(root, "next_id");
        Ids ids(project.contents_.next_id);

        const double bpm = number(root, "tempo");
        if (!(bpm >= Tempo::min_hundredths_of_bpm / 100.0 &&
              bpm <= Tempo::max_hundredths_of_bpm / 100.0)) {
            invalid(member(root, "tempo"), "the tempo must be from 20 to 999 BPM");
        }
        std::vector<TempoChange> tempos{{.tick = 0,
                                         .tempo = Tempo::from_bpm(bpm),
                                         .ramps = root.find("tempo_ramps") != nullptr
                                                  && boolean(root, "tempo_ramps")}};
        if (root.find("tempo_changes") != nullptr) {
            for (const Value& change : array(root, "tempo_changes")) {
                const double to = number(change, "tempo");
                if (!(to >= Tempo::min_hundredths_of_bpm / 100.0
                      && to <= Tempo::max_hundredths_of_bpm / 100.0)) {
                    invalid(member(change, "tempo"), "the tempo must be from 20 to 999 BPM");
                }
                tempos.push_back({.tick = tick(change, "tick"),
                                  .tempo = Tempo::from_bpm(to),
                                  .ramps = boolean(change, "ramps")});
            }
            if (const auto refused = changes_refusal(tempos)) {
                invalid(member(root, "tempo_changes"), *refused);
            }
        }
        if (member(root, "time_signature").is_null()) {
            invalid(member(root, "time_signature"), "\"time_signature\" must be given");
        }
        std::vector<SignatureChange> signatures{
            {.tick = 0, .signature = *time_signature(root, "time_signature")}};
        if (root.find("time_signature_changes") != nullptr) {
            for (const Value& change : array(root, "time_signature_changes")) {
                const auto to = time_signature(change, "time_signature");
                if (!to) {
                    invalid(change, "\"time_signature\" must be given");
                }
                signatures.push_back({.tick = tick(change, "tick"), .signature = *to});
            }
            if (const auto refused = changes_refusal(signatures)) {
                invalid(member(root, "time_signature_changes"), *refused);
            }
        }
        project.contents_.tempo_map = TempoMap(std::move(tempos), std::move(signatures));
        if (member(root, "launch_quantization").is_null()) {
            invalid(member(root, "launch_quantization"), "\"launch_quantization\" must be given");
        }
        project.contents_.launch_quantization = *quantization(root, "launch_quantization");
        if (root.find("cv_limit") != nullptr) {
            const double limit = number(root, "cv_limit");
            if (!(limit >= cv_lowest_limit && limit <= cv_highest_limit)) {
                invalid(member(root, "cv_limit"), "the limit of CV is from 5 to 100 V");
            }
            project.contents_.cv_limit = limit;
        }
        project.contents_.scale = scale_in(root);
        project.contents_.next_actions =
            root.find("next_actions") == nullptr || boolean(root, "next_actions");
        if (root.find("loop_range") != nullptr) {
            const Value& range = member(root, "loop_range");
            const auto start = whole_number(range, "start");
            const auto end = whole_number(range, "end");
            constexpr auto most = static_cast<std::uint64_t>(std::numeric_limits<Tick>::max());
            project.contents_.loop_range = {.start = static_cast<Tick>(std::min(start, most)),
                                   .end = static_cast<Tick>(std::min(end, most))};
            if (!project.contents_.loop_range.valid()) {
                invalid(range, "the loop range must be at least a 1/16 note long");
            }
            project.loops_ = boolean(range, "on");
        }
        if (root.find("recording") != nullptr) {
            const Value& settings = member(root, "recording");
            RecordSettings& record = project.record_settings_;
            const std::uint64_t bars = whole_number(settings, "count_in");
            if (std::ranges::none_of(RecordSettings::count_ins, [bars](int each) {
                    return static_cast<std::uint64_t>(each) == bars;
                })) {
                invalid(member(settings, "count_in"), "\"count_in\" must be 0, 1, 2 or 4 bars");
            }
            record.count_in = static_cast<int>(bars);
            record.punches = boolean(settings, "punch");
            record.adds_notes = boolean(settings, "add_notes");
            const std::uint64_t length = whole_number(settings, "slot_length");
            if (std::ranges::none_of(RecordSettings::slot_lengths, [length](int each) {
                    return static_cast<std::uint64_t>(each) == length;
                })) {
                invalid(member(settings, "slot_length"),
                        "\"slot_length\" must be 0, 1, 2, 4, 8 or 16 bars");
            }
            record.slot_bars = static_cast<int>(length);
        }
        const Value& main = member(root, "main");
        project.contents_.main.mixer.volume_db = decibels(main, "volume_db", MixerStrip::max_volume_db);
        if (const Value* const value = main.find("crossfader")) {
            const double position = number(*value, "position");
            const auto curve = std::ranges::find(crossfade_curve_words, text(*value, "curve"),
                                                 &CrossfadeCurveWord::word);
            if (!(position >= Crossfader::at_a && position <= Crossfader::at_b)
                || curve == crossfade_curve_words.end()) {
                invalid(*value, "a crossfader has a position from -1 to 1 and a known curve");
            }
            project.contents_.crossfader = {.position = position, .curve = curve->value};
        }
        read_devices(main, project.contents_.main, ids);
        read_modulators(main, project.contents_.main.modulators, ids);

        if (root.find("tuning") != nullptr) {
            project.contents_.tuning = tuning(member(root, "tuning"));
        }
        if (root.find("groove_amount") != nullptr) {
            const double amount = number(root, "groove_amount");
            if (!(amount >= groove_least_amount && amount <= groove_most_amount)) {
                invalid(member(root, "groove_amount"), "the amount of groove is from 0 to 1.3");
            }
            project.contents_.groove_amount = amount;
        }
        if (root.find("grooves") != nullptr) {
            for (const Value& value : array(root, "grooves")) {
                Groove groove{.id = GrooveId{ids.take(value)},
                              .name = text(value, "name"),
                              .step = tick(value, "step")};
                for (const Value& each : array(value, "steps")) {
                    groove.steps.push_back(
                        {.move = static_cast<Tick>(number(each, "move")),
                         .velocity = static_cast<int>(number(each, "velocity"))});
                }
                if (!groove.valid()) {
                    invalid(value, "a groove has steps that move at most half of one");
                }
                project.contents_.grooves.push_back(std::move(groove));
            }
        }
        if (root.find("places") != nullptr) {
            for (const Value& value : array(root, "places")) {
                const Place place{.id = PlaceId{ids.take(value)},
                                  .at = tick(value, "tick"),
                                  .name = text(value, "name"),
                                  .colour = colour(value, "colour"),
                                  .stops = boolean(value, "stops")};
                if (!project.contents_.places.empty() && place.at <= project.contents_.places.back().at) {
                    invalid(value, "the places are in the order of the Timeline, one on a tick");
                }
                project.contents_.places.push_back(place);
            }
        }
        for (const Value& scene : array(root, "scenes")) {
            Scene& read = project.contents_.scenes.emplace_back(Scene{.id = SceneId{ids.take(scene)},
                                                             .name = text(scene, "name"),
                                                             .colour = colour(scene, "colour")});
            if (scene.find("tempo") != nullptr) {
                const double scene_bpm = number(scene, "tempo");
                if (!(scene_bpm >= Tempo::min_hundredths_of_bpm / 100.0
                      && scene_bpm <= Tempo::max_hundredths_of_bpm / 100.0)) {
                    invalid(member(scene, "tempo"), "the tempo must be from 20 to 999 BPM");
                }
                read.tempo = Tempo::from_bpm(scene_bpm);
            }
            if (scene.find("time_signature") != nullptr) {
                read.time_signature = time_signature(scene, "time_signature");
            }
            read.next_action = next_action(scene, Scene::default_next_action);
        }
        for (const Value& track : array(root, "tracks")) {
            project.tracks_.push_back(read_track(track, project.contents_.scenes, ids));
            require_grooves(track, project, project.tracks_.back());
            check_group(track, project.tracks_);
            if (track.find("folded") != nullptr && boolean(track, "folded")) {
                if (project.tracks_.back().kind != TrackKind::group) {
                    invalid(member(track, "folded"), "only a Group is folded");
                }
                project.folded_.push_back(project.tracks_.back().id);
            }
        }
        read_sends(array(root, "tracks"), project);
        read_routes(root, project);
        read_modulators(root, project.contents_.modulators, ids, true);
        project.give_tags(); // to those from before there were any
        if (root.find("modulation") != nullptr) {
            for (const Value& amount : array(root, "modulation")) {
                project.contents_.amounts.push_back(read_amount(amount, project, ids));
            }
            // Now that they are all known, as one may move another that comes later.
            for (std::size_t n = 0; n < project.contents_.amounts.size(); ++n) {
                if (!project.has(project.contents_.amounts[n].destination)) {
                    const Value& entry = array(root, "modulation")[n];
                    invalid(member(entry, "destination"), "there is no such Destination");
                }
            }
        }
        if (root.find("controller_mappings") != nullptr) {
            for (const Value& mapping : array(root, "controller_mappings")) {
                project.contents_.controller_mappings.push_back(
                    read_controller_mapping(mapping, project, ids));
            }
        }
        if (root.find("pad_mappings") != nullptr) {
            for (const Value& mapping : array(root, "pad_mappings")) {
                project.contents_.pad_mappings.push_back(read_pad_mapping(mapping, project, ids));
            }
        }
        if (root.find("switch_mappings") != nullptr) {
            for (const Value& mapping : array(root, "switch_mappings")) {
                project.contents_.switch_mappings.push_back(
                    read_switch_mapping(mapping, project, ids));
            }
        }
        if (root.find("notes_cables") != nullptr) {
            for (const Value& cable : array(root, "notes_cables")) {
                const NotesCable read{.id = NotesCableId{ids.take(cable)},
                                      .from = read_notes_source(member(cable, "from")),
                                      .to = read_notes_input(member(cable, "to"))};
                try {
                    project.check_notes_cable(read.from, read.to);
                } catch (const std::logic_error&) {
                    invalid(cable, "a notes cable goes once from what sends notes to what takes "
                                   "them, and not round");
                }
                project.contents_.notes_cables.push_back(read);
            }
        }
        if (root.find("automation") != nullptr) {
            for (const Value& lane : array(root, "automation")) {
                read_lane(lane, project);
            }
        }
        if (root.find("clip_modulation") != nullptr) {
            for (const Value& entry : array(root, "clip_modulation")) {
                read_clip_curve(entry, project);
            }
        }
        if (root.find("controllers") != nullptr) {
            for (const Value& entry : array(root, "controllers")) {
                read_controller(entry, project);
            }
        }
        if (root.find("clip_automation") != nullptr) {
            for (const Value& entry : array(root, "clip_automation")) {
                read_clip_automation(entry, project);
            }
        }
        if (root.find("perform_controls") != nullptr) {
            for (const Value& entry : array(root, "perform_controls")) {
                read_shown(entry, project);
            }
        }
        if (root.find("scope") != nullptr) {
            read_scope(member(root, "scope"), project);
        }

        // The audio, once every clip is in its Slot, so clips of one file
        // share it.
        for_each_audio_clip(project.tracks_, [&](AudioClip& clip) { load(project, clip); });
        project.load_frozen();
        return project;
    }

private:
    // Whether the last of `tracks`, read from `value`, stands where its Group, if
    // it is in one, has what it holds (Track::group).
    static void check_group(const Value& value, const std::vector<Track>& tracks)
    {
        const std::optional<TrackId> held = tracks.back().group;
        if (!held) {
            return;
        }
        // It follows the Group, or something that is in it.
        const Track* before = tracks.size() > 1 ? &tracks[tracks.size() - 2] : nullptr;
        while (before != nullptr && before->id != *held) {
            const auto outer = before->group
                                   ? std::ranges::find(tracks, *before->group, &Track::id)
                                   : tracks.end();
            before = outer == tracks.end() ? nullptr : &*outer;
        }
        if (before == nullptr || before->kind != TrackKind::group) {
            invalid(member(value, "group"),
                    "a track stands in its Group, after it or another track there");
        }
    }

    // The Sends of the tracks, read from `values`, once the Returns are all known.
    static void read_sends(const std::vector<Value>& values, Project& project)
    {
        const std::size_t first = project.first_return();
        for (std::size_t n = first; n < values.size(); ++n) {
            if (project.tracks_[n].kind != TrackKind::return_track) {
                invalid(member(values[n], "kind"), "the Returns come after the tracks");
            }
        }
        project.arrange_sends();
        for (std::size_t n = 0; n < values.size(); ++n) {
            if (values[n].find("sends") == nullptr) {
                continue;
            }
            for (const Value& entry : array(values[n], "sends")) {
                auto& sends = project.tracks_[n].sends;
                const TrackId to{whole_number(entry, "to")};
                const auto send = std::ranges::find(sends, to, &Send::to);
                if (send == sends.end()) {
                    invalid(member(entry, "to"), "a Send goes to a Return");
                }
                send->level_db = decibels(entry, "level_db", Send::max_level_db);
                send->pre_fader = boolean(entry, "pre_fader");
            }
        }
    }

    // Checks the outputs to tracks, the inputs and the sidechains read from `root`, once the
    // tracks are all known (TRK-20, TRK-23, SIDE-2): neither of the first two may close a
    // loop (TRK-27).
    static void read_routes(const Value& root, const Project& project)
    {
        const std::vector<Value>& values = array(root, "tracks");
        const auto known = [&](const Value& at, TrackId id) -> const Track& {
            const auto found = std::ranges::find(project.tracks_, id, &Track::id);
            if (found == project.tracks_.end()) {
                invalid(at, "there is no track " + std::to_string(static_cast<std::uint64_t>(id)));
            }
            return *found;
        };
        const auto check_other_midi = [&](const Value& route, const Track& track, TrackId other) {
            const Value& at = member(route, "track");
            if (other == track.id || !accepts_midi_clips(known(at, other).kind)) {
                invalid(at, "notes go from a MIDI Track to another one");
            }
        };
        for (std::size_t n = 0; n < values.size(); ++n) {
            const Track& track = project.tracks_[n];
            if (track.midi_output && track.midi_output->track) {
                check_other_midi(member(values[n], "midi_output"), track,
                                 *track.midi_output->track);
            }
            if (track.midi_input.track) {
                check_other_midi(member(values[n], "midi_input"), track, *track.midi_input.track);
            }
            if (track.audio_output.kind == AudioOutput::Kind::track) {
                const Value& at = member(member(values[n], "audio_output"), "track");
                if (track.audio_output.track == track.id
                    || known(at, track.audio_output.track).kind != TrackKind::audio) {
                    invalid(at, "an output to a track goes to an Audio Track");
                }
            }
            if (values[n].find("audio_input") != nullptr) {
                const Value& input = member(values[n], "audio_input");
                if (track.kind != TrackKind::audio) {
                    invalid(input, "only an Audio Track has an input");
                }
                if (track.audio_input.track) {
                    const Value& at = member(input, "track");
                    (void)known(at, *track.audio_input.track);
                    if (*track.audio_input.track == track.id) {
                        invalid(at, "an input takes another track");
                    }
                }
                if (const auto& output = track.audio_input.output;
                    output
                    && (!track.audio_input.track
                        || !project.is_plugin_on(*track.audio_input.track, output->device))) {
                    invalid(member(input, "device"), "there is no such plugin on the input's track");
                }
            }
        }
        // The tracks that followers listen to (FOL-1), and that Clip Modulation is where it can
        // be (CLM-1).
        const auto check_modulators = [&](const Value& owner,
                                        const std::vector<Modulator>& modulators) {
            const auto on = std::ranges::find_if(project.tracks_, [&](const Track& track) {
                return &track.modulators == &modulators && !sums_tracks(track.kind);
            });
            if (std::ranges::count_if(modulators, &Modulator::of_clips)
                > static_cast<std::ptrdiff_t>(
                    on != project.tracks_.end() ? ClipModulation::most : 0)) {
                invalid(member(owner, "modulators"),
                        "at most 8 of an Audio or MIDI Track's Modulators are Clip Modulation");
            }
            for (std::size_t n = 0; n < modulators.size(); ++n) {
                const Follower* const follower = modulators[n].follower();
                if (follower != nullptr && follower->source && *follower->source != main_track) {
                    (void)known(member(array(owner, "modulators")[n], "source"),
                                *follower->source);
                }
            }
        };
        // In Layers too, to any depth.
        const auto check_chain = [&](const auto& self, const Value& chain,
                                     const std::vector<Device>& devices) -> void {
            // An older document has no "chain", and none of these.
            const auto entry = [&](std::size_t n) -> const Value& {
                return array(chain, "chain")[n];
            };
            for (std::size_t n = 0; n < devices.size(); ++n) {
                const Sidechain* const sidechain = sidechain_of(devices[n]);
                if (sidechain != nullptr && sidechain->source) {
                    (void)known(member(member(entry(n), "sidechain"), "source"),
                                *sidechain->source);
                }
                if (const auto* const stack = std::get_if<StackDevice>(&devices[n])) {
                    check_modulators(entry(n), stack->modulators);
                    for (std::size_t l = 0; l < stack->layers.size(); ++l) {
                        self(self, array(entry(n), "layers")[l], stack->layers[l].devices);
                    }
                }
            }
        };
        const auto check_sidechains = [&](const Value& chain, const std::vector<Device>& devices) {
            check_chain(check_chain, chain, devices);
        };
        check_sidechains(member(root, "main"), project.contents_.main.devices);
        for (std::size_t n = 0; n < values.size(); ++n) {
            check_sidechains(values[n], project.tracks_[n].devices);
        }
        check_modulators(root, project.contents_.modulators);
        check_modulators(member(root, "main"), project.contents_.main.modulators);
        for (std::size_t n = 0; n < values.size(); ++n) {
            check_modulators(values[n], project.tracks_[n].modulators);
        }
        // Once every track there is to take notes from is known.
        for (std::size_t n = 0; n < values.size(); ++n) {
            const Track& track = project.tracks_[n];
            if (track.midi_input.track
                && !project.loop_of_midi_input(track.id, *track.midi_input.track).empty()) {
                invalid(member(member(values[n], "midi_input"), "track"),
                        "the track's notes would come back to it");
            }
        }
        if (project.has_loop()) {
            invalid(member(values.front(), "id"),
                    "a track's output or input closes a loop, which only a Send may");
        }
    }

    static Track read_track(const Value& value, const std::vector<Scene>& scenes, Ids& ids)
    {
        Track track;
        track.id = TrackId{ids.take(value)};
        const auto kind = std::ranges::find(track_kinds, text(value, "kind"), kind_name);
        if (kind == std::end(track_kinds)) {
            invalid(member(value, "kind"),
                    "a track's kind is \"audio\", \"midi\", \"group\" or \"return\"");
        }
        track.kind = *kind;
        if (value.find("group") != nullptr) {
            if (track.kind == TrackKind::return_track) {
                invalid(member(value, "group"), "a Return is in no Group");
            }
            track.group = TrackId{whole_number(value, "group")};
        }
        track.name = text(value, "name");
        track.colour = colour(value, "colour");

        track.mixer = read_strip(value, track.kind == TrackKind::return_track,
                                 "only a Return is solo safe", true);

        read_devices(value, track, ids);

        if (value.find("midi_output") != nullptr) {
            const Value& output = member(value, "midi_output");
            if (!accepts_midi_clips(track.kind)) {
                invalid(output, "only a MIDI Track has a MIDI output");
            }
            MidiOutputTarget target;
            if (output.find("track") != nullptr) {
                if (output.find("port") != nullptr) {
                    invalid(output, "notes go to a port or to a track, not to both");
                }
                target.track = TrackId{whole_number(output, "track")};
            } else {
                target.port = text(output, "port");
                if (target.port.empty()) {
                    invalid(member(output, "port"), "\"port\" must name a MIDI output port");
                }
            }
            const std::uint64_t channel = whole_number(output, "channel");
            if (channel < MidiOutputTarget::min_channel || channel > MidiOutputTarget::max_channel) {
                invalid(member(output, "channel"), "\"channel\" must be from 1 to 16");
            }
            target.channel = static_cast<std::uint8_t>(channel);
            if (output.find("mpe") != nullptr) { // MPE-9
                const Value& zone = member(output, "mpe");
                if (target.track) {
                    invalid(zone, "MPE goes to a port, not to a track");
                }
                const std::string which = text(zone, "zone");
                const std::uint64_t channels = whole_number(zone, "channels");
                const std::uint64_t range = whole_number(zone, "range");
                if (which != "lower" && which != "upper") {
                    invalid(member(zone, "zone"), "\"zone\" must be \"lower\" or \"upper\"");
                }
                if (channels < 1 || channels > MpeOutput::most_channels) {
                    invalid(member(zone, "channels"), "\"channels\" must be from 1 to 15");
                }
                if (range < 1 || range > MpeOutput::most_range) {
                    invalid(member(zone, "range"), "\"range\" must be from 1 to 96 semitones");
                }
                target.mpe = MpeOutput{.upper = which == "upper",
                                       .channels = static_cast<std::uint8_t>(channels),
                                       .range = static_cast<std::uint8_t>(range)};
            }
            track.midi_output = std::move(target);
        }

        if (value.find("midi_input") != nullptr) {
            const Value& input = member(value, "midi_input");
            if (!accepts_midi_clips(track.kind)) {
                invalid(input, "only a MIDI Track has a MIDI input");
            }
            if (input.find("port") != nullptr) {
                track.midi_input.port = text(input, "port");
                if (track.midi_input.port->empty()) {
                    invalid(member(input, "port"), "\"port\" must name a MIDI input port");
                }
            }
            if (input.find("channel") != nullptr) {
                const std::uint64_t channel = whole_number(input, "channel");
                if (channel < MidiInputSource::min_channel
                    || channel > MidiInputSource::max_channel) {
                    invalid(member(input, "channel"), "\"channel\" must be from 1 to 16");
                }
                track.midi_input.channel = static_cast<std::uint8_t>(channel);
            }
            if (input.find("track") != nullptr) {
                if (track.midi_input.port || track.midi_input.channel) {
                    invalid(input, "a track's notes have no port and no channel");
                }
                track.midi_input.track = TrackId{whole_number(input, "track")};
                track.midi_input.before_effects = input.find("before_effects") != nullptr
                                                  && boolean(input, "before_effects");
            }
            track.midi_input.monitor = read_monitor(input);
        }

        if (value.find("audio_output") != nullptr) {
            const Value& output = member(value, "audio_output");
            const std::string& to = text(output, "to");
            if (to == "hardware") {
                track.audio_output = AudioOutput::to_hardware(text(output, "name"));
                if (track.audio_output.hardware.empty()) {
                    invalid(member(output, "name"), "\"name\" names a hardware output");
                }
            } else if (to == "sends_only") {
                track.audio_output = AudioOutput::sends_only();
            } else if (to == "track") {
                // Checked once all the tracks are known (read_routes()).
                track.audio_output = AudioOutput::to_track(TrackId{whole_number(output, "track")});
            } else {
                invalid(member(output, "to"),
                        "\"to\" must be \"hardware\", \"sends_only\" or \"track\"");
            }
        }
        if (value.find("audio_input") != nullptr) {
            const Value& input = member(value, "audio_input");
            if (input.find("track") != nullptr) {
                track.audio_input.track = TrackId{whole_number(input, "track")};
            }
            (void)member(input, "tap");
            SettingReader(input).word("tap", track.audio_input.tap, tap_point_words);
            track.audio_input.monitor = read_monitor(input);
            if (input.find("hardware") != nullptr) {
                track.audio_input.hardware = text(input, "hardware");
                if (track.audio_input.hardware.empty()) {
                    invalid(member(input, "hardware"), "\"hardware\" names a hardware input");
                }
                if (track.audio_input.track) {
                    invalid(input, "an input is a track or a hardware input, not both");
                }
            }
            if (input.find("main") != nullptr) {
                track.audio_input.main = boolean(input, "main");
                if (track.audio_input.main
                    && (track.audio_input.track || !track.audio_input.hardware.empty())) {
                    invalid(input, "an input is Main or something else, not both");
                }
            }
            if (input.find("output") != nullptr) {
                const auto number = whole_number(input, "output");
                if (number < 1 || number > std::numeric_limits<std::uint32_t>::max()) {
                    invalid(member(input, "output"), "a plugin's further outputs count from 1");
                }
                track.audio_input.output =
                    PluginOutput{.device = DeviceId{whole_number(input, "device")},
                                 .number = static_cast<std::uint32_t>(number)};
            }
        }

        if (value.find("delay") != nullptr) {
            const Value& delay = member(value, "delay");
            const bool in_ms = delay.find("ms") != nullptr;
            const std::string_view key = in_ms ? "ms" : "samples";
            const double amount = number(delay, key);
            const double limit = in_ms ? TrackDelay::max_ms : TrackDelay::max_samples;
            if (!(std::abs(amount) <= limit) || (!in_ms && amount != std::round(amount))) {
                invalid(member(delay, key), in_ms ? "a delay is from -500 to 500 ms"
                                                  : "a delay is a whole number of samples, "
                                                    "from -96000 to 96000");
            }
            track.delay = {.amount = amount,
                           .unit = in_ms ? TrackDelay::Unit::ms : TrackDelay::Unit::samples};
        }
        if (value.find("frozen") != nullptr) {
            track.frozen = boolean(value, "frozen");
            if (track.frozen && track.kind != TrackKind::audio && track.kind != TrackKind::midi) {
                invalid(member(value, "frozen"), "only a track with clips is frozen");
            }
        }
        if (value.find("tuning") != nullptr) {
            if (track.kind != TrackKind::midi) {
                invalid(member(value, "tuning"), "only a MIDI Track has a tuning of its own");
            }
            track.tuning = tuning(member(value, "tuning"));
        }
        if (value.find("tuned_by_bend") != nullptr) {
            const double range = number(value, "tuned_by_bend");
            if (track.kind != TrackKind::midi
                || !(range >= Track::least_bend_range && range <= Track::most_bend_range)) {
                invalid(member(value, "tuned_by_bend"),
                        "a MIDI Track is tuned by a bend of 1 to 96 semitones");
            }
            track.bend_range = range;
        }
        if (value.find("placed_as_heard") != nullptr) {
            track.placed_as_heard = boolean(value, "placed_as_heard");
            if (track.placed_as_heard && track.kind != TrackKind::audio
                && track.kind != TrackKind::midi) {
                invalid(member(value, "placed_as_heard"),
                        "only Audio and MIDI Tracks are recorded");
            }
        }

        read_modulators(value, track.modulators, ids);

        track.slots.resize(scenes.size());
        if (value.find("no_stop_marks") != nullptr) {
            for (const Value& id : array(value, "no_stop_marks")) {
                std::uint64_t wanted = 0;
                const bool number = id.kind() == Value::Kind::number
                                    && json::to_unsigned(id.text(), wanted);
                const auto found = std::ranges::find(scenes, SceneId{wanted}, &Scene::id);
                if (!number || found == scenes.end()) {
                    invalid(id, "\"no_stop_marks\" names a Scene that is not there");
                }
                track.slots[static_cast<std::size_t>(found - scenes.begin())].stop_mark = false;
            }
        }
        for (const Value& clip : array(value, "clips")) {
            if (sums_tracks(track.kind)) {
                invalid(clip, track.kind == TrackKind::group ? "a Group has no clips"
                                                             : "a Return has no clips");
            }
            const std::uint64_t scene = whole_number(clip, "scene");
            std::size_t row = 0;
            while (row < scenes.size() && scenes[row].id != SceneId{scene}) {
                ++row;
            }
            if (row == scenes.size()) {
                invalid(member(clip, "scene"), "there is no Scene " + std::to_string(scene));
            }
            if (!track.slots[row].empty()) {
                invalid(clip, "two clips in one Slot");
            }
            if (accepts_midi_clips(track.kind)) {
                track.slots[row].clip = read_midi_clip(clip, ids);
            } else {
                track.slots[row].clip = read_clip(clip, ids);
            }
        }
        if (value.find("timeline") != nullptr) {
            for (const Value& entry : array(value, "timeline")) {
                read_placed(entry, track.kind, track.timeline, ids);
            }
        }
        if (value.find("takes") != nullptr) {
            for (const Value& row : array(value, "takes")) {
                if (row.kind() != Value::Kind::array || row.items().empty()) {
                    invalid(row, "a row of takes is a list of at least one");
                }
                std::vector<TimelineClip>& takes = track.takes.emplace_back();
                for (const Value& entry : row.items()) {
                    read_placed(entry, track.kind, takes, ids);
                    takes.back().crossfade.reset();
                    takes.back().broken_off = boolean(entry, "broken_off");
                }
            }
        }
        return track;
    }

    static void read_fades(const Value& entry, TimelineClip& placed)
    {
        const auto read = [&entry](const char* name) {
            Fade fade;
            if (entry.find(name) != nullptr) {
                const Value& from = member(entry, name);
                fade = {.length = tick(from, "length"), .curve = number(from, "curve")};
                if (!(fade.curve >= -1.0 && fade.curve <= 1.0)) {
                    invalid(member(from, "curve"), "a fade's curve goes from -1 to 1");
                }
            }
            return fade;
        };
        placed.fade_in = read("fade_in");
        placed.fade_out = read("fade_out");
        const std::int64_t whole = placed.plays_for();
        if (placed.fade_in.length > whole || placed.fade_out.length > whole - placed.fade_in.length) {
            invalid(entry, "the fades of a clip are longer than it");
        }
        if (entry.find("crossfade") != nullptr) {
            const Value& from = member(entry, "crossfade");
            const std::string& shape = text(from, "shape");
            if (shape != "equal_power" && shape != "equal_gain") {
                invalid(member(from, "shape"), "no such shape of a crossfade");
            }
            placed.crossfade = Crossfade{.length = tick(from, "length"),
                                         .shape = shape == "equal_gain"
                                                      ? Crossfade::Shape::equal_gain
                                                      : Crossfade::Shape::equal_power};
            if (placed.crossfade->length <= 0) {
                invalid(member(from, "length"), "a crossfade is longer than nothing");
            }
        }
    }

    // A clip on the Timeline (PRJ-45) of a track of that kind, or a take, which goes after those
    // of the `row` read before it.
    static void read_placed(const Value& entry, TrackKind kind, std::vector<TimelineClip>& row,
                            Ids& ids)
    {
        if (sums_tracks(kind)) {
            invalid(entry, "a Group and a Return have no clips on the Timeline");
        }
        TimelineClip placed;
        placed.position = tick(entry, "position");
        if (accepts_midi_clips(kind)) {
            placed.clip = read_midi_clip(entry, ids);
        } else {
            placed.clip = read_clip(entry, ids);
        }
        if (!row.empty() && placed.position <= row.back().position) {
            invalid(member(entry, "position"), "the clips of a Timeline go by their position");
        }
        if (placed.loops()) {
            placed.length = tick(entry, "plays_for");
        }
        if (placed.plays_for() <= 0) {
            invalid(entry, "a clip on the Timeline lasts longer than nothing");
        }
        if (placed.clip.audio()) {
            read_fades(entry, placed);
        }
        row.push_back(std::move(placed));
    }

    // The "mixer" of a track or a Layer.
    static MixerStrip read_strip(const Value& value, bool solo_safe_allowed,
                                 const char* solo_safe_refusal, bool on_crossfader)
    {
        MixerStrip strip;
        const Value& mixer = member(value, "mixer");
        strip.volume_db = decibels(mixer, "volume_db", MixerStrip::max_volume_db);
        strip.pan = number(mixer, "pan");
        if (!(strip.pan >= MixerStrip::min_pan && strip.pan <= MixerStrip::max_pan)) {
            invalid(member(mixer, "pan"), "a pan is from -1 to 1");
        }
        strip.mute = boolean(mixer, "mute");
        strip.solo = boolean(mixer, "solo");
        if (mixer.find("solo_safe") != nullptr) {
            strip.solo_safe = boolean(mixer, "solo_safe");
            if (strip.solo_safe && !solo_safe_allowed) {
                invalid(member(mixer, "solo_safe"), solo_safe_refusal);
            }
        }
        if (const Value* const side = mixer.find("crossfade")) {
            const std::string word = text(mixer, "crossfade");
            if (!on_crossfader || (word != "a" && word != "b")) {
                invalid(*side, "a track is on side \"a\" or \"b\" of the crossfader");
            }
            strip.side = word == "a" ? CrossfadeSide::a : CrossfadeSide::b;
        }
        return strip;
    }

    // A Layer's "keys" or "velocities"; `zone` as it is if there is none.
    static void read_note_zone(const Value& value, const char* name, std::uint8_t lowest,
                               const StackDevice& in, NoteZone& zone)
    {
        const Value* const entry = value.find(name);
        if (entry != nullptr && in.role == StackRole::effect) {
            invalid(*entry, "a Layer of an Effect Stack takes no notes");
        }
        read_zone(value, name, lowest, zone);
    }

    // The same for its "selector", which a Layer of either kind of Stack may have.
    static void read_zone(const Value& value, const char* name, std::uint8_t lowest,
                          NoteZone& zone)
    {
        const Value* const entry = value.find(name);
        if (entry == nullptr) {
            return;
        }
        const auto read = [entry](const char* part) {
            const std::uint64_t number = whole_number(*entry, part);
            if (number > MidiNote::max_pitch) {
                invalid(member(*entry, part), "a zone goes up to 127");
            }
            return static_cast<std::uint8_t>(number);
        };
        zone = {.low = read("low"),
                .high = read("high"),
                .fade_low = read("fade_low"),
                .fade_high = read("fade_high")};
        if (!zone.valid(lowest)) {
            invalid(*entry, "a zone goes from a lowest to a highest, and its fades fit in it");
        }
    }

    // The number of a tag (MOD-23), or 0 for one from before there were any.
    static int tag(const Value& value)
    {
        constexpr std::uint64_t most = 1'000'000;
        if (value.find("tag") == nullptr) {
            return 0;
        }
        const std::uint64_t read = whole_number(value, "tag");
        if (read < 1 || read > most) {
            invalid(member(value, "tag"), "a tag's number is 1 or more");
        }
        return static_cast<int>(read);
    }

    static void read_macros(const std::vector<Value>& list, const Value& entry,
                            StackDevice& stack, Ids& ids)
    {
        if (list.size() > Macro::max_count) {
            invalid(member(entry, "macros"), "a Stack has at most 16 Macros");
        }
        const auto part = [](const Value& value, const char* name) {
            const double read = number(value, name);
            if (!(read >= 0.0 && read <= 1.0)) {
                invalid(member(value, name), "a Macro's value is from 0 to 1");
            }
            return read;
        };
        for (const Value& value : list) {
            Macro macro{.id = MacroId{ids.take(value)}, .tag = tag(value)};
            if (value.find("name") != nullptr) {
                macro.name = text(value, "name");
            }
            if (value.find("colour") != nullptr) {
                macro.colour = colour(value, "colour");
            }
            macro.value = part(value, "value");
            macro.default_value = part(value, "default");
            stack.macros.push_back(std::move(macro));
        }
    }

    // One Device of a track's chain, or of a Layer's of `in` unless that is null,
    // put at the end of `chain`.
    static void read_device(const Value& entry, Device device, const Track& track,
                            std::vector<Device>& chain, const StackDevice* in, Ids& ids)
    {
        set_id(device, DeviceId{ids.take(entry)});
        const SettingReader reader(entry);
        std::visit(
            [&reader](auto& kind) { std::remove_cvref_t<decltype(kind)>::describe(kind, reader); },
            device);
        if (takes_instrument_position(device)) {
            if (in != nullptr && in->role == StackRole::effect) {
                invalid(entry, "an Effect Stack holds no Instrument");
            }
            if (track.kind != TrackKind::midi || track.id == main_track) {
                invalid(entry, "only a MIDI Track has an Instrument");
            }
            if (instrument_place(chain) != chain.size()) {
                invalid(entry, in != nullptr ? "a Layer has one Instrument, before its effects"
                                             : "a track has one Instrument, before its effects");
            }
        }
        if (is_midi_effect(device)) {
            if (in != nullptr && in->role == StackRole::effect) {
                invalid(entry, "an Effect Stack holds no MIDI effects");
            }
            if (track.kind != TrackKind::midi || track.id == main_track) {
                invalid(entry, "only a MIDI Track has MIDI effects");
            }
            if (instrument_place(chain) != chain.size()) {
                invalid(entry, "MIDI effects stand first in their chain");
            }
        }
        if (auto* const effect = std::get_if<EffectDevice>(&device);
            effect != nullptr && entry.find("other") != nullptr) {
            EffectKind kind{};
            SettingReader(member(entry, "other")).effect("effect", kind, effect->other);
            if (kind != effect->effect) {
                invalid(member(entry, "other"), "both states are of the same effect");
            }
        }
        if (auto* const stack = std::get_if<StackDevice>(&device)) {
            if (entry.find("colour") != nullptr) {
                stack->colour = colour(entry, "colour");
            }
            if (entry.find("macros") != nullptr) {
                read_macros(array(entry, "macros"), entry, *stack, ids);
            }
            read_modulators(entry, stack->modulators, ids);
            for (const Value& value : array(entry, "layers")) {
                Layer layer{.id = LayerId{ids.take(value)}, .name = text(value, "name")};
                if (value.find("colour") != nullptr) {
                    layer.colour = colour(value, "colour");
                }
                layer.strip = read_strip(value, false, "a Layer is not solo safe", false);
                read_note_zone(value, "keys", NoteZones::lowest_key, *stack, layer.zones.keys);
                read_note_zone(value, "velocities", NoteZones::lowest_velocity, *stack,
                               layer.zones.velocities);
                read_zone(value, "selector", 0, layer.selector);
                if (value.find("chain") != nullptr) {
                    for (const Value& inner : array(value, "chain")) {
                        read_device(inner, blank_device(inner, text(inner, "kind")), track,
                                    layer.devices, stack, ids);
                    }
                }
                stack->layers.push_back(std::move(layer));
            }
        }
        // After what a Stack holds is read: whether it is an audio effect depends on it.
        if (track.id == main_track && !is_audio_effect(device)) {
            invalid(entry, "only audio effects go on Main");
        }
        if (sums_tracks(track.kind) && !is_audio_effect(device)) {
            invalid(entry, "only audio effects go on a Group or a Return");
        }
        chain.push_back(std::move(device));
    }

    // The Devices of a track, or of Main. Each kind had a key of its own before the chain had
    // one: "instrument", "pitch_gate", "plugin_effects", "cv_levels" and
    // "clocks" are still read, and never written.
    static void read_devices(const Value& value, Track& track, Ids& ids)
    {
        const auto add = [&track, &ids](const Value& entry, Device device) {
            read_device(entry, std::move(device), track, track.devices, nullptr, ids);
        };
        const auto add_list = [&value, &add](std::string_view key, const Device& blank) {
            if (value.find(key) != nullptr) {
                for (const Value& entry : array(value, key)) {
                    add(entry, blank);
                }
            }
        };

        if (value.find("chain") != nullptr) {
            for (const Value& entry : array(value, "chain")) {
                add(entry, blank_device(entry, text(entry, "kind")));
            }
        }
        if (const Value* const instrument = value.find("instrument")) {
            add(*instrument, PluginDevice{.role = PluginRole::instrument});
        }
        if (const Value* const pitch_gate = value.find("pitch_gate")) {
            add(*pitch_gate, PitchGateDevice{});
        }
        add_list("plugin_effects", PluginDevice{});
        add_list("cv_levels", CvLevelDevice{});
        add_list("clocks", ClockDevice{});
    }

    // A file from before Modulators had names gives none: each is then named by
    // its place, as it was shown.
    static Modulator read_modulator(const Value& value, std::size_t place, bool projects,
                                    Ids& ids)
    {
        Modulator modulator{.id = ModulatorId{ids.take(value)}, .tag = tag(value)};
        const std::string& kind = text(value, "kind");
        if (std::optional<ModulatorKind> made = modulator_kind_for(kind)) {
            modulator.kind = *std::move(made);
        } else {
            invalid(member(value, "kind"), "a Modulator's kind is " + modulator_kind_words());
        }
        modulator.name = modulator_stem(modulator.kind, projects) + std::to_string(place + 1);
        if (value.find("colour") != nullptr) {
            modulator.colour = colour(value, "colour");
        }
        const SettingReader reader(value);
        Modulator::describe(modulator, reader);
        if (modulator.name.empty()) {
            invalid(member(value, "name"), "a Modulator has a name");
        }
        std::visit(
            [&reader](auto& settings) {
                std::decay_t<decltype(settings)>::describe(settings, reader);
            },
            modulator.kind);
        if (value.find("outputs") != nullptr) {
            reader.each("outputs", modulator.outputs, output_count(modulator.kind));
        }
        return modulator;
    }

    // The Modulators of the track, Main or the Project that `value` describes.
    static void read_modulators(const Value& value, std::vector<Modulator>& modulators, Ids& ids,
                                bool projects = false)
    {
        if (value.find("modulators") != nullptr) {
            for (const Value& modulator : array(value, "modulators")) {
                modulators.push_back(
                    read_modulator(modulator, modulators.size(), projects, ids));
            }
        }
    }

    static double strength(const Value& value, const char* key)
    {
        const double strength = number(value, key);
        if (!(strength >= ModulationAmount::min_strength &&
              strength <= ModulationAmount::max_strength)) {
            invalid(member(value, key), "an Amount's strength is from -1 to 1");
        }
        return strength;
    }

    // A voice of the pitch and gate device that `value` names, from 0; in the
    // document they count from 1, as they do on screen.
    static std::size_t read_voice(const Value& value)
    {
        const std::uint64_t voice = whole_number(value, "voice");
        if (voice < 1 || voice > PitchGateDevice::max_voices) {
            invalid(member(value, "voice"), "a voice is from 1 to 16");
        }
        return static_cast<std::size_t>(voice - 1);
    }

    // A setting of an effect (FX-2), by its key in that effect's table.
    static EffectSettingDestination read_effect_setting(const Value& value, const Project& project)
    {
        const DeviceId device{whole_number(value, "device")};
        const std::string& key = text(value, "setting");
        const Track* const track = project.track_with(device);
        const auto* const effect =
            track != nullptr ? track->device<EffectDevice>(device) : nullptr;
        if (effect == nullptr
            && (track == nullptr || track->device<PitchGateDevice>(device) == nullptr)) {
            invalid(member(value, "device"), "there is no such effect");
        }
        const EffectType& type =
            effect_type(effect != nullptr ? effect->effect : EffectKind::hardware_instrument);
        const auto setting = type.setting(key);
        if (!setting) {
            invalid(member(value, "setting"), "the effect has no setting \"" + key + "\"");
        }
        if (!type.settings[*setting].modulated) {
            invalid(member(value, "setting"),
                    "the effect's setting \"" + key + "\" cannot be modulated");
        }
        return {.device = device, .setting = *setting};
    }

    // What says which one of its kind a Destination is, read from beside its
    // kind: one of these for each kind.
    static MainVolumeDestination read_fields(const Value&, const Project&,
                                             std::type_identity<MainVolumeDestination>)
    {
        return {};
    }
    static GrooveAmountDestination read_fields(const Value&, const Project&,
                                               std::type_identity<GrooveAmountDestination>)
    {
        return {};
    }
    static CrossfaderDestination read_fields(const Value&, const Project&,
                                             std::type_identity<CrossfaderDestination>)
    {
        return {};
    }
    static TrackVolumeDestination read_fields(const Value& value, const Project&,
                                              std::type_identity<TrackVolumeDestination>)
    {
        return {TrackId{whole_number(value, "track")}};
    }
    static TrackPanDestination read_fields(const Value& value, const Project&,
                                           std::type_identity<TrackPanDestination>)
    {
        return {TrackId{whole_number(value, "track")}};
    }
    static TrackMuteDestination read_fields(const Value& value, const Project&,
                                            std::type_identity<TrackMuteDestination>)
    {
        return {TrackId{whole_number(value, "track")}};
    }
    static SendLevelDestination read_fields(const Value& value, const Project&,
                                            std::type_identity<SendLevelDestination>)
    {
        return {TrackId{whole_number(value, "track")}, TrackId{whole_number(value, "to")}};
    }
    static CvLevelDestination read_fields(const Value& value, const Project&,
                                          std::type_identity<CvLevelDestination>)
    {
        return {DeviceId{whole_number(value, "device")}};
    }
    static AmountDestination read_fields(const Value& value, const Project&,
                                         std::type_identity<AmountDestination>)
    {
        return {AmountId{whole_number(value, "amount")}};
    }
    static PluginParameterDestination read_fields(const Value& value, const Project&,
                                                  std::type_identity<PluginParameterDestination>)
    {
        const std::uint64_t parameter = whole_number(value, "parameter");
        if (parameter > std::numeric_limits<std::uint32_t>::max()) {
            invalid(member(value, "parameter"), "a plugin has no such parameter");
        }
        return {DeviceId{whole_number(value, "device")}, static_cast<std::uint32_t>(parameter)};
    }
    static EffectSettingDestination read_fields(const Value& value, const Project& project,
                                                std::type_identity<EffectSettingDestination>)
    {
        return read_effect_setting(value, project);
    }
    static VoicePitchDestination read_fields(const Value& value, const Project&,
                                             std::type_identity<VoicePitchDestination>)
    {
        return {DeviceId{whole_number(value, "device")}, read_voice(value)};
    }
    // A Layer's volume, pan or mute (STK-10).
    static LayerSettingDestination read_fields(const Value& value, const Project&,
                                               std::type_identity<LayerSettingDestination>)
    {
        const std::string& word = text(value, "setting");
        for (const auto& [setting, name] : layer_setting_words) {
            if (name == word) {
                return {.layer = LayerId{whole_number(value, "layer")}, .setting = setting};
            }
        }
        invalid(member(value, "setting"), "a Layer's setting is \"volume\", \"pan\" or \"mute\"");
    }
    static NotesSource read_notes_source(const Value& value)
    {
        if (value.find("module") != nullptr) {
            return ModulatorId{whole_number(value, "module")};
        }
        return TrackId{whole_number(value, "track")};
    }
    static NotesInput read_notes_input(const Value& value)
    {
        if (value.find("layer") != nullptr) {
            return LayerId{whole_number(value, "layer")};
        }
        if (value.find("module") != nullptr) {
            return ModulatorId{whole_number(value, "module")};
        }
        return TrackId{whole_number(value, "track")};
    }
    // What makes the notes there (TOOL-51).
    static NotesJackDestination read_fields(const Value& value, const Project&,
                                            std::type_identity<NotesJackDestination>)
    {
        const std::string& word = text(value, "jack");
        for (const auto& [jack, name] : notes_jack_words) {
            if (name == word) {
                return {.to = read_notes_input(value), .jack = jack};
            }
        }
        invalid(member(value, "jack"), "a jack is \"pitch\", \"gate\" or \"velocity\"");
    }
    static LayerSelectorDestination read_fields(const Value& value, const Project&,
                                                std::type_identity<LayerSelectorDestination>)
    {
        return {DeviceId{whole_number(value, "stack")}};
    }
    static MacroDestination read_fields(const Value& value, const Project&,
                                        std::type_identity<MacroDestination>)
    {
        return {MacroId{whole_number(value, "macro")}};
    }
    // A setting of a Modulator (MOD-19), by its key in its kind's table.
    static ModulatorSettingDestination read_fields(
        const Value& value, const Project& project,
        std::type_identity<ModulatorSettingDestination>)
    {
        const ModulatorId id{whole_number(value, "modulator")};
        const Modulator* const modulator = project.find_modulator(id);
        if (modulator == nullptr) {
            invalid(member(value, "modulator"), "there is no such Modulator");
        }
        const std::string& key = text(value, "setting");
        const auto settings = modulator_settings(modulator->kind);
        for (std::size_t n = 0; n < settings.size(); ++n) {
            if (settings[n].key == key) {
                return {.modulator = id, .setting = n};
            }
        }
        invalid(member(value, "setting"), "the Modulator has no setting \"" + key + "\"");
    }

    // A Destination: its kind, and beside it which one of that kind.
    template <std::size_t... Kind>
    static ModulationDestination read_destination(const Value& value, const Project& project,
                                                  std::index_sequence<Kind...>)
    {
        const std::string kind = text(value, "kind");
        const auto keys = destination_keys();
        std::optional<ModulationDestination> found;
        (void)((kind == keys[Kind]
                && (found.emplace(read_fields(
                        value, project,
                        std::type_identity<std::variant_alternative_t<Kind, ModulationDestination>>{})),
                    true))
               || ...);
        if (!found) {
            std::string known;
            for (std::size_t n = 0; n < keys.size(); ++n) {
                known += (n == 0 ? "" : n + 1 == keys.size() ? " or " : ", ")
                         + quoted(keys[n]);
            }
            invalid(member(value, "kind"), "a Destination's kind is " + known);
        }
        return *found;
    }

    // A Source: a Modulator's id, or an object for a Macro (MAC-1), for what a voice puts
    // out (CV-17) or for what every note has (VOX-2).
    static ModulationSource read_source(const Value& value)
    {
        const Value& source = member(value, "source");
        if (source.find("module") != nullptr) {
            return ModuleOutput{ModulatorId{whole_number(source, "module")},
                                static_cast<std::size_t>(whole_number(source, "output"))};
        }
        const std::string kind = text(source, "kind");
        if (kind == "macro") {
            return MacroId{whole_number(source, "macro")};
        }
        for (const auto& [name, output] : voice_source_kinds) {
            if (kind == name) {
                return VoiceSource{.device = DeviceId{whole_number(source, "device")},
                                   .voice = read_voice(source),
                                   .output = output};
            }
        }
        for (const auto& [name, of_note] : note_value_kinds) {
            if (kind == name) {
                return NoteValueSource{.track = TrackId{whole_number(source, "track")},
                                       .value = of_note};
            }
        }
        if (kind == "launches") {
            return LaunchSource{TrackId{whole_number(source, "track")}};
        }
        if (kind == "transport") {
            return TransportSource{};
        }
        if (kind == "open_gate") {
            return OpenGateSource{DeviceId{whole_number(source, "device")}};
        }
        invalid(member(source, "kind"),
                "a Source's kind is \"transport\", \"launches\", \"open_gate\", \"macro\", \"voice_pitch\", \"voice_gate\", "
                "\"voice_velocity\", \"note_velocity\", \"note_pitch\", \"note_random\", "
                "\"note_gate\", \"note_bend\", \"note_pressure\", \"note_slide\" or \"note_release\"");
    }

    // What the Scope is set to (TOOL-65).
    static void read_scope(const Value& value, Project& project)
    {
        ScopeGroups scope;
        scope.all.clear();
        for (const Value& group : array(value, "groups")) {
            scope.all.push_back(read_scope_group(group, project));
        }
        if (scope.all.empty() || scope.all.size() > ScopeGroups::most) {
            invalid(member(value, "groups"), "the Scope has 1 to 64 groups");
        }
        const std::uint64_t shown = whole_number(value, "shown");
        if (shown >= scope.all.size()) {
            invalid(member(value, "shown"), "the Scope has no such group");
        }
        scope.shown = static_cast<std::size_t>(shown);
        project.scope_ = std::move(scope);
    }
    static ScopeGroup read_scope_group(const Value& value, const Project& project)
    {
        const auto trace = [](const Value& entry, std::string_view key) {
            const std::uint64_t number = whole_number(entry, key);
            if (number >= scope_traces) {
                invalid(member(entry, key), "the Scope has traces 0 to 3");
            }
            return static_cast<std::size_t>(number);
        };
        ScopeSettings scope;
        for (const Value& entry : array(value, "signals")) {
            const std::size_t at = trace(entry, "trace");
            std::optional<ScopeSignal>& signal = scope.signals[at];
            if (entry.find("source") != nullptr) {
                signal = read_source(entry);
            } else if (entry.find("cable") != nullptr) {
                signal = AmountId{whole_number(entry, "cable")};
            } else {
                signal = text(entry, "output");
            }
            if (!project.has_signal(*signal)) {
                invalid(entry, "there is no such signal for the Scope");
            }
            scope.as_notes[at] = entry.find("as_notes") != nullptr && boolean(entry, "as_notes");
        }
        if (value.find("follows") != nullptr) {
            scope.follows = trace(value, "follows");
        }
        if (value.find("ticks") != nullptr) {
            const Tick ticks = tick(value, "ticks");
            if (ticks < 1 || ticks > ScopeTicks::most) {
                invalid(member(value, "ticks"), "the Scope shows up to 256 beats");
            }
            scope.span = ScopeTicks{ticks};
        } else {
            const double seconds = number(value, "seconds");
            if (!(seconds >= ScopeSeconds::least && seconds <= ScopeSeconds::most)) {
                invalid(member(value, "seconds"), "the Scope shows from 0.005 to 30 seconds");
            }
            scope.span = ScopeSeconds{seconds};
        }
        if (value.find("trigger") != nullptr) {
            const Value& trigger = member(value, "trigger");
            scope.trigger = ScopeTrigger{.trace = trace(trigger, "trace"),
                                         .volts = number(trigger, "volts")};
        }
        scope.fitted = value.find("fitted") != nullptr && boolean(value, "fitted");
        return {.name = text(value, "name"), .settings = std::move(scope)};
    }

    // A control shown in Perform (PRJ-43).
    static void read_shown(const Value& value, Project& project)
    {
        const TrackId track = value.find("track") != nullptr
                                  ? TrackId{whole_number(value, "track")}
                                  : main_track;
        const ModulationDestination destination = read_destination(
            member(value, "destination"), project,
            std::make_index_sequence<std::variant_size_v<ModulationDestination>>{});
        try {
            project.show_in_perform(track, destination);
        } catch (const std::logic_error&) {
            invalid(member(value, "destination"),
                    "a track shows at most 16 controls in Perform, which are there");
        }
    }

    static AutomationPoints read_all_points(const Value& value, bool level)
    {
        AutomationPoints points;
        for (const Value& entry : array(value, "points")) {
            AutomationPoint point{.tick = tick(entry, "tick"),
                                  .value = level ? decibels(entry, "value",
                                                            std::numeric_limits<double>::infinity())
                                                 : number(entry, "value")};
            if (entry.find("curve") != nullptr) {
                point.curve = number(entry, "curve");
            }
            if (entry.find("hold") != nullptr) {
                point.hold = boolean(entry, "hold");
            }
            points.push_back(point);
        }
        return points;
    }

    // Those of a single note (MPE-2).
    static NoteCurves read_note_curves(const Value& note)
    {
        NoteCurves curves;
        for (const auto& [kind, key] : note_curve_keys) {
            const Value* const there = note.find(key);
            if (there == nullptr) {
                continue;
            }
            AutomationPoints points = read_all_points(*there, false);
            if (const auto refused = points_refusal(kind, points)) {
                invalid(*there, "in a note's " + quoted(key) + ", " + *refused);
            }
            curves = curves.with(kind, std::move(points));
        }
        return curves;
    }

    static std::optional<Tick> read_own_length(const Value& value)
    {
        if (value.find("length") == nullptr) {
            return std::nullopt;
        }
        const Tick length = tick(value, "length");
        if (length <= 0) {
            invalid(member(value, "length"), "\"length\" must be above 0");
        }
        return length;
    }

    static AutomationPoints read_points(const Value& value, const Project& project,
                                        const ModulationDestination& destination)
    {
        AutomationPoints points = read_all_points(value, in_decibels(project, destination));
        if (const auto refused = points_refusal(project, destination, points)) {
            invalid(member(value, "points"), *refused);
        }
        return points;
    }

    static void read_lane(const Value& value, Project& project)
    {
        const ModulationDestination destination = read_destination(
            member(value, "destination"), project,
            std::make_index_sequence<std::variant_size_v<ModulationDestination>>{});
        if (!project.has(destination)) {
            invalid(member(value, "destination"), "there is no such Destination");
        }
        if (project.lane(destination) != nullptr) {
            invalid(member(value, "destination"), "a Destination has at most one Lane");
        }
        AutomationPoints points = read_points(value, project, destination);
        if (points.empty()) {
            invalid(member(value, "points"), "a Lane has at least one point");
        }
        project.set_automation(destination, std::move(points));
    }

    // Clip Automation (CLA-1), which names its clip.
    static void read_clip_automation(const Value& value, Project& project)
    {
        const ClipId clip{whole_number(value, "clip")};
        const std::optional<ClipPlace> place = project.find_clip(clip);
        if (!place || place->timeline != nullptr) {
            invalid(member(value, "clip"), "there is no such clip in a Slot");
        }
        const ModulationDestination destination = read_destination(
            member(value, "destination"), project,
            std::make_index_sequence<std::variant_size_v<ModulationDestination>>{});
        if (!project.has(destination) || project.track_of(destination) != place->track) {
            invalid(member(value, "destination"), "there is no such Destination on its track");
        }
        if (std::ranges::any_of(project.clip_automation(clip),
                                [&destination](const ClipAutomation& automation) {
                                    return automation.curve.destination == destination;
                                })) {
            invalid(member(value, "destination"), "a clip has each Destination once");
        }
        const std::optional<Tick> length = read_own_length(value);
        AutomationPoints points = read_points(value, project, destination);
        if (points.empty()) {
            invalid(member(value, "points"), "Clip Automation has at least one point");
        }
        project.set_clip_automation(clip, destination, std::move(points), length);
    }

    // The curve of a clip for a Clip Modulation Source (CLM-1).
    static void read_clip_curve(const Value& value, Project& project)
    {
        const ClipId clip{whole_number(value, "clip")};
        const std::optional<ClipPlace> place = project.find_clip(clip);
        const std::optional<TakePlace> take = project.find_take(clip);
        if (!place && !take) {
            invalid(member(value, "clip"), "there is no such clip");
        }
        const TimelineClip* const of_take = take ? take->take : nullptr;
        const std::vector<ClipCurve>& there =
            of_take != nullptr ? of_take->clip->curves : project.clip_curves(clip);
        const TrackId track = take ? take->track : place->track;
        const ModulatorId source{whole_number(value, "source")};
        if (std::ranges::count(project.clip_modulation(track), source) == 0) {
            invalid(member(value, "source"), "there is no such Clip Modulation on its track");
        }
        if (std::ranges::count(there, source, &ClipCurve::source) > 0) {
            invalid(member(value, "source"), "a clip has one curve for a Source");
        }
        AutomationPoints points = read_all_points(value, false);
        if (points.empty()) {
            invalid(member(value, "points"), "a curve has at least one point");
        }
        const std::optional<Tick> length = read_own_length(value);
        try {
            project.set_clip_curve(clip, source, std::move(points), length);
        } catch (const std::invalid_argument& error) {
            invalid(member(value, "points"), error.what());
        }
    }

    // The curve of a controller in a MIDI clip (MID-43).
    static void read_controller(const Value& value, Project& project)
    {
        const ClipId clip{whole_number(value, "clip")};
        const std::optional<ClipPlace> place = project.find_clip(clip);
        const std::optional<TakePlace> take = project.find_take(clip);
        const MidiClip* const there = take    ? take->take->clip.midi()
                                      : place ? place->midi
                                              : nullptr;
        if (there == nullptr) {
            invalid(member(value, "clip"), "there is no such MIDI clip");
        }
        MidiController controller;
        const Value& which = member(value, "controller");
        if (which.kind() != Value::Kind::string) {
            const std::uint64_t number = whole_number(value, "controller");
            if (number > MidiController::max_number) {
                invalid(which, "a \"controller\" is from 0 to 119");
            }
            controller = {.kind = MidiController::Kind::control_change,
                          .number = static_cast<std::uint8_t>(number)};
        } else if (text(value, "controller") == "pressure") {
            controller = {.kind = MidiController::Kind::channel_pressure};
        } else if (text(value, "controller") != "pitch_bend") {
            invalid(which, "a \"controller\" is \"pitch_bend\", \"pressure\" or a number");
        }
        if (std::ranges::count(there->controllers, controller, &ControllerCurve::controller) > 0) {
            invalid(which, "a clip has one curve for a controller");
        }
        AutomationPoints points = read_all_points(value, false);
        if (const auto refused = points_refusal(controller, points)) {
            invalid(member(value, "points"), *refused);
        }
        project.set_controller_curve(clip, controller, std::move(points));
    }

    // What the mappings of knobs and of pads have in common: add_control().
    static ControlMessages read_control(const Value& value)
    {
        ControlMessages control;
        const std::string word = text(value, "control");
        const auto kind = std::ranges::find(control_kind_words, word, &ControlKindWord::word);
        if (kind == control_kind_words.end()) {
            invalid(member(value, "control"), "there is no such kind of control");
        }
        control.kind = kind->kind;
        control.number = midi_number(value, "number");
        if (value.find("channel") != nullptr) {
            control.channel = midi_number(value, "channel");
        }
        return control;
    }

    static std::uint8_t midi_number(const Value& value, const char* key)
    {
        const std::uint64_t found = whole_number(value, key);
        if (found > 127) {
            invalid(member(value, key), "a MIDI number is from 0 to 127");
        }
        return static_cast<std::uint8_t>(found);
    }

    static PadMapping read_pad_mapping(const Value& value, const Project& project, Ids& ids)
    {
        PadMapping mapping;
        mapping.id = PadMappingId{ids.take(value)};
        mapping.port = text(value, "port");
        mapping.control = read_control(value);
        mapping.last = midi_number(value, "last");
        if (value.find("track") != nullptr) {
            mapping.track = TrackId{whole_number(value, "track")};
        }
        if (value.find("scene") != nullptr) {
            mapping.scene = SceneId{whole_number(value, "scene")};
        }
        mapping.across = midi_number(value, "across");
        mapping.down = midi_number(value, "down");
        mapping.passes_on = value.find("passes_on") != nullptr && boolean(value, "passes_on");
        mapping.answers = value.find("answers") == nullptr || boolean(value, "answers");
        try {
            project.check(mapping);
        } catch (const std::logic_error& refused) {
            invalid(value, refused.what());
        }
        return mapping;
    }

    static SwitchMapping read_switch_mapping(const Value& value, const Project& project, Ids& ids)
    {
        SwitchMapping mapping;
        mapping.id = SwitchMappingId{ids.take(value)};
        mapping.port = text(value, "port");
        mapping.control = read_control(value);
        const std::string word = text(value, "switch");
        const auto kind = std::ranges::find(switch_words, word,
                                            &std::pair<SwitchTarget::Kind, std::string_view>::second);
        if (kind == switch_words.end()) {
            invalid(member(value, "switch"), "there is no such switch");
        }
        mapping.target.kind = kind->first;
        if (mapping.target.kind == SwitchTarget::Kind::device) {
            mapping.target.device = DeviceId{whole_number(value, "device")};
        } else {
            mapping.target.track = TrackId{whole_number(value, "track")};
        }
        mapping.follows = value.find("follows") != nullptr && boolean(value, "follows");
        mapping.passes_on = value.find("passes_on") != nullptr && boolean(value, "passes_on");
        mapping.answers = value.find("answers") == nullptr || boolean(value, "answers");
        try {
            project.check(mapping);
        } catch (const std::logic_error& refused) {
            invalid(value, refused.what());
        }
        return mapping;
    }

    static ControllerMapping read_controller_mapping(const Value& value, const Project& project,
                                                     Ids& ids)
    {
        ControllerMapping mapping;
        mapping.id = ControllerMappingId{ids.take(value)};
        mapping.port = text(value, "port");
        mapping.control = read_control(value);
        mapping.destination = read_destination(
            member(value, "destination"), project,
            std::make_index_sequence<std::variant_size_v<ModulationDestination>>{});
        const auto end = [&](const char* key) {
            return in_decibels(project, mapping.destination)
                       ? decibels(value, key, std::numeric_limits<double>::infinity())
                       : number(value, key);
        };
        mapping.minimum = end("minimum");
        mapping.maximum = end("maximum");
        mapping.passes_on = value.find("passes_on") != nullptr && boolean(value, "passes_on");
        mapping.answers = value.find("answers") == nullptr || boolean(value, "answers");
        const auto one_of = [&value](const auto& words, const char* key) {
            const std::string word = text(value, key);
            const auto found = std::ranges::find_if(
                words, [&word](const auto& each) { return each.second == word; });
            if (found == words.end()) {
                invalid(member(value, key), "there is no such mode of a control");
            }
            return found->first;
        };
        if (value.find("pick_up") != nullptr) {
            mapping.pick_up = one_of(pick_up_words, "pick_up");
        }
        if (value.find("steps") != nullptr) {
            mapping.steps = one_of(step_coding_words, "steps");
        }
        if (value.find("step") != nullptr) {
            mapping.step = number(value, "step");
        }
        try {
            return project.checked(std::move(mapping));
        } catch (const std::logic_error& refused) {
            invalid(value, refused.what());
        }
    }

    static ModulationAmount read_amount(const Value& value, const Project& project, Ids& ids)
    {
        ModulationAmount amount;
        amount.id = AmountId{ids.take(value)};
        amount.source = read_source(value);
        if (!project.has(amount.source)) {
            invalid(member(value, "source"), "there is no such Modulation Source");
        }
        amount.destination = read_destination(
            member(value, "destination"), project,
            std::make_index_sequence<std::variant_size_v<ModulationDestination>>{});
        if (value.find("curve") != nullptr) {
            amount.curve = number(value, "curve");
            if (!(amount.curve >= ModulationAmount::min_curve &&
                  amount.curve <= ModulationAmount::max_curve)) {
                invalid(member(value, "curve"), "an Amount's curve is from -1 to 1");
            }
        }
        if (value.find("unipolar") != nullptr) {
            amount.unipolar = boolean(value, "unipolar");
        }
        const std::string mode = text(value, "mode");
        if (mode == "range") {
            if (project.amounts_to(amount.destination).range) {
                invalid(member(value, "mode"), "a Destination has at most one Range mapping");
            }
            // In the Destination's units (MOD-3), decibels among them.
            const auto end = [&](const char* key) {
                const double found =
                    in_decibels(project, amount.destination)
                        ? decibels(value, key, std::numeric_limits<double>::infinity())
                        : number(value, key);
                if (const auto refused = range_end_refusal(project, amount.destination, found)) {
                    invalid(member(value, key), *refused);
                }
                return found;
            };
            amount.mode = ModulationMode::range;
            amount.minimum = end("minimum");
            amount.maximum = end("maximum");
            return amount;
        }
        if (mode == "octaves") {
            if (!is_pitched(project, amount.destination)) {
                invalid(member(value, "mode"), "only a pitch or a frequency is moved by octaves");
            }
            amount.mode = ModulationMode::octaves;
            return amount;
        }
        if (mode != "offset") {
            invalid(member(value, "mode"),
                    "an Amount's mode is \"offset\", \"range\" or \"octaves\"");
        }
        amount.strength = strength(value, "strength");
        return amount;
    }

    static Tempo frozen_tempo(const Value& value)
    {
        const double bpm = number(value, "tempo");
        if (!(bpm >= Tempo::min_hundredths_of_bpm / 100.0
              && bpm <= Tempo::max_hundredths_of_bpm / 100.0)) {
            invalid(member(value, "tempo"), "the tempo must be from 20 to 999 BPM");
        }
        return Tempo::from_bpm(bpm);
    }

    // The reverse of add_launching().
    template <class Clip>
    static void read_launching(const Value& value, Clip& clip)
    {
        clip.active = boolean(value, "active");
        clip.colour = colour(value, "colour");
        clip.time_signature = time_signature(value, "time_signature");
        clip.launch_quantization = quantization(value, "launch_quantization");
        clip.launch_mode = launch_mode(value);
        clip.legato = value.find("legato") != nullptr && boolean(value, "legato");
        if (value.find("velocity_to_volume") != nullptr) {
            clip.velocity_to_volume = number(value, "velocity_to_volume");
            if (!(clip.velocity_to_volume >= 0.0 && clip.velocity_to_volume <= 1.0)) {
                invalid(member(value, "velocity_to_volume"), "it is from 0 to 1");
            }
        }
        clip.next_action = next_action(value);
        if (value.find("frozen") != nullptr) {
            const Value& frozen = member(value, "frozen");
            FrozenSound sound{.file = path(frozen, "file"),
                              .audio = nullptr,
                              .anchors = anchors(frozen),
                              .tempo = frozen_tempo(frozen),
                              .begin = tick(frozen, "begin"),
                              .end = tick(frozen, "end"),
                              .tail = tick(frozen, "tail"),
                              .loop_begin = frozen.find("loop_begin") != nullptr
                                                ? optional_tick(frozen, "loop_begin")
                                                : std::nullopt};
            if (sound.anchors.empty() || sound.end <= sound.begin
                || (sound.loop_begin
                    && (*sound.loop_begin < sound.begin || *sound.loop_begin >= sound.end))) {
                invalid(frozen, "what was rendered of a clip has a length, and a loop inside it");
            }
            clip.frozen = std::move(sound);
        }
        if (value.find("groove") != nullptr) {
            const Value& groove = member(value, "groove");
            const auto percent = [&](const char* key) {
                const double there = number(groove, key);
                if (!(std::abs(there) <= GrooveUse::most_amount) || there != std::round(there)) {
                    invalid(member(groove, key), "it is whole per cent, in its range");
                }
                return static_cast<int>(there);
            };
            clip.groove = GrooveUse{.groove = GrooveId{whole_number(groove, "groove")},
                                    .timing = percent("timing"),
                                    .velocity = percent("velocity"),
                                    .quantize = percent("quantize"),
                                    .random = percent("random")};
            if (!clip.groove->valid()) {
                invalid(groove, "its amounts are in their ranges");
            }
        }
    }

    static ChosenTuning tuning(const Value& value)
    {
        const auto file = [&value](const char* key) {
            std::optional<TuningSettings::File> found;
            if (value.find(key) != nullptr) {
                const Value& there = member(value, key);
                found = {.name = text(there, "name"), .text = text(there, "text")};
            }
            return found;
        };
        TuningSettings settings{.scale = file("scale"),
                                .mapping = file("mapping"),
                                .reference_hz = number(value, "reference")};
        try {
            return ChosenTuning(std::move(settings));
        } catch (const std::exception& refused) {
            invalid(value, refused.what());
        }
    }

    // A clip has only a groove that the Project has.
    static void require_grooves(const Value& value, const Project& project, const Track& track)
    {
        const auto require = [&](const AnyClip& content) {
            const ClipBasics* clip = content.midi();
            if (clip == nullptr) {
                clip = content.audio();
            }
            if (clip != nullptr && clip->groove
                && project.groove(clip->groove->groove) == nullptr) {
                invalid(value, "a clip of it has a groove that is not in the Project");
            }
        };
        for (const Slot& slot : track.slots) {
            require(slot.clip);
        }
        for (const TimelineClip& placed : track.timeline) {
            require(placed.clip);
        }
    }

    static MidiClip read_midi_clip(const Value& value, Ids& ids)
    {
        MidiClip clip;
        clip.id = ClipId{ids.take(value)};
        clip.name = text(value, "name");
        clip.length = tick(value, "length");
        clip.start = tick(value, "start");
        clip.end = optional_tick(value, "end");
        clip.loop = boolean(value, "loop");
        clip.loop_start = optional_tick(value, "loop_start");
        clip.loop_length = optional_tick(value, "loop_length");
        read_launching(value, clip);
        if (clip.length <= 0) {
            invalid(member(value, "length"), "a clip's \"length\" must be above 0");
        }
        if (clip.region_end() > clip.length || clip.start >= clip.region_end()) {
            invalid(member(value, "start"),
                    "a clip's \"start\" must be before its \"end\", and its \"end\" within its "
                    "\"length\"");
        }
        if (clip.loop_length && *clip.loop_length <= 0) {
            invalid(member(value, "loop_length"), "\"loop_length\" must be above 0");
        }
        for (const Value& item : array(value, "notes")) {
            const std::uint64_t pitch = whole_number(item, "pitch");
            const std::uint64_t velocity = whole_number(item, "velocity");
            if (pitch > MidiNote::max_pitch) {
                invalid(member(item, "pitch"), "\"pitch\" must be from 0 to 127");
            }
            if (velocity < MidiNote::min_velocity || velocity > MidiNote::max_velocity) {
                invalid(member(item, "velocity"), "\"velocity\" must be from 1 to 127");
            }
            const auto within = [&item](std::string_view key, std::uint64_t least,
                                        std::uint64_t most, std::uint64_t otherwise) {
                if (item.find(key) == nullptr) {
                    return otherwise;
                }
                const std::uint64_t given = whole_number(item, key);
                if (given < least || given > most) {
                    invalid(member(item, key), quoted(key) + " must be from "
                                                   + std::to_string(least) + " to "
                                                   + std::to_string(most));
                }
                return given;
            };
            const MidiNote note{.pitch = static_cast<std::uint8_t>(pitch),
                                .start = tick(item, "start"),
                                .length = tick(item, "length"),
                                .velocity = static_cast<std::uint8_t>(velocity),
                                .off = item.find("off") != nullptr && boolean(item, "off"),
                                .chance = static_cast<std::uint8_t>(
                                    within("chance", 0, MidiNote::max_chance, MidiNote::max_chance)),
                                .velocity_spread = static_cast<std::uint8_t>(
                                    within("velocity_spread", 0, MidiNote::max_velocity, 0)),
                                .repeats = static_cast<std::uint8_t>(
                                    within("repeats", 1, MidiNote::max_repeats, 1)),
                                .group = static_cast<std::uint16_t>(within(
                                    "group", 0, std::numeric_limits<std::uint16_t>::max(), 0)),
                                .release = static_cast<std::uint8_t>(within(
                                    "release", 0, MidiNote::max_velocity, MidiNote::usual_release)),
                                .curves = read_note_curves(item)};
            if (note.length <= 0) {
                invalid(member(item, "length"), "a note's \"length\" must be above 0");
            }
            clip.notes.push_back(note);
        }
        if (!valid_notes(clip.notes)) {
            invalid(member(value, "notes"),
                    "notes must follow each other by start and pitch, and notes of one pitch "
                    "must not overlap");
        }
        clip.scale = scale_in(value);
        return clip;
    }

    static AudioClip read_clip(const Value& value, Ids& ids)
    {
        AudioClip clip;
        clip.id = ClipId{ids.take(value)};
        clip.name = text(value, "name");
        clip.file = path(value, "file");
        clip.start = static_cast<std::size_t>(whole_number(value, "start"));
        if (const auto end = optional_whole_number(value, "end")) {
            clip.end = static_cast<std::size_t>(*end);
        }
        clip.gain_db = decibels(value, "gain_db", AudioClip::max_gain_db);
        clip.declick = boolean(value, "declick");
        read_launching(value, clip);
        clip.stretch = boolean(value, "stretch");
        if (const auto mode = value_for(text(value, "stretch_mode"), stretch_mode_words)) {
            clip.stretch_mode = *mode;
        } else {
            invalid(member(value, "stretch_mode"),
                    "\"stretch_mode\" must be \"repitch\", \"high_quality\" or \"slices\"");
        }
        // Pitch (AUD-43) came after the first documents: without these keys, a
        // clip is not transposed.
        if (value.find("transpose") != nullptr) {
            const double semitones = number(value, "transpose");
            if (!(semitones >= -AudioClip::max_transpose && semitones <= AudioClip::max_transpose)
                || semitones != std::floor(semitones)) {
                invalid(member(value, "transpose"),
                        "\"transpose\" must be a whole number of semitones from -48 to 48");
            }
            clip.transpose = static_cast<int>(semitones);
        }
        if (value.find("detune_cents") != nullptr) {
            const double cents = number(value, "detune_cents");
            if (!(cents >= -AudioClip::max_detune_cents && cents <= AudioClip::max_detune_cents)) {
                invalid(member(value, "detune_cents"),
                        "\"detune_cents\" must be from -50 to 50");
            }
            clip.detune_cents = cents;
        }
        if (const Value* const slices = value.find("slices")) {
            const auto cut_at = value_for(text(*slices, "cut_at"), cut_at_words);
            if (!cut_at) {
                invalid(member(*slices, "cut_at"), "\"cut_at\" is none that there is");
            }
            clip.slices = {.cut_at = *cut_at,
                           .length = number(*slices, "length"),
                           .fill = boolean(*slices, "fill")};
            if (!(clip.slices.length >= SliceSettings::least_length && clip.slices.length <= 1.0)) {
                invalid(member(*slices, "length"), "the length of the slices must be from 0.01 to 1");
            }
        }
        if (value.find("preserve_formants") != nullptr) {
            clip.preserve_formants = boolean(value, "preserve_formants");
        }
        const double bpm = number(value, "source_tempo");
        if (!(bpm >= Tempo::min_hundredths_of_bpm / 100.0 &&
              bpm <= Tempo::max_hundredths_of_bpm / 100.0)) {
            invalid(member(value, "source_tempo"), "the source tempo must be from 20 to 999 BPM");
        }
        clip.source_tempo = Tempo::from_bpm(bpm);
        if (value.find("tempo_from") != nullptr) {
            const auto from = value_for(text(value, "tempo_from"), tempo_from_words);
            if (!from) {
                invalid(member(value, "tempo_from"), "\"tempo_from\" is none that there is");
            }
            clip.tempo_from = *from;
            clip.tempo_sure = boolean(value, "tempo_sure");
        }
        clip.anchors = anchors(value);
        clip.start_tick = tick(value, "start_tick");
        clip.end_tick = optional_tick(value, "end_tick");
        clip.loop = boolean(value, "loop");
        clip.loop_start = optional_tick(value, "loop_start");
        clip.loop_length = optional_tick(value, "loop_length");
        if (clip.stretch && clip.anchors.empty()) {
            invalid(member(value, "anchors"), "a stretched clip needs at least one Anchor");
        }
        if (clip.loop && !clip.stretch) {
            invalid(member(value, "loop"), "only a stretched clip can loop");
        }
        if (const Value* const turned = value.find("reversed")) {
            clip.reversed = ClipPositions{
                .start = static_cast<std::size_t>(whole_number(*turned, "start")),
                .end = member(*turned, "end").is_null()
                           ? std::nullopt
                           : std::optional(static_cast<std::size_t>(whole_number(*turned, "end"))),
                .anchors = anchors(*turned),
                .start_tick = tick(*turned, "start_tick"),
                .end_tick = optional_tick(*turned, "end_tick"),
                .loop_start = optional_tick(*turned, "loop_start"),
                .loop_length = optional_tick(*turned, "loop_length")};
        }
        if (const Value* const transients = value.find("transients")) {
            clip.transient_sensitivity = number(*transients, "sensitivity");
            if (!(clip.transient_sensitivity >= 0.0 && clip.transient_sensitivity <= 1.0)) {
                invalid(member(*transients, "sensitivity"), "the Sensitivity must be from 0 to 1");
            }
            const auto frames = [transients](const char* key) {
                std::vector<std::size_t> all;
                for (const Value& frame : array(*transients, key)) {
                    all.push_back(static_cast<std::size_t>(as_whole_number(frame, key)));
                }
                std::ranges::sort(all);
                return all;
            };
            clip.added_transients = frames("added");
            clip.removed_transients = frames("removed");
        }
        if (value.find("gaps") != nullptr) {
            for (const Value& gap : array(value, "gaps")) {
                clip.gaps.push_back(
                    {.frame = static_cast<std::size_t>(whole_number(gap, "frame")),
                     .lost = static_cast<std::uint32_t>(whole_number(gap, "lost"))});
            }
        }
        return clip;
    }

    static std::vector<Anchor> anchors(const Value& value)
    {
        std::vector<Anchor> all;
        for (const Value& anchor : array(value, "anchors")) {
            const Anchor read{.sample = static_cast<std::size_t>(whole_number(anchor, "sample")),
                              .tick = tick(anchor, "tick")};
            if (!all.empty()
                && (read.sample <= all.back().sample || read.tick <= all.back().tick)) {
                invalid(anchor, "Anchors must follow each other in the file and in the clip");
            }
            all.push_back(read);
        }
        return all;
    }

    // Gives the clip its audio, or, if its file cannot be used, leaves it
    // offline with the reason (AUD-50). Only a document that is wrong in
    // itself is refused: a missing, unreadable or unfitting file never stops a
    // Project from opening, and nothing here changes a setting of the clip.
    static void load(Project& project, AudioClip& clip)
    {
        // What the document alone can say.
        if ((clip.end && clip.start >= *clip.end) ||
            (clip.stretch && clip.end_tick && clip.start_tick >= *clip.end_tick) ||
            (clip.stretch && clip.loop && clip.loop_length.value_or(1) <= 0)) {
            throw ProjectFileError("the clip \"" + clip.name + "\" has a start after its end");
        }
        const std::string file = "\"" + std::string(path_value(clip.file).text()) + "\"";
        try {
            project.load_media(clip);
        } catch (const std::exception& error) {
            std::error_code ignored;
            const fs::path where = clip.file.is_absolute() ? clip.file : project.folder_ / clip.file;
            const bool there = fs::exists(where, ignored);
            clip.audio.reset();
            clip.overview.reset();
            clip.found_transients.reset();
            clip.fault = there
                             ? MediaFault{.kind = MediaFault::Kind::unreadable,
                                          .message = file + " could not be read: " + error.what()}
                             : MediaFault{.kind = MediaFault::Kind::missing,
                                          .message = file + " is missing"};
            return;
        }
        if (const auto reason = media_mismatch(clip, clip.audio)) {
            clip.audio.reset();
            clip.overview.reset();
            clip.found_transients.reset();
            clip.fault = MediaFault{.kind = MediaFault::Kind::mismatched,
                                    .message = file + " is not the file this clip was made from: "
                                               + *reason};
        }
    }
};

} // namespace detail

NewerProjectError::NewerProjectError(int version)
    : ProjectFileError("This Project was saved by a newer version of Evenflow (document version " +
                       std::to_string(version) + "); this version opens documents up to version " +
                       std::to_string(current_schema_version()) + "."),
      version_(version)
{
}

std::string project_document(const Project& project)
{
    Value root = Value::object();
    root.add("format", Value::string(std::string(format_name)));
    root.add("schema_version", Value::integer(static_cast<std::uint64_t>(current_schema_version())));
    root.add("ticks_per_quarter_note",
             Value::integer(static_cast<std::uint64_t>(ticks_per_quarter_note)));
    root.add("next_id", Value::integer(detail::ProjectFileAccess::next_id(project)));
    root.add("tempo", tempo_value(project.tempo()));
    root.add("time_signature", time_signature_value(project.time_signature()));
    const auto tick_of = [](Tick tick) {
        return Value::integer(static_cast<std::uint64_t>(tick));
    };
    if (const auto& changes = project.tempo_map().tempos(); changes.size() > 1) {
        if (changes.front().ramps) {
            root.add("tempo_ramps", Value::boolean(true));
        }
        Value& list = root.add("tempo_changes", Value::array());
        for (const TempoChange& change : std::span(changes).subspan(1)) {
            Value& one = list.push(Value::object(true));
            one.add("tick", tick_of(change.tick));
            one.add("tempo", tempo_value(change.tempo));
            one.add("ramps", Value::boolean(change.ramps));
        }
    }
    if (const auto& changes = project.tempo_map().signatures(); changes.size() > 1) {
        Value& list = root.add("time_signature_changes", Value::array());
        for (const SignatureChange& change : std::span(changes).subspan(1)) {
            Value& one = list.push(Value::object(true));
            one.add("tick", tick_of(change.tick));
            one.add("time_signature", time_signature_value(change.signature));
        }
    }
    root.add("launch_quantization", quantization_value(project.launch_quantization()));
    if (project.cv_limit() != cv_default_limit) {
        root.add("cv_limit", Value::number(project.cv_limit()));
    }
    add_scale(root, project.scale());
    if (!project.next_actions()) {
        root.add("next_actions", Value::boolean(false));
    }
    if (project.loops() || project.loop_range() != LoopRange{}) {
        Value& range = root.add("loop_range", Value::object(true));
        range.add("start",
                  Value::integer(static_cast<std::uint64_t>(project.loop_range().start)));
        range.add("end", Value::integer(static_cast<std::uint64_t>(project.loop_range().end)));
        range.add("on", Value::boolean(project.loops()));
    }
    if (!(project.tuning() == ChosenTuning())) { // SCL-3
        add_tuning(root, project.tuning());
    }
    if (project.groove_amount() != 1.0) {
        root.add("groove_amount", Value::number(project.groove_amount()));
    }
    if (!project.grooves().empty()) {
        Value& grooves = root.add("grooves", Value::array());
        for (const Groove& groove : project.grooves()) {
            Value& value = grooves.push(Value::object());
            value.add("id", Value::integer(static_cast<std::uint64_t>(groove.id)));
            value.add("name", Value::string(groove.name));
            value.add("step", Value::integer(static_cast<std::uint64_t>(groove.step)));
            Value& steps = value.add("steps", Value::array());
            for (const Groove::Step& each : groove.steps) {
                Value& step = steps.push(Value::object(true));
                step.add("move", Value::number(static_cast<double>(each.move)));
                step.add("velocity", Value::number(each.velocity));
            }
        }
    }
    if (!project.places().empty()) {
        Value& places = root.add("places", Value::array());
        for (const Place& place : project.places()) {
            Value& value = places.push(Value::object(true));
            value.add("id", id_value(place.id));
            value.add("tick", Value::integer(static_cast<std::uint64_t>(place.at)));
            value.add("name", Value::string(place.name));
            value.add("colour", colour_value(place.colour));
            value.add("stops", Value::boolean(place.stops));
        }
    }
    if (const RecordSettings& record = project.record_settings(); record != RecordSettings{}) {
        Value& settings = root.add("recording", Value::object(true));
        settings.add("count_in", Value::integer(static_cast<std::uint64_t>(record.count_in)));
        settings.add("punch", Value::boolean(record.punches));
        settings.add("add_notes", Value::boolean(record.adds_notes));
        settings.add("slot_length", Value::integer(static_cast<std::uint64_t>(record.slot_bars)));
    }
    Value& main = root.add(
        "main", Value::object(project.main().devices.empty() && project.main().modulators.empty()));
    main.add("volume_db", decibels_value(project.main_volume_db()));
    if (const Crossfader& crossfader = project.crossfader(); crossfader != Crossfader{}) {
        Value& value = main.add("crossfader", Value::object(true));
        value.add("position", Value::number(crossfader.position));
        value.add("curve", Value::string(std::string(
                               std::ranges::find(crossfade_curve_words, crossfader.curve,
                                                 &CrossfadeCurveWord::value)
                                   ->word)));
    }
    add_chain(main, project.main().devices);
    add_modulators(main, project.main().modulators);
    Value& scenes = root.add("scenes", Value::array());
    for (const Scene& scene : project.scenes()) {
        Value& value = scenes.push(Value::object(true));
        value.add("id", id_value(scene.id));
        value.add("name", Value::string(scene.name));
        value.add("colour", colour_value(scene.colour));
        // Only when it sets them (GRID-45).
        if (scene.tempo) {
            value.add("tempo", tempo_value(*scene.tempo));
        }
        if (scene.time_signature) {
            value.add("time_signature", time_signature_value(*scene.time_signature));
        }
        add_next_action(value, scene.next_action, Scene::default_next_action);
    }
    Value& tracks = root.add("tracks", Value::array());
    for (const Track& track : project.tracks()) {
        tracks.push(track_value(track, project.is_folded(track.id), project.scenes()));
    }
    // The Project's own Modulators (LFO-1), only when it has some.
    add_modulators(root, project.modulators());
    // The Amounts (ADR 0010), one to a line, only when there are some.
    if (!project.amounts().empty()) {
        Value& modulation = root.add("modulation", Value::array());
        for (const ModulationAmount& amount : project.amounts()) {
            Value& entry = modulation.push(Value::object(true));
            entry.add("id", id_value(amount.id));
            add_source(entry, amount.source);
            add_destination(entry, project, amount.destination);
            // Only where they are not as an Amount starts (MOD-4, MOD-16).
            if (amount.curve != 0.0) {
                entry.add("curve", Value::number(amount.curve));
            }
            if (amount.unipolar) {
                entry.add("unipolar", Value::boolean(true));
            }
            if (amount.mode == ModulationMode::offset) {
                entry.add("mode", Value::string("offset"));
                entry.add("strength", Value::number(amount.strength));
                continue;
            }
            if (amount.mode == ModulationMode::octaves) {
                entry.add("mode", Value::string("octaves"));
                continue;
            }
            // In the Destination's units (MOD-3), decibels among them.
            const auto end = [level = in_decibels(project, amount.destination)](double value) {
                return level ? decibels_value(value) : Value::number(value);
            };
            entry.add("mode", Value::string("range"));
            entry.add("minimum", end(amount.minimum));
            entry.add("maximum", end(amount.maximum));
        }
    }
    if (const ScopeGroups& scope = project.scope(); scope != ScopeGroups{}) {
        add_scope(root, project, scope);
    }
    // The controls that move parameters (MAP-4), one to a line.
    if (!project.controller_mappings().empty()) {
        Value& mappings = root.add("controller_mappings", Value::array());
        for (const ControllerMapping& mapping : project.controller_mappings()) {
            Value& entry = mappings.push(Value::object(true));
            entry.add("id", id_value(mapping.id));
            entry.add("port", Value::string(mapping.port));
            add_control(entry, mapping.control);
            add_destination(entry, project, mapping.destination);
            const auto end = [level = in_decibels(project, mapping.destination)](double value) {
                return level ? decibels_value(value) : Value::number(value);
            };
            entry.add("minimum", end(mapping.minimum));
            entry.add("maximum", end(mapping.maximum));
            if (mapping.passes_on) {
                entry.add("passes_on", Value::boolean(true));
            }
            if (!mapping.answers) {
                entry.add("answers", Value::boolean(false));
            }
            entry.add("pick_up", Value::string(word_of(pick_up_words, mapping.pick_up)));
            if (mapping.steps) {
                entry.add("steps", Value::string(word_of(step_coding_words, *mapping.steps)));
            }
            entry.add("step", Value::number(mapping.step));
        }
    }
    // The pads that launch, one mapping to a line.
    if (!project.pad_mappings().empty()) {
        Value& mappings = root.add("pad_mappings", Value::array());
        for (const PadMapping& mapping : project.pad_mappings()) {
            Value& entry = mappings.push(Value::object(true));
            entry.add("id", id_value(mapping.id));
            entry.add("port", Value::string(mapping.port));
            add_control(entry, mapping.control);
            entry.add("last", Value::integer(mapping.last));
            if (mapping.track) { // without one: Scenes
                entry.add("track", id_value(*mapping.track));
            }
            if (mapping.scene) { // without one: from the one selected
                entry.add("scene", id_value(*mapping.scene));
            }
            entry.add("across", Value::integer(static_cast<std::uint64_t>(mapping.across)));
            entry.add("down", Value::integer(static_cast<std::uint64_t>(mapping.down)));
            if (mapping.passes_on) {
                entry.add("passes_on", Value::boolean(true));
            }
            if (!mapping.answers) {
                entry.add("answers", Value::boolean(false));
            }
        }
    }
    // The buttons that switch tracks and Devices, one to a line.
    if (!project.switch_mappings().empty()) {
        Value& mappings = root.add("switch_mappings", Value::array());
        for (const SwitchMapping& mapping : project.switch_mappings()) {
            Value& entry = mappings.push(Value::object(true));
            entry.add("id", id_value(mapping.id));
            entry.add("port", Value::string(mapping.port));
            add_control(entry, mapping.control);
            entry.add("switch", Value::string(word_of(switch_words, mapping.target.kind)));
            if (mapping.target.kind == SwitchTarget::Kind::device) {
                entry.add("device", id_value(mapping.target.device));
            } else {
                entry.add("track", id_value(mapping.target.track));
            }
            if (mapping.follows) {
                entry.add("follows", Value::boolean(true));
            }
            if (mapping.passes_on) {
                entry.add("passes_on", Value::boolean(true));
            }
            if (!mapping.answers) {
                entry.add("answers", Value::boolean(false));
            }
        }
    }
    // The cables that carry notes (TOOL-49), one to a line.
    if (!project.notes_cables().empty()) {
        Value& cables = root.add("notes_cables", Value::array());
        for (const NotesCable& cable : project.notes_cables()) {
            Value& entry = cables.push(Value::object(true));
            entry.add("id", id_value(cable.id));
            add_notes_input(entry.add("from", Value::object(true)),
                            std::visit([](const auto from) { return NotesInput{from}; }, cable.from));
            add_notes_input(entry.add("to", Value::object(true)), cable.to);
        }
    }
    // The Lanes (AUT-1), only when there are some.
    if (!project.lanes().empty()) {
        Value& automation = root.add("automation", Value::array());
        for (const AutomationLane& lane : project.lanes()) {
            add_curve(automation.push(Value::object()), project, lane);
        }
    }
    // Clip Automation (CLA-1) likewise, each with its clip: only when there is some.
    Value of_clips = Value::array();
    for (const Track& track : project.tracks()) {
        for (const Slot& slot : track.slots) {
            if (slot.empty()) {
                continue;
            }
            const ClipId clip = slot.clip->id;
            for (const ClipAutomation& automation : project.clip_automation(clip)) {
                Value& entry = of_clips.push(Value::object());
                entry.add("clip", id_value(clip));
                if (automation.length) {
                    entry.add("length", tick_value(automation.length));
                }
                add_curve(entry, project, automation.curve);
            }
        }
    }
    if (!of_clips.items().empty()) {
        root.add("clip_automation", std::move(of_clips));
    }
    // And the curves for Clip Modulation (CLM-1), of the clips on the Timeline too.
    Value curves = Value::array();
    const auto add_curves = [&](const auto& holder) {
        if (holder.clip.empty()) {
            return;
        }
        for (const ClipCurve& curve : holder.clip->curves) {
            Value& entry = curves.push(Value::object());
            entry.add("clip", id_value(holder.clip->id));
            entry.add("source", id_value(curve.source));
            if (curve.length) {
                entry.add("length", tick_value(curve.length));
            }
            add_points(entry, *curve.points, false);
        }
    };
    for (const Track& track : project.tracks()) {
        std::ranges::for_each(track.slots, add_curves);
        std::ranges::for_each(track.timeline, add_curves);
        for (const std::vector<TimelineClip>& row : track.takes) {
            std::ranges::for_each(row, add_curves);
        }
    }
    if (!curves.items().empty()) {
        root.add("clip_modulation", std::move(curves));
    }
    // And the controllers of MIDI clips (MID-43).
    Value controllers = Value::array();
    const auto add_controllers = [&](const auto& holder) {
        if (!holder.clip.is_midi()) {
            return;
        }
        for (const ControllerCurve& curve : holder.clip.midi()->controllers) {
            Value& entry = controllers.push(Value::object());
            entry.add("clip", id_value(holder.clip->id));
            switch (curve.controller.kind) {
            case MidiController::Kind::pitch_bend:
                entry.add("controller", Value::string("pitch_bend"));
                break;
            case MidiController::Kind::channel_pressure:
                entry.add("controller", Value::string("pressure"));
                break;
            case MidiController::Kind::control_change:
                entry.add("controller", Value::integer(curve.controller.number));
                break;
            }
            add_points(entry, curve.points(), false);
        }
    };
    for (const Track& track : project.tracks()) {
        std::ranges::for_each(track.slots, add_controllers);
        std::ranges::for_each(track.timeline, add_controllers);
        for (const std::vector<TimelineClip>& row : track.takes) {
            std::ranges::for_each(row, add_controllers);
        }
    }
    if (!controllers.items().empty()) {
        root.add("controllers", std::move(controllers));
    }
    // What is shown in Perform (PRJ-43), one to a line, only when there is something. Main's
    // name no track.
    Value shown = Value::array();
    const auto add_shown = [&](const Track& track) {
        for (const ModulationDestination& destination : track.perform_controls) {
            Value& entry = shown.push(Value::object(true));
            if (track.id != main_track) {
                entry.add("track", id_value(track.id));
            }
            add_destination(entry, project, destination);
        }
    };
    add_shown(project.main());
    std::ranges::for_each(project.tracks(), add_shown);
    if (!shown.items().empty()) {
        root.add("perform_controls", std::move(shown));
    }
    return json::write(root);
}

OpenedProject read_project_document_migrating(std::string_view document,
                                              std::filesystem::path folder,
                                              MediaServices services)
{
    Value root;
    try {
        root = json::parse(document);
    } catch (const json::ParseError& error) {
        throw ProjectFileError(std::string("the document is not valid JSON: ") + error.what());
    }
    std::optional<int> migrated_from;
    Project project =
        detail::ProjectFileAccess::read(root, std::move(folder), std::move(services), migrated_from);
    return OpenedProject{.project = std::move(project), .migrated_from = migrated_from};
}

std::optional<int> older_schema_version(std::string_view document)
{
    Value root;
    try {
        root = json::parse(document);
    } catch (const json::ParseError&) {
        return std::nullopt;
    }
    const Value* version = root.kind() == Value::Kind::object ? root.find("schema_version") : nullptr;
    std::uint64_t number = 0;
    if (version == nullptr || version->kind() != Value::Kind::number ||
        !json::to_unsigned(version->text(), number) ||
        number >= static_cast<std::uint64_t>(current_schema_version())) {
        return std::nullopt;
    }
    return static_cast<int>(number);
}

namespace detail {

SchemaForTests::SchemaForTests(int current, std::vector<Migration> steps)
    : current_(current), steps_(std::move(steps))
{
    if (schema_for_tests != nullptr || current < 1 ||
        steps_.size() != static_cast<std::size_t>(current - 1)) {
        throw std::logic_error("SchemaForTests: one at a time, with a step per version after 1");
    }
    schema_for_tests = this;
}

SchemaForTests::~SchemaForTests()
{
    schema_for_tests = nullptr;
}

} // namespace detail

Project read_project_document(std::string_view document, std::filesystem::path folder,
                              MediaServices services)
{
    return read_project_document_migrating(document, std::move(folder), std::move(services))
        .project;
}

std::vector<DeviceId> plugin_devices(const Project& project)
{
    std::vector<DeviceId> ids;
    const auto add = [&ids](const Track& track) {
        for (const PluginDevice* const plugin : track.devices_of<PluginDevice>()) {
            ids.push_back(plugin->id);
        }
    };
    for (const Track& track : project.tracks()) {
        add(track);
    }
    add(project.main());
    return ids;
}

std::string plugin_state_file_name(DeviceId device, bool in_b)
{
    return std::to_string(static_cast<std::uint64_t>(device)) + (in_b ? "-b.bin" : ".bin");
}

std::vector<PluginStateFile> plugin_state_files(const Project& project)
{
    std::vector<PluginStateFile> files;
    for (const DeviceId device : plugin_devices(project)) {
        const bool in_b = project.track_with(device)->device<PluginDevice>(device)->in_b;
        files.push_back({device, true, plugin_state_file_name(device, in_b)});
        files.push_back({device, false, plugin_state_file_name(device, !in_b)});
    }
    return files;
}

void save_project(const Project& project, const DurableObserver& observer,
                  const PluginStateSource& states)
{
    save_into(project, project.folder(), observer, states);
}

void save_project_as(Project& project, const std::filesystem::path& folder,
                     const DurableObserver& observer, const PluginStateSource& states,
                     const std::set<fs::path>& copied_before)
{
    std::error_code ignored;
    const bool existed = fs::exists(folder);
    if (copied_before.empty()) {
        require_new_folder(folder);
    }
    try {
        make_folders_durably(folder, observer);
        // The media go in first and reach the disk before the document is
        // written, so the folder is a Project only once it is whole (PRJ-10).
        std::set<fs::path> copied;
        std::set<fs::path> media_folders;
        // The files that a clip has loaded. They must be copied, even if a
        // clip that is offline names them too (AUD-50).
        std::set<fs::path> needed;
        for_each_media_file(project.tracks(), [&](const fs::path& file, const auto& sound,
                                                  MediaUse use) {
            if (sound && use == MediaUse::clip) {
                needed.insert(file);
            }
        });
        const auto bring = [&](const fs::path& file) {
            if (file.is_absolute() || !copied.insert(file).second) {
                return;
            }
            const fs::path from = project.folder() / file;
            const fs::path to = folder / file;
            // A clip that is offline keeps its reference whether or not
            // there is anything to copy (AUD-50): a file that is not
            // there, or that cannot be copied, is left, and the clip is
            // still offline in the new folder.
            const bool optional = !needed.contains(file);
            if (optional) {
                std::error_code absent;
                if (!fs::is_regular_file(from, absent)) {
                    return;
                }
            }
            if (copied_before.contains(to)) {
                media_folders.insert(to.parent_path());
                return;
            }
            try {
                make_folders_durably(to.parent_path(), observer);
                media_folders.insert(to.parent_path());
                std::error_code link_error;
                fs::create_hard_link(from, to, link_error);
                if (!link_error) {
                    notify(observer, DurableStep::media_linked, to);
                    return;
                }
                fs::copy_file(from, to);
                // Writable, so that it can be flushed on every platform.
                fs::permissions(to, fs::perms::owner_write, fs::perm_options::add);
                notify(observer, DurableStep::media_copied, to);
                flush_file(to);
                notify(observer, DurableStep::file_flushed, to);
            } catch (const fs::filesystem_error&) {
                if (!optional) {
                    throw;
                }
                // A file that is offline and cannot be copied stays
                // where it is; nothing partial is left in the new folder.
                std::error_code ignored_error;
                fs::remove(to, ignored_error);
            }
        };
        for_each_media_file(project.tracks(), [&bring](const fs::path& file, const auto&,
                                                       MediaUse) { bring(file); });
        for (const fs::path& media_folder : media_folders) {
            flush_folder(media_folder);
            notify(observer, DurableStep::folder_flushed, media_folder);
        }
        save_into(project, folder, observer, states);
    } catch (...) {
        if (existed) {
            for (const auto& entry : fs::directory_iterator(folder, ignored)) {
                fs::remove_all(entry.path(), ignored);
            }
        } else {
            fs::remove_all(folder, ignored);
        }
        throw;
    }
    detail::ProjectFileAccess::move_to(project, folder);
}

OpenedProject open_project_migrating(const std::filesystem::path& folder, MediaServices services)
{
    const fs::path file = folder / project_document_name;
    std::string document;
    try {
        document = read_whole(file);
    } catch (const fs::filesystem_error&) {
        throw ProjectFileError("there is no Project document (" +
                               std::string(project_document_name) + ") in \"" + utf8(folder) +
                               "\"");
    }
    OpenedProject opened = read_project_document_migrating(document, folder, std::move(services));
    skip_ids_with_state(opened.project, folder / "state");
    return opened;
}

void skip_ids_with_state(Project& project, const std::filesystem::path& state_folder)
{
    std::error_code ec;
    for (fs::directory_iterator file(state_folder, ec), end; !ec && file != end;
         file.increment(ec)) {
        const std::string name = utf8(file->path().stem());
        std::uint64_t id = 0;
        const auto [rest, error] = std::from_chars(name.data(), name.data() + name.size(), id);
        // Ids are counted from 1: none gets near the most that a document can hold.
        const std::string_view after(rest, name.data() + name.size());
        if (error == std::errc{} && (after.empty() || after == "-b") && id < (1ULL << 52)) {
            detail::ProjectFileAccess::skip_id(project, id);
        }
    }
}

Project open_project(const std::filesystem::path& folder, MediaServices services)
{
    return open_project_migrating(folder, std::move(services)).project;
}

} // namespace evenflow::engine
