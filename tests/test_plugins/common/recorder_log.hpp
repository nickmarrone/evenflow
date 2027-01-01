// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The recorder log (TEST-5): how a test plugin tells a test what it received.
//
// Mechanism. The environment variable EVENFLOW_TEST_PLUGIN_LOG names a text
// file. Every plugin instance created while it is set appends to that file; with
// it unset a plugin records nothing. A file crosses any process boundary with no
// set-up (the host will later run plugins in separate Sandbox processes, which
// inherit the environment), survives the writer crashing, and a test reads it
// back with host/recorder_log_reader.hpp. The path is read when an instance is
// created, so a test can point different instances at different files.
//
// Format. One event per line: the kind, then space-separated key=value fields,
// no quoting (values never hold spaces or '='). Every line starts with
//     <kind> plugin=<plugin id> instance=<n> block=<i> frames=<n>
// where instance counts plugin instances in this process from 0, block is the
// index of the process call (counted from 0) the event arrived in, or -1 outside
// one (CLAP parameter flush, activation), and frames is that call's length.
// Real numbers are written with 17 significant digits, so they read back exactly.
// -1 means "not specified" for ids, ports, channels and keys (CLAP's wildcard).
//
// Kinds and their fields (offset = sample offset within the block):
//     open          format, pid
//     close
//     activate      sample_rate, max_frames
//     offline       told, before an activate, that it does not run in real time
//     deactivate
//     reset         the host had it forget what it heard: CLAP's reset(), or VST3's
//                   setProcessing() off and on again while it stays active
//     note_on       offset note_id port channel key velocity
//     note_tuning   offset note_id cents: after its note_on, if it is tuned   (VST3)
//     note_off      offset note_id port channel key velocity
//     note_choke    offset note_id port channel key              (CLAP)
//     note_expr     offset note_id port channel key expr value   (CLAP, VST3)
//     poly_pressure offset note_id port channel key value        (VST3)
//     midi          offset port status data1 data2               (CLAP)
//     param_value   offset param port channel key note_id value  (CLAP: plain value;
//                                                                 VST3: normalised)
//     param_mod     offset param port channel key note_id amount (CLAP only)
//     editor        what, a, b: what the host did with the plugin's editor, and two
//                   numbers: open (a: its window), title, transient (a: the window it
//                   is to stay above), shown, hidden, size (a wide, b high), file (a
//                   file it watches is ready), close. On block -1 and of
//                   instance -1 always.
//     editor_value  param, value: (VST3, with an editor) its controls now show this
//                   value (normalized). On block -1 and of instance -1 always.
//     process       (only with EVENFLOW_TEST_PLUGIN_LOG_PROCESS set, see below)
//     transport     (only with EVENFLOW_TEST_PLUGIN_LOG_TRANSPORT set) what the plugin is told
//                   of the transport, at the start of each process call and, in CLAP, where it
//                   changes in it: offset playing tempo beats seconds bar_start numerator
//                   denominator loops loop_start loop_end, with places in quarter notes
//     crash         trigger (note or param), mode (abort or null_write); written and
//                   flushed just before the plugin crashes
//
// Process calls. With EVENFLOW_TEST_PLUGIN_LOG_PROCESS set (to anything but empty)
// an instance also writes a `process` line, with no fields of its own, for each
// process call, so a test can count the blocks a plugin was given: none for a
// device that is switched off (TRK-3). Unset, nothing changes.
//
// Slow loads. With EVENFLOW_TEST_PLUGIN_LOAD_DELAY_MS set to a number of
// milliseconds, a CLAP plugin waits that long in its init() call, as a plugin that
// takes long to load does (PLG-13). Like the log path, it is read when an
// instance is created, in the Sandbox process, which inherits the environment
// of the process that started it, so a test sets it before the Sandbox starts.
//
// Ends of notes. With EVENFLOW_TEST_PLUGIN_RELEASE set to a number of frames, a CLAP
// plugin says that a note has ended that long after it was let go, with the block in which
// that is (TEST-8). Unset, it says nothing of it, as many plugins do not.
//
// Edits of its own. With EVENFLOW_TEST_PLUGIN_EDITS set to anything, a plugin does
// to its own parameters what its user would do in its editor (PLG-22), each time
// its Mode parameter changes: see `scripted_edits()` in plugin_spec.hpp. A CLAP
// plugin does it as it hears of the new mode, a VST3 plugin's controller when it
// does.
//
// Editors. With EVENFLOW_TEST_PLUGIN_EDITOR set, a plugin has an editor
// (test_editor.hpp); unset, none. Words in its value say what it does: `edits` (drags
// the Gain control once it is open), `grows` (asks for more room), `closes` (asks to
// be closed), `resizable`, and `floating` (CLAP only: it opens no window in a window
// of the host's, only one of its own, which this one leaves to the imagination).
//
// The writer buffers a block's lines and writes them with one call at
// end_block(), so lines never interleave between instances or processes and the
// file is complete up to the last finished block even if the plugin dies later.
// Writing a file from the audio callback breaks the real-time rules (RT-1) on
// purpose: these plugins exist only for tests.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <string_view>
#include <variant>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace evenflow::test_plugins {

