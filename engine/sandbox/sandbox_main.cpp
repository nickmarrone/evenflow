// SPDX-License-Identifier: AGPL-3.0-or-later

// The Sandbox process (ADR 0005, ADR 0014, PLG-11): runs plugins for the
// engine, so a plugin that crashes takes down only this process.
//
//     evenflow-sandbox <shared memory name> <engine process id>
//
// It hosts CLAP plugins (clap_plugin.cpp) and VST3 plugins (vst3_plugin.cpp),
// each behind a PluginInstance (plugin_instance.hpp). Its main thread serves
// the engine's control requests (load, activate, unload, quit), runs the
// plugins' main-thread callbacks, and ends the process when the engine has
// gone. It also runs the plugins' editors, each in a window of its own
// (plugin_editor.hpp, PLG-30), and so every event of theirs. Its audio thread
// serves blocks: for each, it runs the slots the engine named, in order, from and
// into the shared memory (sandbox_protocol.hpp).
//
// The audio thread waits for the engine with a bounded wait, so it also comes
// round between blocks to stop processing a plugin the main thread wants to
// deactivate: both formats want processing started and stopped on the audio
// thread and activation on the main thread, with processing stopped. A plugin being changed plays silence meanwhile.

#include "clap_plugin.hpp"
#include "editor_window.hpp"
#include "finite.hpp"
#include "plugin_editor.hpp"
#include "plugin_instance.hpp"
#include "sandbox_protocol.hpp"
#include "vst3_plugin.hpp"

#include <evenflow/engine/ipc.hpp>
#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/realtime_priority.hpp>
#include <evenflow/engine/sandbox.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <crtdbg.h>
#include <windows.h>
#else
#include <sys/resource.h>
#endif
#ifdef __linux__
#include <sys/prctl.h>
#endif

#if defined(__has_feature)
#if __has_feature(realtime_sanitizer)
#include <sanitizer/rtsan_interface.h>
#define EVENFLOW_SANDBOX_RTSAN 1
#endif
#endif

namespace fs = std::filesystem;
using namespace evenflow::engine;
namespace protocol = evenflow::engine::sandbox_protocol;
namespace sandbox = evenflow::sandbox;
using namespace std::chrono_literals;

namespace {

// Exit codes; the engine only cares whether the process runs.
constexpr int exit_ok = 0;
constexpr int exit_usage = 2;
constexpr int exit_bad_memory = 3;

// How often each thread comes round when nothing wakes it.
constexpr auto control_poll = 100ms;
// The main thread while there are editors, or plugins with timers.
constexpr auto editor_poll = 5ms;
constexpr auto audio_poll = 20ms;
// How long the main thread waits for the audio thread to let go of a plugin.
constexpr auto pause_timeout = 2s;

// ---- One slot -------------------------------------------------------------------

// A slot and the plugin in it, of whatever format. It keeps the audio thread
// off the plugin while the main thread activates, deactivates or destroys it,
// and holds a state being saved or loaded in pieces.
class Instance {
public:
    Instance() = default;
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;

    // ---- Main thread ----

    [[nodiscard]] bool loaded() const noexcept { return plugin_ != nullptr; }

    // Activates `plugin` and takes it into this slot. Throws std::runtime_error.
    void load(std::unique_ptr<sandbox::PluginInstance> plugin, double sample_rate,
              std::uint32_t max_frames, bool sidechain, bool offline)
    {
        if (offline) {
            plugin->run_offline();
        }
        plugin->activate(sample_rate, max_frames, sidechain);
        sidechain_ = sidechain;
        active_ = true;
        sample_rate_ = sample_rate;
        max_frames_ = max_frames;
        broken_ = false;
        missed_.clear();
        missed_.reserve(Sandbox::event_capacity);
        plugin_ = std::move(plugin);
        ready_.store(true, std::memory_order_release);
    }

    // Activates it again with another rate or block size, or with or without a sidechain.
    // Throws.
    void reactivate(double sample_rate, std::uint32_t max_frames, bool sidechain)
    {
        if (!pause()) {
            throw std::runtime_error("the plugin did not stop processing");
        }
        if (active_) {
            plugin_->deactivate();
            active_ = false;
        }
        try {
            plugin_->activate(sample_rate, max_frames, sidechain);
        } catch (...) {
            ready_.store(false, std::memory_order_release); // it stays silent
            resume();
            throw;
        }
        active_ = true;
        sidechain_ = sidechain;
        sample_rate_ = sample_rate;
        max_frames_ = max_frames;
        ready_.store(true, std::memory_order_release);
        resume();
    }

    // Activates it again if the plugin asked for that (LAT-2). Returns whether
    // it did. A plugin that then fails to activate stays silent.
    bool restart_if_asked() noexcept
    {
        if (plugin_ == nullptr || !active_ || !plugin_->wants_restart()) {
            return false;
        }
        try {
            reactivate(sample_rate_, max_frames_, sidechain_);
        } catch (const std::exception&) {
        }
        return true;
    }

