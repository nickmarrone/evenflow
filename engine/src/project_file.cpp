// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/project_file.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/midi_note.hpp>

#include "json.hpp"
#include "path_text.hpp"

#include <array>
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
    const std::u8string text = path.generic_u8string();
    return Value::string(std::string(reinterpret_cast<const char*>(text.data()), text.size()));
}

Value id_value(auto id)
{
    return Value::integer(static_cast<std::uint64_t>(id));
}

Value tick_value(const std::optional<Tick>& tick)
{
    return tick ? Value::integer(static_cast<std::uint64_t>(*tick)) : Value{};
}

Value clip_value(const AudioClip& clip, SceneId scene)
{
    Value value = Value::object();
    value.add("id", id_value(clip.id));
    value.add("scene", id_value(scene));
    value.add("name", Value::string(clip.name));
    value.add("file", path_value(clip.file));
    value.add("start", Value::integer(clip.start));
    value.add("end", clip.end ? Value::integer(*clip.end) : Value{});
    value.add("gain_db", decibels_value(clip.gain_db));
    value.add("declick", Value::boolean(clip.declick));
    value.add("active", Value::boolean(clip.active));
    value.add("colour", colour_value(clip.colour));
    value.add("time_signature",
              clip.time_signature ? time_signature_value(*clip.time_signature) : Value{});
    value.add("launch_quantization",
              clip.launch_quantization ? quantization_value(*clip.launch_quantization) : Value{});
    value.add("stretch", Value::boolean(clip.stretch));
    value.add("stretch_mode", Value::string(clip.stretch_mode == StretchMode::high_quality
                                                ? "high_quality"
                                                : "repitch"));
    value.add("transpose", Value::number(clip.transpose));
    value.add("detune_cents", Value::number(clip.detune_cents));
    value.add("preserve_formants", Value::boolean(clip.preserve_formants));
    value.add("source_tempo", tempo_value(clip.source_tempo));
    // One Anchor to a line (PRJ-3).
    Value& anchors = value.add("anchors", Value::array());
    for (const Anchor& anchor : clip.anchors) {
        Value item = Value::object(true);
        item.add("sample", Value::integer(anchor.sample));
        item.add("tick", Value::integer(static_cast<std::uint64_t>(anchor.tick)));
        anchors.push(std::move(item));
    }
    value.add("start_tick", Value::integer(static_cast<std::uint64_t>(clip.start_tick)));
    value.add("end_tick", tick_value(clip.end_tick));
    value.add("loop", Value::boolean(clip.loop));
    value.add("loop_start", tick_value(clip.loop_start));
    value.add("loop_length", tick_value(clip.loop_length));
    return value;
}

// A MIDI clip: its properties, one key per line, then its notes, one to a
// line (PRJ-3). It keeps no file (MID-2).
Value midi_clip_value(const MidiClip& clip, SceneId scene)
{
    Value value = Value::object();
    value.add("id", id_value(clip.id));
    value.add("scene", id_value(scene));
    value.add("name", Value::string(clip.name));
    value.add("length", Value::integer(static_cast<std::uint64_t>(clip.length)));
    value.add("start", Value::integer(static_cast<std::uint64_t>(clip.start)));
    value.add("end", tick_value(clip.end));
    value.add("loop", Value::boolean(clip.loop));
    value.add("loop_start", tick_value(clip.loop_start));
    value.add("loop_length", tick_value(clip.loop_length));
    value.add("active", Value::boolean(clip.active));
    value.add("colour", colour_value(clip.colour));
    value.add("time_signature",
              clip.time_signature ? time_signature_value(*clip.time_signature) : Value{});
    value.add("launch_quantization",
              clip.launch_quantization ? quantization_value(*clip.launch_quantization) : Value{});
    Value& notes = value.add("notes", Value::array());
    for (const MidiNote& note : clip.notes) {
        Value& item = notes.push(Value::object(true));
        item.add("pitch", Value::integer(note.pitch));
        item.add("start", Value::integer(static_cast<std::uint64_t>(note.start)));
        item.add("length", Value::integer(static_cast<std::uint64_t>(note.length)));
        item.add("velocity", Value::integer(note.velocity));
    }
    return value;
}

