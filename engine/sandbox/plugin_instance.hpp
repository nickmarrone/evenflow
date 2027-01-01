// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// One plugin instance in the Sandbox process, whatever its format (PLG-24). A
// slot (sandbox_main.cpp) owns one and drives it: it keeps the audio thread off
// the plugin while the main thread activates, deactivates or destroys it, so a
// format only says how each of those is done. clap_plugin.cpp and
// vst3_plugin.cpp make them.

#include "main_loop_work.hpp"
#include "plugin_editor.hpp"
#include "sandbox_protocol.hpp"

#include <evenflow/engine/sandbox.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::sandbox {

class PluginInstance {
public:
    PluginInstance() = default;
    PluginInstance(const PluginInstance&) = delete;
    PluginInstance& operator=(const PluginInstance&) = delete;
    // Destroys the plugin, which the slot has deactivated.
    virtual ~PluginInstance() = default;

    // ---- Main thread ----

    // Before it is activated: it does not run in real time (EXP-14), which it is told if its
    // format can say so.
    virtual void run_offline() = 0;
    // Activates it for blocks of up to `max_frames` at `sample_rate`, with
    // processing stopped, and tells it whether it gets a `sidechain`, if it can take one.
    // Throws std::runtime_error.
    virtual void activate(double sample_rate, std::uint32_t max_frames, bool sidechain) = 0;
    // Whether it has an input for a sidechain (SIDE-1). While it is activated.
    [[nodiscard]] virtual bool takes_sidechain() const = 0;
    // Whether a note can have a pitch between two keys (SCL-5).
    [[nodiscard]] virtual bool tunes_notes() const = 0;
    [[nodiscard]] virtual engine::ExpressionWay expression_way() const = 0;
    // Deactivates it, with processing stopped.
    virtual void deactivate() noexcept = 0;
    // Fills `records` with the parameters from `first` on, as many as fit, and
    // returns how many there are in all. Throws std::runtime_error.
    virtual std::uint32_t list_parameters(std::uint32_t first, std::uint32_t& filled,
                                          engine::sandbox_protocol::ParameterRecord* records,
                                          std::size_t capacity) = 0;
    // What the plugin calls its outputs after the first, in its order (PLG-60). While it
    // is activated.
    [[nodiscard]] virtual std::vector<std::string> further_outputs() const = 0;
    // Saves its state into `bytes`; false if it has none. Throws
    // std::runtime_error if it fails or the state is larger than
    // Sandbox::max_state_bytes.
    virtual bool save_state(std::vector<char>& bytes) = 0;
    // Gives it a saved state. Throws std::runtime_error if it refuses it.
    virtual void load_state(const std::vector<char>& bytes) = 0;
    // How late its output is, in frames, as the plugin reports it (LAT-1).
    // While it is activated.
    virtual std::uint32_t latency() = 0;
    // Whether the plugin asked to be activated again since it last was, which
    // is how it changes its latency (LAT-2).
    [[nodiscard]] bool wants_restart() const noexcept
    {
        return restart_requested_.load(std::memory_order_acquire);
    }
    // Runs any work the plugin asked to have done on the main thread.
    virtual void run_callback() { work_.run(); }
    // Whether run_callback() is to be called every few milliseconds.
    [[nodiscard]] bool has_work() const noexcept { return !work_.empty(); }
    // Makes its editor (PLG-30), which goes before the plugin does; null if it has
    // none. One at a time. `owner` is as in WindowSystem::make(). Throws
    // std::runtime_error.
    virtual std::unique_ptr<EditorView> make_editor(WindowSystem& /*system*/,
                                                    std::uint64_t /*owner*/)
    {
        return nullptr;
    }
    // Its editor is gone: a control the user still held is let go.
    void release_parameters()
    {
        collect_edits();
        for (const std::uint32_t parameter : std::vector<std::uint32_t>(held_)) {
            add_edit(engine::PluginEdit::Kind::end, parameter);
        }
    }
    // Adds to `edits` what the plugin did to its parameters since the last call,
    // in order (PLG-22).
    void take_edits(std::vector<engine::PluginEdit>& edits)
    {
        collect_edits();
        edits.insert(edits.end(), edits_.begin(), edits_.end());
        edits_.clear();
    }

    // ---- Audio thread ----