    [[nodiscard]] bool takes_sidechain() const { return plugin_->takes_sidechain(); }
    [[nodiscard]] bool tunes_notes() const { return plugin_->tunes_notes(); }
    [[nodiscard]] evenflow::engine::ExpressionWay expression_way() const { return plugin_->expression_way(); }

    // What the plugin reports (LAT-1); 0 if there is none, or none active.
    [[nodiscard]] std::uint32_t latency() { return active_ ? plugin_->latency() : 0; }

    // Deactivates and destroys it. False if the audio thread would not let go
    // of it (a plugin stuck in its process call), which leaves it in place.
    bool unload()
    {
        if (plugin_ == nullptr) {
            return true;
        }
        close_editor();
        ready_.store(false, std::memory_order_release);
        if (!pause()) {
            return false;
        }
        if (active_) {
            plugin_->deactivate();
            active_ = false;
        }
        plugin_.reset();
        resume();
        return true;
    }

    std::uint32_t list_parameters(std::uint32_t first, std::uint32_t& filled,
                                  protocol::ParameterRecord* records, std::size_t capacity)
    {
        return plugin_->list_parameters(first, filled, records, capacity);
    }

    // What it calls its outputs after the first (PLG-60), as many as `names` takes.
    std::uint32_t list_outputs(char (*names)[protocol::parameter_text_capacity],
                               std::size_t capacity)
    {
        const std::vector<std::string> all = plugin_->further_outputs();
        const std::size_t count = std::min(all.size(), capacity);
        for (std::size_t n = 0; n < count; ++n) {
            sandbox::copy_text(names[n], sizeof names[n], all[n]);
        }
        return static_cast<std::uint32_t>(count);
    }

    // The plugin's state, in pieces (PRJ-13). The piece at `offset` goes to
    // `piece` (up to `capacity` bytes, `count` of them). The first piece,
    // offset 0, makes the plugin save and keeps what it wrote for the rest.
    // False if the plugin has no state to save. Throws std::runtime_error.
    bool save_state_piece(std::uint64_t offset, std::uint64_t& total, std::uint32_t& count,
                          char* piece, std::size_t capacity)
    {
        count = 0;
        if (offset == 0) {
            state_.clear();
            bool saved = false;
            try {
                saved = plugin_->save_state(state_);
            } catch (...) {
                state_.clear();
                throw;
            }
            if (!saved) {
                state_.clear();
                return false;
            }
            state_total_ = state_.size();
        } else if (offset > state_total_ || state_.size() != state_total_) {
            throw std::runtime_error("no saved state to continue from");
        }
        total = state_total_;
        count = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(capacity, state_total_ - offset));
        if (count != 0) { // an empty state has no data pointer to copy from
            std::memcpy(piece, state_.data() + offset, count);
        }
        if (offset + count >= state_total_) {
            std::vector<char>().swap(state_); // the last piece: let go of it
            state_total_ = 0;
        }
        return true;
    }

    // Takes the piece at `offset` of a state of `total` bytes; once all of it
    // is here, gives it to the plugin. Throws std::runtime_error, also if the
    // plugin refuses it.
    void load_state_piece(std::uint64_t offset, std::uint64_t total, const char* piece,
                          std::uint32_t count)
    {
        if (total > Sandbox::max_state_bytes) {
            throw std::runtime_error("the plugin's state is too large");
        }
        if (offset == 0) {
            std::vector<char>().swap(state_);
            state_.reserve(static_cast<std::size_t>(total));
        } else if (offset != state_.size()) {
            throw std::runtime_error("the pieces of the plugin's state came out of order");
        }
        state_.insert(state_.end(), piece, piece + count);
        if (state_.size() < total) {
            return;
        }
        std::vector<char> whole;
        whole.swap(state_);
        plugin_->load_state(whole);
    }

    // Opens the plugin's editor (PLG-30) and shows it; one that is open comes to the
    // front. Throws std::runtime_error, also if the plugin has none.
    void open_editor(sandbox::WindowSystem& system, const std::string& title, std::uint64_t owner)
    {
        if (editor_ != nullptr) {
            editor_->set_title(title);
        } else {
            std::unique_ptr<sandbox::EditorView> view = plugin_->make_editor(system, owner);
            if (view == nullptr) {
                throw std::runtime_error("the plugin has no editor of its own");
            }
            editor_ = std::make_unique<sandbox::PluginEditor>(system, std::move(view), title, owner);
        }
        editor_->show();
    }

    void close_editor()
    {
        if (editor_ != nullptr) {
            editor_.reset();
            plugin_->release_parameters();
        }
    }

    // Its editor, or null.
    [[nodiscard]] sandbox::PluginEditor* editor() const noexcept { return editor_.get(); }

    // Whether the main thread is to come round often.
    [[nodiscard]] bool has_work() const noexcept
    {
        return editor_ != nullptr || (plugin_ != nullptr && plugin_->has_work());
    }

    // Runs the plugin's main-thread work if it asked for any.
    void run_callback()
    {
        if (plugin_ != nullptr) {
            plugin_->run_callback();
        }
    }