void fill_plugin(Value& entry, const PluginDevice& plugin)
{
    entry.add("id", id_value(plugin.id));
    entry.add("format", Value::string(std::string{plugin_format_word(plugin.format)}));
    entry.add("plugin", Value::string(plugin.plugin_id));
    entry.add("name", Value::string(plugin.name));
    // Only when off, so a Project that never switches one off reads and writes
    // as it did before the flag existed (TRK-3).
    if (!plugin.enabled) {
        entry.add("enabled", Value::boolean(false));
    }
}

Value track_value(const Track& track, const std::vector<Scene>& scenes)
{
    Value value = Value::object();
    value.add("id", id_value(track.id));
    value.add("kind", Value::string(track.kind == TrackKind::audio ? "audio" : "midi"));
    value.add("name", Value::string(track.name));
    value.add("colour", colour_value(track.colour));
    Value& mixer = value.add("mixer", Value::object(true));
    mixer.add("volume_db", decibels_value(track.mixer.volume_db));
    mixer.add("pan", Value::number(track.mixer.pan));
    mixer.add("mute", Value::boolean(track.mixer.mute));
    mixer.add("solo", Value::boolean(track.mixer.solo));
    // Written only when there are some, so a Project without them reads and
    // writes as it did before they existed.
    if (!track.cv_level_devices.empty()) {
        Value& levels = value.add("cv_levels", Value::array());
        for (const CvLevelDevice& device : track.cv_level_devices) {
            Value& entry = levels.push(Value::object(true));
            entry.add("id", id_value(device.id));
            entry.add("output", device.output ? Value::string(*device.output) : Value{});
            entry.add("level_volts", Value::number(device.level_volts));
        }
    }
    // The clock output devices (CV-30), likewise only when there are some.
    if (!track.clock_devices.empty()) {
        Value& clocks = value.add("clocks", Value::array());
        for (const ClockDevice& device : track.clock_devices) {
            Value& entry = clocks.push(Value::object(true));
            entry.add("id", id_value(device.id));
            entry.add("output", device.output ? Value::string(*device.output) : Value{});
            entry.add("pulses_per_quarter", Value::integer(device.pulses_per_quarter));
            entry.add("width_mode", Value::string(device.width_mode == ClockWidthMode::percent
                                                      ? "percent"
                                                      : "milliseconds"));
            entry.add("width_percent", Value::number(device.width_percent));
            entry.add("width_ms", Value::number(device.width_ms));
        }
    }
    // The plugins in chain order (TRK-1), likewise only when there are some:
    // a MIDI Track's Instrument, then the effects.
    if (track.instrument) {
        fill_plugin(value.add("instrument", Value::object(true)), *track.instrument);
    }
    // The pitch and gate device takes the Instrument's place (CV-10).
    if (track.pitch_gate) {
        const PitchGateDevice& device = *track.pitch_gate;
        Value& entry = value.add("pitch_gate", Value::object(true));
        entry.add("id", id_value(device.id));
        entry.add("reference_note", Value::integer(device.reference_note));
        entry.add("transpose", Value::number(device.transpose));
        entry.add("fine_tune_cents", Value::number(device.fine_tune_cents));
        entry.add("bend_range", Value::number(device.bend_range));
        entry.add("gate_volts", Value::number(device.gate_volts));
        entry.add("retrigger_ms", Value::number(device.retrigger_ms));
        entry.add("velocity_max_volts", Value::number(device.velocity_max_volts));
        // One entry for each voice, so that more voices change no key.
        Value& voices = entry.add("voices", Value::array(true));
        const auto name = [](const std::optional<std::string>& output) {
            return output ? Value::string(*output) : Value{};
        };
        for (const PitchGateVoiceOutputs& voice : device.voices) {
            Value& item = voices.push(Value::object(true));
            item.add("pitch", name(voice.pitch));
            item.add("gate", name(voice.gate));
            item.add("velocity", name(voice.velocity));
        }
    }
    if (!track.plugin_effects.empty()) {
        Value& effects = value.add("plugin_effects", Value::array());
        for (const PluginDevice& effect : track.plugin_effects) {
            fill_plugin(effects.push(Value::object(true)), effect);
        }
    }
    // A MIDI Track's output, only when it has one (TRK-12).
    if (track.midi_output) {
        Value& output = value.add("midi_output", Value::object(true));
        output.add("port", Value::string(track.midi_output->port));
        output.add("channel", Value::integer(track.midi_output->channel));
    }
    // The track's Modulators (LFO-1), only when it has some.
    if (!track.modulators.empty()) {
        Value& modulators = value.add("modulators", Value::array());
        for (const Lfo& lfo : track.modulators) {
            Value& entry = modulators.push(Value::object(true));
            entry.add("id", id_value(lfo.id));
            entry.add("kind", Value::string("lfo"));
            entry.add("waveform", Value::string("sine"));
            entry.add("rate_hz", Value::number(lfo.rate_hz));
        }
    }
    // Clips name their Scene by id, so moving a Scene changes only the
    // Scenes' order, not every track. The clips of an Audio Track are audio
    // clips and those of a MIDI Track MIDI clips.
    Value& clips = value.add("clips", Value::array());
    for (std::size_t n = 0; n < track.slots.size() && n < scenes.size(); ++n) {
        if (track.slots[n].clip) {
            clips.push(clip_value(*track.slots[n].clip, scenes[n].id));
        }
        if (track.slots[n].midi_clip) {
            clips.push(midi_clip_value(*track.slots[n].midi_clip, scenes[n].id));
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

std::uint64_t whole_number(const Value& object, std::string_view key)
{
    const Value& value = member(object, key);
    std::uint64_t number = 0;
    if (value.kind() != Value::Kind::number || !json::to_unsigned(value.text(), number)) {
        invalid(value, quoted(key) + " must be a whole number");
    }
    return number;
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

const std::vector<Value>& array(const Value& object, std::string_view key)
{
    const Value& value = member(object, key);
    if (value.kind() != Value::Kind::array) {
        invalid(value, quoted(key) + " must be a list in [ ]");
    }
    return value.items();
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
    return detail::path_from_utf8(name);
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

void notify(const DurableObserver& observer, DurableStep step, const fs::path& path)
{
    if (observer) {
        observer(step, path);
    }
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
    for (const DeviceId device : plugin_devices(project)) {
        const fs::path file =
            state_folder / (std::to_string(static_cast<std::uint64_t>(device)) + ".bin");
        if (states.current) {
            if (const std::optional<std::string> state = states.current(device)) {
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
    static std::uint64_t next_id(const Project& project) noexcept { return project.next_id_; }

    static void move_to(Project& project, fs::path folder) { project.folder_ = std::move(folder); }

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
        project.next_id_ = whole_number(root, "next_id");
        Ids ids(project.next_id_);

        const double bpm = number(root, "tempo");
        if (!(bpm >= Tempo::min_hundredths_of_bpm / 100.0 &&
              bpm <= Tempo::max_hundredths_of_bpm / 100.0)) {
            invalid(member(root, "tempo"), "the tempo must be from 20 to 999 BPM");
        }
        project.tempo_ = Tempo::from_bpm(bpm);
        if (member(root, "time_signature").is_null()) {
            invalid(member(root, "time_signature"), "\"time_signature\" must be given");
        }
        project.time_signature_ = *time_signature(root, "time_signature");
        if (member(root, "launch_quantization").is_null()) {
            invalid(member(root, "launch_quantization"), "\"launch_quantization\" must be given");
        }
        project.launch_quantization_ = *quantization(root, "launch_quantization");
        project.main_volume_db_ =
            decibels(member(root, "main"), "volume_db", MixerStrip::max_volume_db);

        for (const Value& scene : array(root, "scenes")) {
            project.scenes_.push_back(Scene{.id = SceneId{ids.take(scene)},
                                            .name = text(scene, "name"),
                                            .colour = colour(scene, "colour")});
        }
        for (const Value& track : array(root, "tracks")) {
            project.tracks_.push_back(read_track(track, project.scenes_, ids));
        }
        if (root.find("modulation") != nullptr) {
            for (const Value& amount : array(root, "modulation")) {
                project.amounts_.push_back(read_amount(amount, project, ids));
            }
        }

        // The audio, once every clip is in its Slot, so clips of one file
        // share it.
        for (Track& track : project.tracks_) {
            for (Slot& slot : track.slots) {
                if (slot.clip) {
                    load(project, *slot.clip);
                }
            }
        }
        return project;
    }

private:
    static Track read_track(const Value& value, const std::vector<Scene>& scenes, Ids& ids)
    {
        Track track;
        track.id = TrackId{ids.take(value)};
        const std::string& kind = text(value, "kind");
        if (kind == "audio") {
            track.kind = TrackKind::audio;
        } else if (kind == "midi") {
            track.kind = TrackKind::midi;
        } else {
            invalid(member(value, "kind"), "a track's kind is \"audio\" or \"midi\"");
        }
        track.name = text(value, "name");
        track.colour = colour(value, "colour");

        const Value& mixer = member(value, "mixer");
        track.mixer.volume_db = decibels(mixer, "volume_db", MixerStrip::max_volume_db);
        track.mixer.pan = number(mixer, "pan");
        if (!(track.mixer.pan >= MixerStrip::min_pan && track.mixer.pan <= MixerStrip::max_pan)) {
            invalid(member(mixer, "pan"), "a pan is from -1 to 1");
        }
        track.mixer.mute = boolean(mixer, "mute");
        track.mixer.solo = boolean(mixer, "solo");

        if (value.find("cv_levels") != nullptr) {
            for (const Value& device : array(value, "cv_levels")) {
                track.cv_level_devices.push_back(read_cv_level_device(device, ids));
            }
        }

        if (value.find("clocks") != nullptr) {
            for (const Value& device : array(value, "clocks")) {
                track.clock_devices.push_back(read_clock_device(device, ids));
            }
        }

        if (value.find("instrument") != nullptr) {
            const Value& instrument = member(value, "instrument");
            if (track.kind != TrackKind::midi) {
                invalid(instrument, "only a MIDI Track has an Instrument");
            }
            track.instrument = read_plugin(instrument, ids);
        }
        if (value.find("pitch_gate") != nullptr) {
            const Value& device = member(value, "pitch_gate");
            if (track.kind != TrackKind::midi) {
                invalid(device, "only a MIDI Track has a pitch and gate device");
            }
            if (track.instrument) {
                invalid(device, "a track has an Instrument or a pitch and gate device, not both");
            }
            track.pitch_gate = read_pitch_gate_device(device, ids);
        }
        if (value.find("plugin_effects") != nullptr) {
            for (const Value& effect : array(value, "plugin_effects")) {
                track.plugin_effects.push_back(read_plugin(effect, ids));
            }
        }

        if (value.find("midi_output") != nullptr) {
            const Value& output = member(value, "midi_output");
            if (!accepts_midi_clips(track.kind)) {
                invalid(output, "only a MIDI Track has a MIDI output");
            }
            MidiOutputTarget target;
            target.port = text(output, "port");
            if (target.port.empty()) {
                invalid(member(output, "port"), "\"port\" must name a MIDI output port");
            }
            const std::uint64_t channel = whole_number(output, "channel");
            if (channel < MidiOutputTarget::min_channel || channel > MidiOutputTarget::max_channel) {
                invalid(member(output, "channel"), "\"channel\" must be from 1 to 16");
            }
            target.channel = static_cast<std::uint8_t>(channel);
            track.midi_output = std::move(target);
        }

        if (value.find("modulators") != nullptr) {
            for (const Value& modulator : array(value, "modulators")) {
                track.modulators.push_back(read_lfo(modulator, ids));
            }
        }

        track.slots.resize(scenes.size());
        for (const Value& clip : array(value, "clips")) {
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
                track.slots[row].midi_clip = read_midi_clip(clip, ids);
            } else {
                track.slots[row].clip = read_clip(clip, ids);
            }
        }
        return track;
    }

    static Lfo read_lfo(const Value& value, Ids& ids)
    {
        Lfo lfo;
        lfo.id = ModulatorId{ids.take(value)};
        if (text(value, "kind") != "lfo") {
            invalid(member(value, "kind"), "a Modulator's kind is \"lfo\"");
        }
        if (text(value, "waveform") != "sine") {
            invalid(member(value, "waveform"), "an LFO's waveform is \"sine\"");
        }
        lfo.rate_hz = number(value, "rate_hz");
        if (!(lfo.rate_hz >= Lfo::min_rate_hz && lfo.rate_hz <= Lfo::max_rate_hz)) {
            invalid(member(value, "rate_hz"), "an LFO's rate is from 0.01 to 400 Hz");
        }
        return lfo;
    }

    static ModulationAmount read_amount(const Value& value, const Project& project, Ids& ids)
    {
        ModulationAmount amount;
        amount.id = AmountId{ids.take(value)};
        amount.source = ModulatorId{whole_number(value, "source")};
        TrackId home{};
        try {
            home = project.lfo_track(amount.source);
        } catch (const std::out_of_range&) {
            invalid(member(value, "source"), "there is no Modulator " +
                                                 std::to_string(whole_number(value, "source")));
        }
        const Value& destination = member(value, "destination");
        if (text(destination, "kind") != "track_volume") {
            invalid(member(destination, "kind"), "a Destination's kind is \"track_volume\"");
        }
        const TrackId track{whole_number(destination, "track")};
        if (track != home) {
            invalid(member(destination, "track"), "an LFO drives Destinations on its own track");
        }
        amount.destination = TrackVolumeDestination{track};
        if (text(value, "mode") != "offset") {
            invalid(member(value, "mode"), "an Amount's mode is \"offset\"");
        }
        amount.strength = number(value, "strength");
        if (!(amount.strength >= ModulationAmount::min_strength &&
              amount.strength <= ModulationAmount::max_strength)) {
            invalid(member(value, "strength"), "an Amount's strength is from -1 to 1");
        }
        return amount;
    }

    static PluginDevice read_plugin(const Value& value, Ids& ids)
    {
        PluginDevice plugin;
        plugin.id = DeviceId{ids.take(value)};
        const auto format = plugin_format_from_word(text(value, "format"));
        if (!format) {
            invalid(member(value, "format"), "a plugin's format is \"clap\" or \"vst3\"");
        }
        plugin.format = *format;
        plugin.plugin_id = text(value, "plugin");
        if (plugin.plugin_id.empty()) {
            invalid(member(value, "plugin"), "\"plugin\" must name a plugin");
        }
        plugin.name = text(value, "name");
        if (value.find("enabled") != nullptr) {
            plugin.enabled = boolean(value, "enabled");
        }
        return plugin;
    }

    // A setting that may be left out, as the document of an earlier version
    // does: the default then. In range, or the document is refused.
    static double setting(const Value& device, std::string_view key, double fallback, double least,
                          double most)
    {
        if (device.find(key) == nullptr) {
            return fallback;
        }
        const double value = number(device, key);
        if (!(value >= least && value <= most)) {
            invalid(member(device, key), quoted(key) + " must be from " + std::to_string(least) +
                                             " to " + std::to_string(most));
        }
        return value;
    }

    static std::optional<std::string> output_name(const Value& voice, std::string_view key)
    {
        if (voice.find(key) == nullptr || voice.find(key)->is_null()) {
            return std::nullopt;
        }
        const std::string& name = text(voice, key);
        if (name.empty()) {
            invalid(member(voice, key), quoted(key) + " must name a CV output, or be null");
        }
        return name;
    }

    static PitchGateDevice read_pitch_gate_device(const Value& value, Ids& ids)
    {
        PitchGateDevice device;
        device.id = DeviceId{ids.take(value)};
        if (value.find("reference_note") != nullptr) {
            const std::uint64_t note = whole_number(value, "reference_note");
            if (note > PitchGateDevice::max_reference_note) {
                invalid(member(value, "reference_note"), "\"reference_note\" must be from 0 to 127");
            }
            device.reference_note = static_cast<std::uint8_t>(note);
        }
        const double transpose = setting(value, "transpose", 0.0, -PitchGateDevice::max_transpose,
                                         PitchGateDevice::max_transpose);
        if (transpose != std::floor(transpose)) {
            invalid(member(value, "transpose"), "\"transpose\" must be a whole number of semitones");
        }
        device.transpose = static_cast<int>(transpose);
        device.fine_tune_cents = setting(value, "fine_tune_cents", 0.0,
                                         -PitchGateDevice::max_fine_tune_cents,
                                         PitchGateDevice::max_fine_tune_cents);
        device.bend_range = setting(value, "bend_range", PitchGateDevice::default_bend_range, 0.0,
                                    PitchGateDevice::max_bend_range);
        device.gate_volts = setting(value, "gate_volts", PitchGateDevice::default_gate_volts,
                                    PitchGateDevice::min_gate_volts,
                                    PitchGateDevice::max_gate_volts);
        device.retrigger_ms = setting(value, "retrigger_ms", PitchGateDevice::default_retrigger_ms,
                                      0.0, PitchGateDevice::max_retrigger_ms);
        device.velocity_max_volts = setting(
            value, "velocity_max_volts", PitchGateDevice::default_velocity_max_volts,
            PitchGateDevice::min_velocity_max_volts, PitchGateDevice::max_velocity_max_volts);
        if (value.find("voices") != nullptr) {
            const std::vector<Value>& voices = array(value, "voices");
            if (voices.empty() || voices.size() > PitchGateDevice::max_voices) {
                invalid(member(value, "voices"),
                        "\"voices\" must list " + std::to_string(PitchGateDevice::max_voices)
                            + " voice(s)");
            }
            device.voices.clear();
            for (const Value& voice : voices) {
                device.voices.push_back({.pitch = output_name(voice, "pitch"),
                                         .gate = output_name(voice, "gate"),
                                         .velocity = output_name(voice, "velocity")});
            }
        }
        return device;
    }

    static ClockDevice read_clock_device(const Value& value, Ids& ids)
    {
        ClockDevice device;
        device.id = DeviceId{ids.take(value)};
        if (value.find("output") != nullptr && !member(value, "output").is_null()) {
            device.output = text(value, "output");
            if (device.output->empty()) {
                invalid(member(value, "output"), "\"output\" must name a CV output, or be null");
            }
        }
        if (value.find("pulses_per_quarter") != nullptr) {
            const std::uint64_t rate = whole_number(value, "pulses_per_quarter");
            if (rate > 255 || !ClockDevice::is_rate(static_cast<int>(rate))) {
                invalid(member(value, "pulses_per_quarter"),
                        "\"pulses_per_quarter\" must be 1, 2, 4, 8, 12, 24 or 48");
            }
            device.pulses_per_quarter = static_cast<std::uint8_t>(rate);
        }
        if (value.find("width_mode") != nullptr) {
            const std::string& mode = text(value, "width_mode");
            if (mode == "milliseconds") {
                device.width_mode = ClockWidthMode::milliseconds;
            } else if (mode != "percent") {
                invalid(member(value, "width_mode"),
                        "\"width_mode\" must be \"percent\" or \"milliseconds\"");
            }
        }
        device.width_percent = setting(value, "width_percent", ClockDevice::default_width_percent,
                                       ClockDevice::min_width_percent,
                                       ClockDevice::max_width_percent);
        device.width_ms = setting(value, "width_ms", ClockDevice::default_width_ms,
                                  ClockDevice::min_width_ms, ClockDevice::max_width_ms);
        return device;
    }

    static CvLevelDevice read_cv_level_device(const Value& value, Ids& ids)
    {
        CvLevelDevice device;
        device.id = DeviceId{ids.take(value)};
        const Value& output = member(value, "output");
        if (!output.is_null()) {
            device.output = text(value, "output");
            if (device.output->empty()) {
                invalid(output, "\"output\" must name a CV output, or be null");
            }
        }
        device.level_volts = number(value, "level_volts");
        if (!std::isfinite(device.level_volts)) {
            invalid(member(value, "level_volts"), "\"level_volts\" must be a finite number");
        }
        return device;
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
        clip.active = boolean(value, "active");
        clip.colour = colour(value, "colour");
        clip.time_signature = time_signature(value, "time_signature");
        clip.launch_quantization = quantization(value, "launch_quantization");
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
            const MidiNote note{.pitch = static_cast<std::uint8_t>(pitch),
                                .start = tick(item, "start"),
                                .length = tick(item, "length"),
                                .velocity = static_cast<std::uint8_t>(velocity)};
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
        clip.active = boolean(value, "active");
        clip.colour = colour(value, "colour");
        clip.time_signature = time_signature(value, "time_signature");
        clip.launch_quantization = quantization(value, "launch_quantization");
        clip.stretch = boolean(value, "stretch");
        if (const std::string mode = text(value, "stretch_mode"); mode == "repitch") {
            clip.stretch_mode = StretchMode::repitch;
        } else if (mode == "high_quality") {
            clip.stretch_mode = StretchMode::high_quality;
        } else {
            invalid(member(value, "stretch_mode"),
                    "\"stretch_mode\" must be \"repitch\" or \"high_quality\"");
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
        if (value.find("preserve_formants") != nullptr) {
            clip.preserve_formants = boolean(value, "preserve_formants");
        }
        const double bpm = number(value, "source_tempo");
        if (!(bpm >= Tempo::min_hundredths_of_bpm / 100.0 &&
              bpm <= Tempo::max_hundredths_of_bpm / 100.0)) {
            invalid(member(value, "source_tempo"), "the source tempo must be from 20 to 999 BPM");
        }
        clip.source_tempo = Tempo::from_bpm(bpm);
        for (const Value& anchor : array(value, "anchors")) {
            const Anchor read{.sample = static_cast<std::size_t>(whole_number(anchor, "sample")),
                              .tick = tick(anchor, "tick")};
            if (!clip.anchors.empty() && (read.sample <= clip.anchors.back().sample ||
                                          read.tick <= clip.anchors.back().tick)) {
                invalid(anchor, "Anchors must follow each other in the file and in the clip");
            }
            clip.anchors.push_back(read);
        }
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
        return clip;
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
    root.add("launch_quantization", quantization_value(project.launch_quantization()));
    Value& main = root.add("main", Value::object(true));
    main.add("volume_db", decibels_value(project.main_volume_db()));
    Value& scenes = root.add("scenes", Value::array());
    for (const Scene& scene : project.scenes()) {
        Value& value = scenes.push(Value::object(true));
        value.add("id", id_value(scene.id));
        value.add("name", Value::string(scene.name));
        value.add("colour", colour_value(scene.colour));
    }
    Value& tracks = root.add("tracks", Value::array());
    for (const Track& track : project.tracks()) {
        tracks.push(track_value(track, project.scenes()));
    }
    // The Amounts (ADR 0010), one to a line, only when there are some.
    if (!project.amounts().empty()) {
        Value& modulation = root.add("modulation", Value::array());
        for (const ModulationAmount& amount : project.amounts()) {
            Value& entry = modulation.push(Value::object(true));
            entry.add("id", id_value(amount.id));
            entry.add("source", id_value(amount.source));
            Value& destination = entry.add("destination", Value::object(true));
            const auto& volume = std::get<TrackVolumeDestination>(amount.destination);
            destination.add("kind", Value::string("track_volume"));
            destination.add("track", id_value(volume.track));
            entry.add("mode", Value::string("offset"));
            entry.add("strength", Value::number(amount.strength));
        }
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
    for (const Track& track : project.tracks()) {
        if (track.instrument) {
            ids.push_back(track.instrument->id);
        }
        for (const PluginDevice& device : track.plugin_effects) {
            ids.push_back(device.id);
        }
    }
    return ids;
}

void save_project(const Project& project, const DurableObserver& observer,
                  const PluginStateSource& states)
{
    save_into(project, project.folder(), observer, states);
}

void save_project_as(Project& project, const std::filesystem::path& folder,
                     const DurableObserver& observer, const PluginStateSource& states)
{
    std::error_code ignored;
    const bool existed = fs::exists(folder);
    if (existed && !(fs::is_directory(folder) && fs::is_empty(folder))) {
        throw fs::filesystem_error("a new Project needs a new or empty folder", folder,
                                   std::make_error_code(std::errc::directory_not_empty));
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
        for (const Track& track : project.tracks()) {
            for (const Slot& slot : track.slots) {
                if (slot.clip && !slot.clip->offline()) {
                    needed.insert(slot.clip->file);
                }
            }
        }
        for (const Track& track : project.tracks()) {
            for (const Slot& slot : track.slots) {
                if (!slot.clip || slot.clip->file.is_absolute() ||
                    !copied.insert(slot.clip->file).second) {
                    continue;
                }
                const fs::path from = project.folder() / slot.clip->file;
                const fs::path to = folder / slot.clip->file;
                // A clip that is offline keeps its reference whether or not
                // there is anything to copy (AUD-50): a file that is not
                // there, or that cannot be copied, is left, and the clip is
                // still offline in the new folder.
                const bool optional = !needed.contains(slot.clip->file);
                if (optional) {
                    std::error_code absent;
                    if (!fs::is_regular_file(from, absent)) {
                        continue;
                    }
                }
                try {
                    make_folders_durably(to.parent_path(), observer);
                    media_folders.insert(to.parent_path());
                    std::error_code link_error;
                    fs::create_hard_link(from, to, link_error);
                    if (!link_error) {
                        notify(observer, DurableStep::media_linked, to);
                        continue;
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
            }
        }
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
    return read_project_document_migrating(document, folder, std::move(services));
}

Project open_project(const std::filesystem::path& folder, MediaServices services)
{
    return open_project_migrating(folder, std::move(services)).project;
}

} // namespace evenflow::engine