inline constexpr const char* recorder_log_env = "EVENFLOW_TEST_PLUGIN_LOG";
inline constexpr const char* recorder_log_process_env = "EVENFLOW_TEST_PLUGIN_LOG_PROCESS";
inline constexpr const char* recorder_log_transport_env = "EVENFLOW_TEST_PLUGIN_LOG_TRANSPORT";
inline constexpr const char* load_delay_env = "EVENFLOW_TEST_PLUGIN_LOAD_DELAY_MS";
inline constexpr const char* state_padding_env = "EVENFLOW_TEST_PLUGIN_STATE_PADDING";
inline constexpr const char* release_env = "EVENFLOW_TEST_PLUGIN_RELEASE";
inline constexpr const char* edits_env = "EVENFLOW_TEST_PLUGIN_EDITS";
inline constexpr const char* editor_env = "EVENFLOW_TEST_PLUGIN_EDITOR";
// Set to anything: a plugin offers no state extension, as some plugins do not.
inline constexpr const char* no_state_env = "EVENFLOW_TEST_PLUGIN_NO_STATE";
// A folder with presets for the CLAP plugins, which then offer them, and one within themselves.
inline constexpr const char* presets_env = "EVENFLOW_TEST_PLUGIN_PRESETS";

// The value of an environment variable; empty if it is not set.
inline std::string environment(const char* name)
{
#ifdef _WIN32
    char* value = nullptr;
    std::size_t length = 0;
    std::string text;
    if (_dupenv_s(&value, &length, name) == 0 && value != nullptr) {
        text = value;
        std::free(value);
    }
    return text;
#else
    const char* value = std::getenv(name);
    return value != nullptr ? std::string{value} : std::string{};
#endif
}

// How long a plugin takes to load, in milliseconds (EVENFLOW_TEST_PLUGIN_LOAD_DELAY_MS);
// 0 if it is not set or is not a number.
inline std::int64_t load_delay_ms()
{
    const std::string text = environment(load_delay_env);
    if (text.empty()) {
        return 0;
    }
    char* end = nullptr;
    const long long value = std::strtoll(text.c_str(), &end, 10);
    return end != text.c_str() && value > 0 ? static_cast<std::int64_t>(value) : 0;
}

// How many bytes of a fixed pattern a plugin's state carries after its parameter
// values (EVENFLOW_TEST_PLUGIN_STATE_PADDING), so a test can make a state larger
// than a host's chunks; 0 if it is not set or is not a number. A plugin refuses a
// state whose pattern is not whole.
inline std::size_t state_padding()
{
    const std::string text = environment(state_padding_env);
    if (text.empty()) {
        return 0;
    }
    char* end = nullptr;
    const long long value = std::strtoll(text.c_str(), &end, 10);
    return end != text.c_str() && value > 0 ? static_cast<std::size_t>(value) : 0;
}

// The byte at `index` of the state's padding.
inline char state_padding_byte(std::size_t index)
{
    return static_cast<char>((index * 31 + 7) & 0xff);
}

// The log file, opened shared and for appending (recorder_log_file.cpp). Each
// write lands at the end in one step, so lines from instances writing at once
// never overwrite each other: Windows' C library cannot promise that, as its
// append mode seeks to the end and then writes.
struct LogFile;
LogFile* open_log_file(const char* path);           // nullptr if it cannot be opened
void write_log_file(LogFile* file, const char* data, std::size_t size);
void close_log_file(LogFile* file);