    // Adds what the plugin did to its parameters (PLG-22) to `edits`.
    void take_edits(std::vector<PluginEdit>& edits)
    {
        if (plugin_ != nullptr) {
            plugin_->take_edits(edits);
        }
    }

    // ---- Audio thread ----

    // Between blocks: lets go of the plugin if the main thread asked.
    void service() noexcept
    {
        if (pause_requested_.load(std::memory_order_acquire)) {
            if (paused_.load(std::memory_order_relaxed)) {
                return;
            }
            if (processing_) {
                plugin_->stop_processing();
                processing_ = false;
            }
            paused_.store(true, std::memory_order_release);
        } else if (ready_.load(std::memory_order_acquire)) {
            plugin_->between_blocks();
        }
    }

    // As the audio thread ends: stops processing for good, so the main thread
    // can unload the plugin without waiting for it.
    void release() noexcept
    {
        pause_requested_.store(true, std::memory_order_release);
        if (processing_) {
            plugin_->stop_processing();
            processing_ = false;
        }
        paused_.store(true, std::memory_order_release);
    }

    // Runs one block from `in` into `out` (two channels each, `frames` long)
    // with `events`, or writes silence if the plugin is not ready. With `reset`, the
    // plugin first forgets what it heard. If what it puts out is not finite, the block
    // is silent and the plugin is reset (SIG-5); returns whether that is so and was
    // not in the block before. The outputs after the first that `wanted` has a bit for go
    // to `further`, one after the other, and are silent when `out` is. `sidechain` is like
    // `in`, or null for none.
    bool process(std::uint32_t frames, float* const in[2], float* const out[2],
                 const float* const* sidechain, const PluginEvent* events,
                 std::uint32_t event_count,
                 std::span<const PluginTransport> transport, bool reset,
                 std::uint32_t wanted,
                 protocol::FurtherOutput* further) noexcept
    {
        const auto silence = [&]() noexcept {
            std::fill_n(out[0], frames, 0.0f);
            std::fill_n(out[1], frames, 0.0f);
            for (int n = 0; n < std::popcount(wanted); ++n) {
                std::fill_n(further[n].channels[0], frames, 0.0f);
                std::fill_n(further[n].channels[1], frames, 0.0f);
            }
        };
        silence();
        ran_ = false;
        if (!ready_.load(std::memory_order_acquire)) {
            return false;
        }
        if (pause_requested_.load(std::memory_order_acquire)) {
            miss(events, event_count); // activated again, it is as good as reset
            return false;
        }
        if (frames == 0 || frames > max_frames_) {
            return false;
        }
        if (!processing_) {
            if (!plugin_->start_processing()) {
                return false;
            }
            processing_ = true;
        } else if (reset) {
            plugin_->reset();
        }
        // So that what the plugin leaves alone is silent.
        for_wanted(wanted, [&](sandbox::PluginInstance::Channels from, std::size_t) noexcept {
            std::fill_n(from.left, frames, 0.0f);
            std::fill_n(from.right, frames, 0.0f);
        });
        if (!missed_.empty()) {
            // What it missed comes first, at the start of the block.
            const auto room = static_cast<std::uint32_t>(Sandbox::event_capacity - missed_.size());
            missed_.insert(missed_.end(), events, events + std::min(event_count, room));
            plugin_->process(frames, in, out, sidechain, missed_.data(),
                             static_cast<std::uint32_t>(missed_.size()), transport);
            missed_.clear();
        } else {
            plugin_->process(frames, in, out, sidechain, events, event_count, transport);
        }
        ran_ = true;
        const bool was_broken = broken_;
        broken_ = !all_finite(out[0], frames) || !all_finite(out[1], frames);
        for_wanted(wanted, [&](sandbox::PluginInstance::Channels from, std::size_t n) noexcept {
            std::copy_n(from.left, frames, further[n].channels[0]);
            std::copy_n(from.right, frames, further[n].channels[1]);
            broken_ = broken_ || !all_finite(from.left, frames) || !all_finite(from.right, frames);
        });
        if (broken_) {
            silence();
            plugin_->reset();
        }
        return broken_ && !was_broken;
    }

    // The notes that ended in that block.
    [[nodiscard]] std::span<const EndedNote> ended_notes() const noexcept
    {
        return ran_ ? plugin_->ended_notes() : std::span<const EndedNote>{};
    }

private:
    // Calls `body` with each of the plugin's outputs after the first that `wanted` has a bit
    // for, and which of those it is.
    template <class Body>
    void for_wanted(std::uint32_t wanted, Body&& body) noexcept
    {
        std::size_t place = 0;
        for (std::size_t n = 0; n < Sandbox::further_outputs; ++n) {
            if ((wanted >> n & 1u) == 0) {
                continue;
            }
            if (const sandbox::PluginInstance::Channels from = plugin_->further_output(n);
                from.left != nullptr) {
                body(from, place);
            }
            ++place;
        }
    }

