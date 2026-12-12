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
// gone. Its audio thread serves blocks: for each, it runs the slots the engine
// named, in order, from and into the shared memory (sandbox_protocol.hpp).
//
// The audio thread waits for the engine with a bounded wait, so it also comes
// round between blocks to stop processing a plugin the main thread wants to
// deactivate: both formats want processing started and stopped on the audio
// thread and activation on the main thread, with processing stopped. A plugin being changed plays silence meanwhile.

#include "clap_plugin.hpp"
#include "plugin_instance.hpp"
#include "sandbox_protocol.hpp"
#include "vst3_plugin.hpp"

#include <evenflow/engine/ipc.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/sandbox.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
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
constexpr auto audio_poll = 20ms;
// How long the main thread waits for the audio thread to let go of a plugin.
constexpr auto pause_timeout = 2s;

fs::path path_from_utf8(const std::string& text)
{
    return fs::path(std::u8string(text.begin(), text.end()));
}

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
              std::uint32_t max_frames)
    {
        plugin->activate(sample_rate, max_frames);
        active_ = true;
        max_frames_ = max_frames;
        plugin_ = std::move(plugin);
        ready_.store(true, std::memory_order_release);
    }

    // Activates it again with another rate or block size. Throws.
    void reactivate(double sample_rate, std::uint32_t max_frames)
    {
        if (!pause()) {
            throw std::runtime_error("the plugin did not stop processing");
        }
        if (active_) {
            plugin_->deactivate();
            active_ = false;
        }
        try {
            plugin_->activate(sample_rate, max_frames);
        } catch (...) {
            resume();
            throw;
        }
        active_ = true;
        max_frames_ = max_frames;
        resume();
    }

    // Deactivates and destroys it. False if the audio thread would not let go
    // of it (a plugin stuck in its process call), which leaves it in place.
    bool unload()
    {
        if (plugin_ == nullptr) {
            return true;
        }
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

    // Runs the plugin's main-thread work if it asked for any.
    void run_callback()
    {
        if (plugin_ != nullptr) {
            plugin_->run_callback();
        }
    }

    // ---- Audio thread ----

    // Between blocks: lets go of the plugin if the main thread asked.
    void service() noexcept
    {
        if (pause_requested_.load(std::memory_order_acquire) &&
            !paused_.load(std::memory_order_relaxed)) {
            if (processing_) {
                plugin_->stop_processing();
                processing_ = false;
            }
            paused_.store(true, std::memory_order_release);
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
    // with `events`, or writes silence if the plugin is not ready.
    void process(std::uint32_t frames, float* const in[2], float* const out[2],
                 const PluginEvent* events, std::uint32_t event_count) noexcept
    {
        std::fill_n(out[0], frames, 0.0f);
        std::fill_n(out[1], frames, 0.0f);
        if (!ready_.load(std::memory_order_acquire) ||
            pause_requested_.load(std::memory_order_acquire) || frames == 0 ||
            frames > max_frames_) {
            return;
        }
        if (!processing_) {
            if (!plugin_->start_processing()) {
                return;
            }
            processing_ = true;
        }
        plugin_->process(frames, in, out, events, event_count);
    }

private:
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
    std::atomic<bool> ready_{false};
    std::atomic<bool> pause_requested_{false};
    std::atomic<bool> paused_{false};
    bool active_ = false;      // main thread
    bool processing_ = false;  // audio thread
    std::uint32_t max_frames_ = 0;
    // The state being saved or loaded in pieces (main thread).
    std::vector<char> state_;
    std::uint64_t state_total_ = 0;
};

// ---- The process ----------------------------------------------------------------

class SandboxProcess {
public:
    SandboxProcess(Sandbox::Shared& shared, const std::string& name)
        : shared_(shared),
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
    void run(const ipc::ParentWatch& parent)
    {
        std::thread audio([this] { serve_blocks(); });
        // Requests are numbered from 1, and the first may come before this
        // thread looks.
        std::uint64_t handled = 0;
        for (;;) {
            (void)control_request_.wait_for(control_poll);
            if (!parent.alive()) {
                break;
            }
            for (auto& instance : instances_) {
                instance->run_callback();
            }
            const std::uint64_t id = shared_.request_id.load(std::memory_order_acquire);
            if (id == handled) {
                continue;
            }
            handled = id;
            if (shared_.command == protocol::Command::quit) {
                break;
            }
            answer(id);
        }
        stop_.store(true, std::memory_order_release);
        audio.join();
        for (auto& instance : instances_) {
            (void)instance->unload();
        }
    }

private:
    void answer(std::uint64_t id)
    {
        shared_.ok = 0;
        shared_.message[0] = '\0';
        try {
            handle();
            shared_.ok = 1;
        } catch (const std::exception& error) {
            sandbox::copy_text(shared_.message, sizeof shared_.message, error.what());
        }
        shared_.reply_id.store(id, std::memory_order_release);
        control_reply_.post();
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
            if (shared_.format == protocol::format_clap) {
                instance.load(clap_.create(file, id), shared_.sample_rate, frames_asked());
            } else if (shared_.format == protocol::format_vst3) {
                instance.load(vst3_.create(file, id), shared_.sample_rate, frames_asked());
            } else {
                throw std::runtime_error("unknown plugin format");
            }
            return;
        }
        case protocol::Command::activate:
            instance_for(true).reactivate(shared_.sample_rate, frames_asked());
            return;
        case protocol::Command::list_parameters:
            shared_.parameter_total =
                instance_for(true).list_parameters(shared_.first_parameter, shared_.parameter_count,
                                                   shared_.parameters, protocol::parameter_batch);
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
        case protocol::Command::unload:
            if (!instance_for(true).unload()) {
                throw std::runtime_error("the plugin did not stop processing");
            }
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
        while (!stop_.load(std::memory_order_acquire)) {
            (void)block_request_.wait_for(audio_poll);
            for (auto& instance : instances_) {
                instance->service();
            }
            const std::uint64_t requested = shared_.block_requested.load(std::memory_order_acquire);
            if (requested == done) {
                continue;
            }
            run_block();
            done = requested;
            shared_.block_done.store(done, std::memory_order_release);
            block_done_.post();
        }
        for (auto& instance : instances_) {
            instance->release();
        }
    }

    void run_block() noexcept
    {
        const std::uint32_t frames = std::min(shared_.frames, Sandbox::max_block_frames);
        const std::uint32_t count = std::min(shared_.entry_count, Sandbox::slot_capacity);
        float* previous[2] = {nullptr, nullptr};
        for (std::uint32_t n = 0; n < count; ++n) {
            const protocol::Entry& entry = shared_.entries[n];
            if (entry.slot >= Sandbox::slot_capacity) {
                continue;
            }
            protocol::SlotMemory& slot = shared_.slots[entry.slot];
            const bool chained = entry.chained != 0 && previous[0] != nullptr;
            float* const in[2] = {chained ? previous[0] : slot.input[0],
                                  chained ? previous[1] : slot.input[1]};
            float* const out[2] = {slot.output[0], slot.output[1]};
            instances_[entry.slot]->process(frames, in, out, slot.events,
                                            std::min(slot.event_count, Sandbox::event_capacity));
            previous[0] = out[0];
            previous[1] = out[1];
        }
    }

    Sandbox::Shared& shared_;
    ipc::CrossProcessSignal control_request_;
    ipc::CrossProcessSignal control_reply_;
    ipc::CrossProcessSignal block_request_;
    ipc::CrossProcessSignal block_done_;
    sandbox::ClapHost clap_;
    sandbox::Vst3Host vst3_;
    std::array<std::unique_ptr<Instance>, Sandbox::slot_capacity> instances_;
    std::atomic<bool> stop_{false};
};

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
    SandboxProcess process(*shared, name);
    process.run(parent);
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