class RecorderLog
{
public:
    using Value = std::variant<std::int64_t, double, std::string_view>;
    struct Field
    {
        std::string_view name;
        Value value;
    };

    RecorderLog(std::string_view plugin_id, std::string_view format)
        : plugin_(plugin_id), instance_(next_instance().fetch_add(1)), whole_(true)
    {
        open_file();
        log_process_ = !environment(recorder_log_process_env).empty();
        log_transport_ = !environment(recorder_log_transport_env).empty();
        if (file_ == nullptr) {
            return;
        }
#ifdef _WIN32
        const auto pid = static_cast<std::int64_t>(_getpid());
#else
        const auto pid = static_cast<std::int64_t>(::getpid());
#endif
        event("open", {{"format", format}, {"pid", pid}});
        flush();
    }

    // For a part of a plugin that runs on another thread than the rest, its editor
    // (a log is for one thread). Its lines are those of instance -1, and it has no
    // open and close.
    explicit RecorderLog(std::string_view plugin_id) : plugin_(plugin_id), instance_(-1)
    {
        open_file();
    }

    ~RecorderLog()
    {
        if (file_ != nullptr) {
            if (whole_) {
                event("close", {});
            }
            flush();
            close_log_file(file_);
        }
    }

    RecorderLog(const RecorderLog&) = delete;
    RecorderLog& operator=(const RecorderLog&) = delete;

    bool enabled() const { return file_ != nullptr; }

    // Whether to write down what it is told of the transport.
    bool wants_transport() const { return log_transport_; }

    // Marks the start of one process call of `frames` samples.
    void begin_block(std::uint32_t frames)
    {
        block_ = next_block_++;
        frames_ = frames;
        if (log_process_) {
            event("process", {});
        }
    }

    // Writes out what this block recorded. Call it before the process call returns.
    void end_block()
    {
        flush();
        block_ = -1;
        frames_ = 0;
    }

    // Records one event in the current block (or outside any block).
    void event(std::string_view kind, std::initializer_list<Field> fields)
    {
        if (file_ == nullptr) {
            return;
        }
        pending_ += kind;
        append_text("plugin", plugin_);
        append_integer("instance", instance_);
        append_integer("block", block_);
        append_integer("frames", static_cast<std::int64_t>(frames_));
        for (const Field& field : fields) {
            if (const auto* integer = std::get_if<std::int64_t>(&field.value)) {
                append_integer(field.name, *integer);
            } else if (const auto* real = std::get_if<double>(&field.value)) {
                append_real(field.name, *real);
            } else {
                append_text(field.name, std::get<std::string_view>(field.value));
            }
        }
        pending_ += '\n';
    }

    // Writes buffered lines now. Needed only for events outside a block.
    void flush()
    {
        if (file_ != nullptr && !pending_.empty()) {
            write_log_file(file_, pending_.data(), pending_.size());
            pending_.clear();
        }
    }

private:
    void open_file()
    {
        const std::string path = environment(recorder_log_env);
        if (!path.empty()) {
            file_ = open_log_file(path.c_str());
        }
    }

    static std::atomic<std::int64_t>& next_instance()
    {
        static std::atomic<std::int64_t> counter{0};
        return counter;
    }

    void append_key(std::string_view name)
    {
        pending_ += ' ';
        pending_ += name;
        pending_ += '=';
    }
    void append_text(std::string_view name, std::string_view text)
    {
        append_key(name);
        pending_ += text;
    }
    void append_integer(std::string_view name, std::int64_t number)
    {
        append_key(name);
        pending_ += std::to_string(number);
    }
    void append_real(std::string_view name, double number)
    {
        append_key(name);
        char text[40];
        std::snprintf(text, sizeof text, "%.17g", number);
        pending_ += text;
    }

    std::string plugin_;
    std::int64_t instance_;
    bool whole_ = false;
    LogFile* file_ = nullptr;
    bool log_process_ = false;
    bool log_transport_ = false;
    std::string pending_;
    std::int64_t block_ = -1;
    std::int64_t next_block_ = 0;
    std::uint32_t frames_ = 0;
};

}  // namespace evenflow::test_plugins