    // Keeps the events of a block the plugin cannot play because it is being
    // activated again, so that no note hangs and no parameter keeps an old
    // value: every note, and the last value of each parameter.
    void miss(const PluginEvent* events, std::uint32_t count) noexcept
    {
        for (std::uint32_t n = 0; n < count; ++n) {
            PluginEvent event = events[n];
            event.offset = 0;
            const bool is_value = event.kind == PluginEvent::Kind::param_value ||
                                  event.kind == PluginEvent::Kind::param_mod;
            const auto same = [&](const PluginEvent& other) {
                return other.kind == event.kind && other.id == event.id &&
                       other.note_id == event.note_id && other.port == event.port &&
                       other.channel == event.channel && other.key == event.key;
            };
            const auto found = is_value ? std::find_if(missed_.begin(), missed_.end(), same)
                                        : missed_.end();
            if (found != missed_.end()) {
                *found = event;
            } else if (missed_.size() < Sandbox::event_capacity) {
                missed_.push_back(event); // there is room: nothing is allocated
            }
        }
    }

    // Asks the audio thread to stop processing the plugin and waits until it
    // has: it comes round between blocks, at least every audio_poll.
    bool pause()
    {
        pause_requested_.store(true, std::memory_order_release);
        const auto deadline = std::chrono::steady_clock::now() + pause_timeout;
        while (!paused_.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() >= deadline) {
                return false;
            }
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }

    void resume()
    {
        // In this order, so the audio thread never takes the old answer for
        // a new request.
        pause_requested_.store(false, std::memory_order_release);
        paused_.store(false, std::memory_order_release);
    }

    std::unique_ptr<sandbox::PluginInstance> plugin_;
    std::unique_ptr<sandbox::PluginEditor> editor_; // main thread; goes before the plugin
    std::atomic<bool> ready_{false};
    std::atomic<bool> pause_requested_{false};
    std::atomic<bool> paused_{false};
    bool active_ = false;      // main thread
    bool processing_ = false;  // audio thread
    bool sidechain_ = false;   // main thread: it is activated with its sidechain input
    bool broken_ = false;
    bool ran_ = false; // the plugin, in the last block      // audio thread: its last block was not finite
    double sample_rate_ = 0.0;
    std::uint32_t max_frames_ = 0;
    // Audio thread while the plugin is ready: see miss().
    std::vector<PluginEvent> missed_;
    // The state being saved or loaded in pieces (main thread).
    std::vector<char> state_;
    std::uint64_t state_total_ = 0;
};

// ---- Edits ---------------------------------------------------------------------

// Hands what plugins do to their own parameters to the engine (PLG-22), in
// order. What the ring has no room for waits here. Main thread.
class EditSender {
public:
    explicit EditSender(Sandbox::Shared& shared) : shared_(shared) {}

    // The next plugin in `slot` is the engine's load number `load`.
    void begin_load(std::uint32_t slot, std::uint32_t load)
    {
        loads_[slot] = load;
        std::erase_if(waiting_, [slot](const protocol::EditRecord& each) { return each.slot == slot; });
    }

    // Takes what the plugin of `instance` did.
    void take(Instance& instance, std::uint32_t slot)
    {
        taken_.clear();
        instance.take_edits(taken_);
        for (const PluginEdit& edit : taken_) {
            add({.slot = slot, .load = loads_[slot], .edit = edit});
        }
    }

    // Sends as much as there is room for.
    void send()
    {
        if (waiting_.empty()) {
            return;
        }
        std::uint32_t written = shared_.edits_written.load(std::memory_order_relaxed);
        const std::uint32_t read = shared_.edits_read.load(std::memory_order_acquire);
        const std::uint32_t waits = std::min(written - read, protocol::edit_capacity);
        const std::size_t count =
            std::min<std::size_t>(protocol::edit_capacity - waits, waiting_.size());
        for (std::size_t n = 0; n < count; ++n, ++written) {
            shared_.edits[written % protocol::edit_capacity] = waiting_[n];
        }
        shared_.edits_written.store(written, std::memory_order_release);
        waiting_.erase(waiting_.begin(), waiting_.begin() + static_cast<std::ptrdiff_t>(count));
    }

private:
    // So many wait only while the engine takes none. From there on, the last
    // value of each parameter is all that is kept.
    static constexpr std::size_t enough = 4 * protocol::edit_capacity;

    void add(const protocol::EditRecord& record)
    {
        if (waiting_.size() >= enough) {
            if (record.edit.kind == PluginEdit::Kind::begin
                || record.edit.kind == PluginEdit::Kind::end) {
                return;
            }
            std::erase_if(waiting_, [&](const protocol::EditRecord& each) {
                return each.slot == record.slot && each.edit.parameter == record.edit.parameter
                       && (each.edit.kind == PluginEdit::Kind::value
                           || each.edit.kind == PluginEdit::Kind::reported);
            });
        }
        waiting_.push_back(record);
    }

    Sandbox::Shared& shared_;
    std::array<std::uint32_t, Sandbox::slot_capacity> loads_{};
    std::vector<protocol::EditRecord> waiting_;
    std::vector<PluginEdit> taken_;
};