    // Before the first block after activating; false if it refuses.
    virtual bool start_processing() noexcept = 0;
    // Before the main thread deactivates it.
    virtual void stop_processing() noexcept = 0;
    // Before a block, while it processes: has it forget all it heard, as if only
    // silence had come for long.
    virtual void reset() noexcept = 0;
    // Now and then between blocks, also when none come, whether it processes or
    // not.
    virtual void between_blocks() noexcept {}
    // Runs one block from `in` into `out` (two channels each, `frames` long,
    // at most the activated maximum) with `events`; `out` is silent on entry. The outputs
    // after the first go to further_output(). `sidechain` is like `in`, or null for silence.
    // `transport` is what it is told of that, in order, the first at frame 0; it may be empty.
    virtual void process(std::uint32_t frames, float* const in[2], float* const out[2],
                         const float* const* sidechain, const engine::PluginEvent* events,
                         std::uint32_t event_count,
                         std::span<const engine::PluginTransport> transport) noexcept = 0;
    // The notes that ended in the last process(), at most Sandbox::ended_capacity.
    [[nodiscard]] virtual std::span<const engine::EndedNote> ended_notes() const noexcept
    {
        return {};
    }
    // The channels of number `n` of further_outputs(), for left and right, which are the
    // same if it has only one (TRK-4). Null if there is no such output, or no sound in it.
    // process() adds nothing to what is in them, but may leave it as it is.
    struct Channels {
        float* left = nullptr;
        float* right = nullptr;
    };
    [[nodiscard]] virtual Channels further_output(std::size_t n) noexcept = 0;

protected:
    // Audio thread: puts `sidechain`, null for silence, into the `count` channels of the
    // plugin's input for it. A mono one gets both sides, each at half.
    static void fill_sidechain(float* const* channels, std::size_t count,
                               const float* const* sidechain, std::uint32_t frames) noexcept
    {
        for (std::size_t c = 0; c < count; ++c) {
            if (sidechain == nullptr || c > 1) {
                std::fill_n(channels[c], frames, 0.0f);
            } else if (count == 1) {
                for (std::uint32_t n = 0; n < frames; ++n) {
                    channels[0][n] = 0.5f * (sidechain[0][n] + sidechain[1][n]);
                }
            } else {
                std::copy_n(sidechain[c], frames, channels[c]);
            }
        }
    }
    // Audio thread: for a process() that failed.
    void silence_further(std::uint32_t frames) noexcept
    {
        for (std::size_t n = 0; n < engine::Sandbox::further_outputs; ++n) {
            if (const Channels out = further_output(n); out.left != nullptr) {
                std::fill_n(out.left, frames, 0.0f);
                std::fill_n(out.right, frames, 0.0f);
            }
        }
    }
    // Main thread: calls add_edit() for any edits that wait elsewhere.
    virtual void collect_edits() {}
    // Main thread: the plugin did this to one of its parameters.
    void add_edit(engine::PluginEdit::Kind kind, std::uint32_t parameter, double value = 0.0)
    {
        edits_.push_back({.kind = kind, .parameter = parameter, .value = value});
        if (kind == engine::PluginEdit::Kind::begin && !held(parameter)) {
            held_.push_back(parameter);
        } else if (kind == engine::PluginEdit::Kind::end) {
            std::erase(held_, parameter);
        }
    }
    // Main thread: whether the user holds its control in the editor.
    [[nodiscard]] bool held(std::uint32_t parameter) const noexcept
    {
        return std::ranges::find(held_, parameter) != held_.end();
    }
    // Main thread: the timers and files the plugin has asked for.
    [[nodiscard]] MainLoopWork& work() noexcept { return work_; }
    // Any thread: the plugin asks to be activated again.
    void request_restart() noexcept { restart_requested_.store(true, std::memory_order_release); }
    // As it is activated: whatever it asked for until now has happened.
    void restarted() noexcept { restart_requested_.store(false, std::memory_order_release); }

private:
    std::atomic<bool> restart_requested_{false};
    // Main thread.
    std::vector<engine::PluginEdit> edits_;
    std::vector<std::uint32_t> held_;
    MainLoopWork work_;
};

// ---- Shared by the formats ----------------------------------------------------

// Copies `text` into a fixed field, cutting it to fit with its ending 0.
inline void copy_text(char* field, std::size_t capacity, std::string_view text)
{
    if (capacity == 0) {
        return;
    }
    const std::size_t length = std::min(text.size(), capacity - 1);
    if (length != 0) { // an empty view may point nowhere, which memcpy must not get
        std::memcpy(field, text.data(), length);
    }
    field[length] = '\0';
}

// The order to hand `count` events to a plugin in: by time, keeping the given
// order among equal times, with a time past the block taken as its last frame.
// `order` has room for `count`. Allocates nothing.
inline void order_by_time(const engine::PluginEvent* events, std::uint32_t count,
                          std::uint32_t frames, std::uint32_t* order) noexcept
{
    const auto time = [&](std::uint32_t n) { return std::min(events[n].offset, frames - 1); };
    for (std::uint32_t n = 0; n < count; ++n) {
        std::uint32_t at = n;
        while (at > 0 && time(order[at - 1]) > time(n)) {
            order[at] = order[at - 1];
            --at;
        }
        order[at] = n;
    }
}

} // namespace evenflow::sandbox