// ---- The process ----------------------------------------------------------------

// The slot whose plugin runs in a block on this thread now.
thread_local constinit std::uint32_t slot_on_thread = protocol::crashed_elsewhere;

class SandboxProcess {
public:
    SandboxProcess(Sandbox::Shared& shared, const std::string& name, const ipc::ParentWatch& parent)
        : shared_(shared),
          parent_(parent),
          control_request_(ipc::CrossProcessSignal::open(
              shared.control_request, protocol::signal_name(name, "control-request"))),
          control_reply_(ipc::CrossProcessSignal::open(
              shared.control_reply, protocol::signal_name(name, "control-reply"))),
          block_request_(ipc::CrossProcessSignal::open(
              shared.block_request, protocol::signal_name(name, "block-request"))),
          block_done_(ipc::CrossProcessSignal::open(shared.block_done_signal,
                                                    protocol::signal_name(name, "block-done")))
    {
        for (auto& instance : instances_) {
            instance = std::make_unique<Instance>();
        }
    }

    // Serves requests until told to quit or the engine has gone.
    void run()
    {
        std::thread audio([this] { serve_blocks(); });
        do {
            const bool often = std::ranges::any_of(
                instances_, [](const auto& instance) { return instance->has_work(); });
            (void)control_request_.wait_for(often ? editor_poll : control_poll);
            may_nest_ = true;
            windows_->pump();
            may_nest_ = false;
        } while (turn(false));
        stop_.store(true, std::memory_order_release);
        audio.join();
        for (auto& instance : instances_) {
            (void)instance->unload();
        }
    }

private:
    // One round of the main thread's work; false once it is time to end. A `nested`
    // one comes from inside an editor that handles events by itself, for an open menu
    // say. What would pull that editor or its plugin from under it then waits.
    bool turn(bool nested)
    {
        if (!parent_.alive()) {
            return false;
        }
        for (std::uint32_t slot = 0; slot < Sandbox::slot_capacity; ++slot) {
            may_nest_ = !nested;
            instances_[slot]->run_callback();
            may_nest_ = false;
            if (!nested) {
                follow_latency(slot);
            }
            follow_editor(slot, nested);
            edits_.take(*instances_[slot], slot);
        }
        const std::uint64_t id = shared_.request_id.load(std::memory_order_acquire);
        edits_.send();
        if (id == handled_) {
            return true;
        }
        const protocol::Command command = shared_.command;
        if (nested
            && (command == protocol::Command::unload || command == protocol::Command::open_editor
                || command == protocol::Command::close_editor)) {
            return true;
        }
        handled_ = id;
        if (command == protocol::Command::quit) {
            return false;
        }
        answer(id);
        return true;
    }

    // Called by the window system while it is busy with events for long.
    void nested_turn()
    {
        if (!may_nest_) {
            return;
        }
        may_nest_ = false;
        if (!turn(true)) {
            std::_Exit(exit_ok); // with the plugin's loop still going there is no tidier way
        }
        may_nest_ = true;
    }

    // Follows what the user did to the window of the editor in `slot`.
    void follow_editor(std::uint32_t slot, bool nested)
    {
        sandbox::PluginEditor* const editor = instances_[slot]->editor();
        if (editor == nullptr) {
            return;
        }
        editor->follow();
        if (!nested && editor->take_close()) {
            instances_[slot]->close_editor();
            publish_editor(slot);
        }
    }

    void publish_editor(std::uint32_t slot)
    {
        const sandbox::PluginEditor* const editor = instances_[slot]->editor();
        shared_.editor[slot].store(editor == nullptr    ? protocol::editor_none
                                   : editor->visible() ? protocol::editor_shown
                                                       : protocol::editor_hidden,
                                   std::memory_order_release);
    }

    void show_editors(bool show)
    {
        for (std::uint32_t slot = 0; slot < Sandbox::slot_capacity; ++slot) {
            sandbox::PluginEditor* const editor = instances_[slot]->editor();
            if (editor == nullptr) {
                continue;
            }
            if (!show) {
                editor->hide();
            } else if (!editor->visible()) {
                editor->show();
            }
            publish_editor(slot);
        }
    }

    [[nodiscard]] std::string title_asked() const
    {
        return {shared_.title, strnlen_s(shared_.title, sizeof shared_.title)};
    }

    void answer(std::uint64_t id)
    {
        shared_.ok = 0;
        shared_.message[0] = '\0';
        try {
            handle();
            shared_.ok = 1;
            publish_latency();
        } catch (const std::exception& error) {
            sandbox::copy_text(shared_.message, sizeof shared_.message, error.what());
        }
        shared_.reply_id.store(id, std::memory_order_release);
        control_reply_.post();
    }

    // Activates the plugin in `slot` again if it asked for that, which is how
    // it changes its latency (LAT-2).
    void follow_latency(std::uint32_t slot)
    {
        Instance& instance = *instances_[slot];
        if (instance.restart_if_asked()) {
            shared_.latency[slot].store(instance.latency(), std::memory_order_release);
        }
    }

    // After a request that may have changed the latency of its slot's plugin, so
    // the engine knows it with the answer.
    void publish_latency()
    {
        switch (shared_.command) {
        case protocol::Command::load:
        case protocol::Command::activate:
        case protocol::Command::load_state:
        case protocol::Command::unload: {
            Instance& instance = *instances_[shared_.slot];
            (void)instance.restart_if_asked();
            shared_.latency[shared_.slot].store(instance.latency(), std::memory_order_release);
            return;
        }
        default:
            return;
        }
    }

    Instance& instance_for(bool must_be_loaded)
    {
        if (shared_.slot >= Sandbox::slot_capacity) {
            throw std::runtime_error("no such slot");
        }
        Instance& instance = *instances_[shared_.slot];
        if (instance.loaded() != must_be_loaded) {
            throw std::runtime_error(must_be_loaded ? "no plugin in that slot"
                                                    : "that slot already holds a plugin");
        }
        return instance;
    }

    void handle()
    {
        switch (shared_.command) {
        case protocol::Command::hello:
            shared_.process_id = ipc::current_process_id();
            return;
        case protocol::Command::load: {
            Instance& instance = instance_for(false);
            const std::string path(shared_.path, strnlen_s(shared_.path, sizeof shared_.path));
            const std::string id(shared_.plugin_id,
                                 strnlen_s(shared_.plugin_id, sizeof shared_.plugin_id));
            const fs::path file = path_from_utf8(path);
            edits_.begin_load(shared_.slot, shared_.load);
            if (shared_.format == protocol::format_clap) {
                instance.load(clap_.create(file, id), shared_.sample_rate, frames_asked(),
                              shared_.sidechain != 0, shared_.offline != 0);
            } else if (shared_.format == protocol::format_vst3) {
                instance.load(vst3_.create(file, id), shared_.sample_rate, frames_asked(),
                              shared_.sidechain != 0, shared_.offline != 0);
            } else {
                throw std::runtime_error("unknown plugin format");
            }
            shared_.takes_sidechain = instance.takes_sidechain() ? 1u : 0u;
            shared_.tunes_notes = instance.tunes_notes() ? 1u : 0u;
            shared_.expression_way = static_cast<std::uint32_t>(instance.expression_way());
            if (std::ranges::count_if(instances_, [](const auto& each) { return each->loaded(); })
                > 1) {
                start_helpers();
            }
            return;
        }
        case protocol::Command::activate:
            instance_for(true).reactivate(shared_.sample_rate, frames_asked(),
                                          shared_.sidechain != 0);
            return;
        case protocol::Command::list_parameters:
            shared_.parameter_total =
                instance_for(true).list_parameters(shared_.first_parameter, shared_.parameter_count,
                                                   shared_.parameters, protocol::parameter_batch);
            return;
        case protocol::Command::list_outputs:
            shared_.output_count =
                instance_for(true).list_outputs(shared_.output_names, Sandbox::further_outputs);
            return;
        case protocol::Command::save_state:
            shared_.state_available =
                instance_for(true).save_state_piece(shared_.state_offset, shared_.state_total,
                                                    shared_.state_count, shared_.state,
                                                    sizeof shared_.state)
                    ? 1u
                    : 0u;
            return;
        case protocol::Command::load_state:
            instance_for(true).load_state_piece(shared_.state_offset, shared_.state_total,
                                                shared_.state,
                                                std::min<std::uint32_t>(shared_.state_count,
                                                                        sizeof shared_.state));
            return;
        case protocol::Command::unload: {
            const bool gone = instance_for(true).unload();
            publish_editor(shared_.slot);
            if (!gone) {
                throw std::runtime_error("the plugin did not stop processing");
            }
            return;
        }
        case protocol::Command::open_editor:
            instance_for(true).open_editor(*windows_, title_asked(), shared_.owner);
            publish_editor(shared_.slot);
            return;
        case protocol::Command::close_editor:
            instance_for(true).close_editor();
            publish_editor(shared_.slot);
            return;
        case protocol::Command::title_editor:
            if (sandbox::PluginEditor* const editor = instance_for(true).editor()) {
                editor->set_title(title_asked());
            }
            return;
        case protocol::Command::show_editors:
            show_editors(shared_.show != 0);
            return;
        case protocol::Command::none:
        case protocol::Command::quit:
            break;
        }
        throw std::runtime_error("unknown request");
    }

    std::uint32_t frames_asked() const
    {
        return std::clamp<std::uint32_t>(shared_.max_frames, 1, Sandbox::max_block_frames);
    }

    static std::size_t strnlen_s(const char* text, std::size_t capacity)
    {
        return static_cast<std::size_t>(std::find(text, text + capacity, '\0') - text);
    }

    void serve_blocks()
    {
        std::uint64_t done = shared_.block_done.load(std::memory_order_acquire);
        std::int64_t block_time = 0;
        std::chrono::steady_clock::time_point asks_at{};
        // Takes a while, so only when no block waits for this. The threads that render are told
        // at the same time and need it more, and the system has it for only so many.
        const auto come_first = [&] {
            const std::int64_t now = shared_.block_time.load(std::memory_order_relaxed);
            if (now == block_time) {
                asks_at = {};
            } else if (asks_at == std::chrono::steady_clock::time_point{}) {
                asks_at = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
            } else if (std::chrono::steady_clock::now() >= asks_at) {
                block_time = now;
                if (now > 0) {
                    (void)request_plugin_priority(std::chrono::nanoseconds(now));
                    if (WorkerPool* const pool = helpers_ready_.load(std::memory_order_acquire)) {
                        pool->make_realtime(std::chrono::nanoseconds(now));
                    }
                }
            }
        };
        while (!stop_.load(std::memory_order_acquire)) {
            (void)block_request_.wait_for(audio_poll);
            for (auto& instance : instances_) {
                instance->service();
            }
            const std::uint64_t requested = shared_.block_requested.load(std::memory_order_acquire);
            if (requested == done) {
                come_first();
                continue;
            }
            run_block();
            done = requested;
            shared_.block_done.store(done, std::memory_order_release);
            block_done_.post();
            come_first();
        }
        for (auto& instance : instances_) {
            instance->release();
        }
    }

    // Chains go by nothing but what the engine wrote before the block, so they may run side by
    // side; the plugins of a chain run one after the other.
    void run_block() noexcept
    {
        const std::uint32_t count = std::min(shared_.entry_count, Sandbox::slot_capacity);
        std::size_t chains = 0;
        for (std::uint32_t n = 0; n < count; ++n) {
            if (chains == 0 || shared_.entries[n].chained == 0) {
                chain_starts_[chains++] = n;
            }
        }
        chain_starts_[chains] = count;
        auto chain = [this](std::size_t n) noexcept {
            run_chain(chain_starts_[n], chain_starts_[n + 1]);
        };
        WorkerPool* const pool = helpers_ready_.load(std::memory_order_acquire);
        if (pool != nullptr && chains > 1) {
            pool->run(chains, chain);
            return;
        }
        for (std::size_t n = 0; n < chains; ++n) {
            chain(n);
        }
    }

    void run_chain(std::uint32_t begin, std::uint32_t end) noexcept
    {
        // The pool holds its tasks to the rules of the audio thread (RT-1). Plugins are not ours
        // to hold to them, which is why they run in here.
#ifdef EVENFLOW_SANDBOX_RTSAN
        const __rtsan::ScopedDisabler plugins_do_as_they_like;
#endif
        const std::uint32_t frames = std::min(shared_.frames, Sandbox::max_block_frames);
        float* previous[2] = {nullptr, nullptr};
        for (std::uint32_t n = begin; n < end; ++n) {
            const protocol::Entry& entry = shared_.entries[n];
            if (entry.slot >= Sandbox::slot_capacity) {
                continue;
            }
            protocol::SlotMemory& slot = shared_.slots[entry.slot];
            const bool chained = entry.chained != 0 && previous[0] != nullptr;
            float* const in[2] = {chained ? previous[0] : slot.input[0],
                                  chained ? previous[1] : slot.input[1]};
            float* const out[2] = {slot.output[0], slot.output[1]};
            const float* const sidechain[2] = {slot.sidechain[0], slot.sidechain[1]};
            const std::uint32_t events = std::min(slot.event_count, Sandbox::event_capacity);
            shared_.running[entry.slot].store(1, std::memory_order_release);
            slot_on_thread = entry.slot;
            // Never outside the memory, whatever the engine says.
            const auto further = static_cast<std::uint32_t>(std::popcount(entry.outputs));
            const bool fits = further <= Sandbox::further_in_block
                              && entry.further_at <= Sandbox::further_in_block - further;
            if (instances_[entry.slot]->process(
                    frames, in, out, entry.sidechain != 0 ? sidechain : nullptr, slot.events,
                    events,
                    {slot.transport,
                     std::min(entry.transport_count, Sandbox::transport_capacity)},
                    entry.reset != 0,
                    fits ? entry.outputs : 0,
                    shared_.further + (fits ? entry.further_at : 0))) {
                shared_.broken[entry.slot].fetch_add(1, std::memory_order_release);
            }
            const std::span<const EndedNote> ended =
                instances_[entry.slot]->ended_notes();
            slot.ended_count = static_cast<std::uint32_t>(
                std::min<std::size_t>(ended.size(), Sandbox::ended_capacity));
            std::copy_n(ended.begin(), slot.ended_count, slot.ended);
            previous[0] = out[0];
            previous[1] = out[1];
            slot_on_thread = protocol::crashed_elsewhere;
            shared_.running[entry.slot].store(0, std::memory_order_release);
        }
    }

    // Main thread: threads to run chains on, once there is more than one plugin.
    void start_helpers()
    {
        if (helpers_ != nullptr) {
            return;
        }
        try {
            helpers_ = std::make_unique<WorkerPool>(
                std::min(most_threads, default_render_threads()), &request_plugin_priority);
            if (const std::int64_t block = shared_.block_time.load(std::memory_order_relaxed);
                block > 0) {
                helpers_->make_realtime(std::chrono::nanoseconds(block));
            }
            helpers_ready_.store(helpers_.get(), std::memory_order_release);
        } catch (const std::exception&) {
            // Without them the plugins run one after the other.
        }
    }

    Sandbox::Shared& shared_;
    const ipc::ParentWatch& parent_;
    ipc::CrossProcessSignal control_request_;
    ipc::CrossProcessSignal control_reply_;
    ipc::CrossProcessSignal block_request_;
    ipc::CrossProcessSignal block_done_;
    sandbox::ClapHost clap_;
    sandbox::Vst3Host vst3_;
    // Before the instances, whose editors need it to the end.
    std::unique_ptr<sandbox::WindowSystem> windows_ =
        sandbox::make_window_system([this] { nested_turn(); });
    // Main thread: the window system may call nested_turn().
    bool may_nest_ = false;
    // Main thread: the last request answered. They are numbered from 1, and the first
    // may come before this thread looks.
    std::uint64_t handled_ = 0;
    std::array<std::unique_ptr<Instance>, Sandbox::slot_capacity> instances_;
    EditSender edits_{shared_};
    std::atomic<bool> stop_{false};
    // Few, as the engine has threads of its own, and each has to be woken in every block.
    static constexpr std::size_t most_threads = 4;
    std::unique_ptr<WorkerPool> helpers_;
    std::atomic<WorkerPool*> helpers_ready_{nullptr};
    std::array<std::uint32_t, Sandbox::slot_capacity + 1> chain_starts_{}; // and the end
};

// Says which plugin it was. On the thread that crashed: nothing but stores.
Sandbox::Shared* told_of_crash = nullptr;

void tell_crash() noexcept
{
    std::uint32_t none = protocol::crashed_none; // the first counts
    told_of_crash->crashed.compare_exchange_strong(none, slot_on_thread,
                                                   std::memory_order_acq_rel);
}

#ifdef _WIN32
LONG WINAPI tell_exception(EXCEPTION_POINTERS*)
{
    tell_crash();
    return EXCEPTION_CONTINUE_SEARCH;
}
void tell_signal(int)
{
    tell_crash();
}
#else
extern "C" void tell_signal(int signal)
{
    tell_crash();
    (void)std::raise(signal); // which nothing handles any more, so it ends the process
}
#endif

void tell_crashes_to(Sandbox::Shared& shared)
{
    told_of_crash = &shared;
#ifdef _WIN32
    SetUnhandledExceptionFilter(&tell_exception);
    (void)std::signal(SIGABRT, &tell_signal);
#else
    struct sigaction action{};
    action.sa_handler = &tell_signal;
    action.sa_flags = static_cast<int>(SA_RESETHAND | SA_NODEFER);
    sigemptyset(&action.sa_mask);
    for (const int signal : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) {
        sigaction(signal, &action, nullptr);
    }
#endif
}

void quiet_crashes()
{
#ifdef _WIN32
    // A crash is a plugin's business here: never stop on a dialog.
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_DEBUG);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_DEBUG);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#else
    // No core dumps, and no waiting for a crash handler.
    const rlimit no_core{0, 0};
    setrlimit(RLIMIT_CORE, &no_core);
#endif
#ifdef __linux__
    prctl(PR_SET_DUMPABLE, 0);
#endif
}

int run(const std::string& name, std::int64_t parent_id)
{
    quiet_crashes();
    const ipc::ParentWatch parent(parent_id);
    // Time for the main thread to see it too and close the plugins in order.
    ipc::end_with_parent(parent_id, 5s);
    ipc::SharedMemory memory;
    try {
        memory = ipc::SharedMemory::open(name, sizeof(Sandbox::Shared));
    } catch (const ipc::IpcError& error) {
        std::fprintf(stderr, "evenflow-sandbox: %s\n", error.what());
        return exit_bad_memory;
    }
    auto* shared = static_cast<Sandbox::Shared*>(memory.data());
    if (shared->magic != protocol::magic || shared->version != protocol::version ||
        shared->size != sizeof(Sandbox::Shared)) {
        std::fputs("evenflow-sandbox: the engine speaks another protocol version\n", stderr);
        return exit_bad_memory;
    }
    tell_crashes_to(*shared);
    SandboxProcess process(*shared, name, parent);
    process.run();
    return exit_ok;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 3) {
        std::fputs("usage: evenflow-sandbox <shared memory name> <engine process id>\n", stderr);
        return exit_usage;
    }
    char* end = nullptr;
    const long long parent = std::strtoll(argv[2], &end, 10);
    if (end == argv[2] || *end != '\0' || parent <= 0) {
        std::fputs("evenflow-sandbox: the engine process id must be a positive number\n", stderr);
        return exit_usage;
    }
    const int code = run(argv[1], parent);
    // Skip plugin libraries' static destructors: the plugins are gone, and a
    // library's tidy-up is not the engine's business.
    std::_Exit(code);
}
