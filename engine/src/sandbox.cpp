// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/sandbox.hpp>

#include "sandbox_protocol.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <new>
#include <string_view>

namespace evenflow::engine {

using sandbox_protocol::Command;
using sandbox_protocol::signal_name;

namespace {

// Copies `text` into a fixed field, which must hold it and its ending 0.
bool copy_text(char* field, std::size_t capacity, std::string_view text)
{
    if (text.size() >= capacity) {
        return false;
    }
    if (!text.empty()) { // an empty view may point nowhere, which memcpy must not get
        std::memcpy(field, text.data(), text.size());
    }
    field[text.size()] = '\0';
    return true;
}

std::string text_of(const char* field, std::size_t capacity)
{
    return std::string(field, std::find(field, field + capacity, '\0'));
}

// How long the Sandbox gets to end by itself before it is killed.
constexpr std::chrono::milliseconds quit_timeout{2'000};

} // namespace

Sandbox::Sandbox(const SandboxOptions& options) : options_(options)
{
    memory_ = ipc::SharedMemory::create(sizeof(Shared));
    // Constructs the atomics and the events' defaults in the zeroed memory.
    shared_ = new (memory_.data()) Shared;
    shared_->magic = sandbox_protocol::magic;
    shared_->version = sandbox_protocol::version;
    shared_->size = sizeof(Shared);
    shared_->offline = options_.offline ? 1U : 0U;
    shared_->crashed.store(sandbox_protocol::crashed_none, std::memory_order_relaxed);
    const std::string& name = memory_.name();
    control_request_ = ipc::CrossProcessSignal::create(shared_->control_request,
                                                       signal_name(name, "control-request"));
    control_reply_ = ipc::CrossProcessSignal::create(shared_->control_reply,
                                                     signal_name(name, "control-reply"));
    block_request_ = ipc::CrossProcessSignal::create(shared_->block_request,
                                                     signal_name(name, "block-request"));
    block_done_ = ipc::CrossProcessSignal::create(shared_->block_done_signal,
                                                  signal_name(name, "block-done"));

    try {
        process_ = ipc::ChildProcess::start(
            options_.executable, {name, std::to_string(ipc::current_process_id())});
    } catch (const ipc::IpcError& error) {
        throw SandboxError(std::string{"cannot start the Sandbox: "} + error.what());
    }
    shared_->command = Command::hello;
    request("start");
    // It has the memory mapped, so the name is no longer needed.
    memory_.unlink();
}

Sandbox::~Sandbox()
{
    if (process_running()) {
        shared_->command = Command::quit;
        shared_->request_id.store(++last_request_, std::memory_order_release);
        control_request_.post();
        if (!process_.wait_for_exit(quit_timeout)) {
            process_.kill();
        }
    }
}

void Sandbox::request(const char* what)
{
    const std::uint64_t id = ++last_request_;
    shared_->request_id.store(id, std::memory_order_release);
    control_request_.post();
    const auto deadline = std::chrono::steady_clock::now() + options_.reply_timeout;
    for (;;) {
        if (shared_->reply_id.load(std::memory_order_acquire) == id) {
            break;
        }
        if (!process_running()) {
            throw SandboxError(std::string{"the Sandbox ended during "} + what);
        }
        const auto left = deadline - std::chrono::steady_clock::now();
        if (left <= std::chrono::nanoseconds::zero()) {
            throw SandboxError(std::string{"the Sandbox did not answer in time during "} + what);
        }
        // Wakes now and then to notice a Sandbox that died without answering.
        (void)control_reply_.wait_for(
            std::min<std::chrono::nanoseconds>(left, std::chrono::milliseconds(50)));
    }
    if (shared_->ok == 0) {
        throw SandboxError(text_of(shared_->message, sizeof shared_->message));
    }
}

bool Sandbox::process_running() noexcept
{
    const std::lock_guard lock(process_mutex_);
    return process_.running();
}

SandboxSlot Sandbox::load(PluginFormat format, const std::filesystem::path& file,
                          const std::string& plugin_id, double sample_rate,
                          std::uint32_t max_frames, bool sidechain)
{
    SandboxSlot slot{};
    {
        const std::lock_guard lock(control_mutex_);
        unload_deferred_locked();
        slot = load_locked(format, file, plugin_id, sample_rate, max_frames, sidechain);
    }
    unload_deferred();
    return slot;
}

SandboxSlot Sandbox::load_locked(PluginFormat format, const std::filesystem::path& file,
                                 const std::string& plugin_id, double sample_rate,
                                 std::uint32_t max_frames, bool sidechain)
{
    const auto free = std::find(used_.begin(), used_.end(), false);
    if (free == used_.end()) {
        throw SandboxError("the Sandbox holds as many plugins as it can");
    }
    if (!copy_text(shared_->path, sizeof shared_->path, utf8(file))) {
        throw SandboxError("the plugin's path is too long");
    }
    if (!copy_text(shared_->plugin_id, sizeof shared_->plugin_id, plugin_id)) {
        throw SandboxError("the plugin's id is too long");
    }
    const auto slot = static_cast<std::uint32_t>(free - used_.begin());
    shared_->command = Command::load;
    shared_->format = format == PluginFormat::vst3 ? sandbox_protocol::format_vst3
                                                   : sandbox_protocol::format_clap;
    shared_->slot = slot;
    shared_->sample_rate = sample_rate;
    shared_->max_frames = std::clamp<std::uint32_t>(max_frames, 1, max_block_frames);
    shared_->sidechain = sidechain ? 1u : 0u;
    const std::uint32_t load = ++last_load_;
    shared_->load = load;
    // Before it loads, for it may edit its parameters at once.
    loads_[slot].store(load, std::memory_order_release);
    try {
        request("loading a plugin");
    } catch (...) {
        loads_[slot].store(0, std::memory_order_release);
        throw;
    }
    takes_sidechain_[slot].store(shared_->takes_sidechain != 0, std::memory_order_release);
    tunes_notes_[slot].store(shared_->tunes_notes != 0, std::memory_order_release);
    expression_ways_[slot].store(
        shared_->expression_way <= static_cast<std::uint32_t>(ExpressionWay::channels)
            ? static_cast<ExpressionWay>(shared_->expression_way)
            : ExpressionWay::most_recent,
        std::memory_order_release);
    used_[slot] = true;
    return SandboxSlot{slot};
}

void Sandbox::activate(SandboxSlot slot, double sample_rate, std::uint32_t max_frames,
                       bool sidechain)
{
    {
        const std::lock_guard lock(control_mutex_);
        unload_deferred_locked();
        activate_locked(slot, sample_rate, max_frames, sidechain);
    }
    unload_deferred();
}

void Sandbox::activate_locked(SandboxSlot slot, double sample_rate, std::uint32_t max_frames,
                              bool sidechain)
{
    const auto index = static_cast<std::uint32_t>(slot);
    if (index >= slot_capacity || !used_[index]) {
        throw SandboxError("no plugin in that slot");
    }
    shared_->command = Command::activate;
    shared_->slot = index;
    shared_->sample_rate = sample_rate;
    shared_->max_frames = std::clamp<std::uint32_t>(max_frames, 1, max_block_frames);
    shared_->sidechain = sidechain ? 1u : 0u;
    request("activating a plugin");
}

std::vector<PluginParameter> Sandbox::parameters(SandboxSlot slot)
{
    std::vector<PluginParameter> result;
    {
        const std::lock_guard lock(control_mutex_);
        unload_deferred_locked();
        result = parameters_locked(slot);
    }
    unload_deferred();
    return result;
}

std::vector<PluginParameter> Sandbox::parameters_locked(SandboxSlot slot)
{
    const auto index = static_cast<std::uint32_t>(slot);
    if (index >= slot_capacity || !used_[index]) {
        throw SandboxError("no plugin in that slot");
    }
    std::vector<PluginParameter> result;
    std::uint32_t next = 0;
    do {
        shared_->command = Command::list_parameters;
        shared_->slot = index;
        shared_->first_parameter = next;
        request("listing a plugin's parameters");
        const std::uint32_t count =
            std::min<std::uint32_t>(shared_->parameter_count, sandbox_protocol::parameter_batch);
        if (next == 0) {
            result.reserve(shared_->parameter_total);
        }
        for (std::uint32_t n = 0; n < count; ++n) {
            const sandbox_protocol::ParameterRecord& record = shared_->parameters[n];
            result.push_back(PluginParameter{
                .id = record.id,
                .name = text_of(record.name, sizeof record.name),
                .module = text_of(record.module, sizeof record.module),
                .min = record.min,
                .max = record.max,
                .default_value = record.default_value,
                .value = record.value,
                .stepped = (record.flags & sandbox_protocol::parameter_stepped) != 0,
                .hidden = (record.flags & sandbox_protocol::parameter_hidden) != 0,
                .read_only = (record.flags & sandbox_protocol::parameter_read_only) != 0,
                .modulatable = (record.flags & sandbox_protocol::parameter_modulatable) != 0,
                .per_note = (record.flags & sandbox_protocol::parameter_per_note) != 0,
                .ours = (record.flags & sandbox_protocol::parameter_ours) != 0});
        }
        next += count;
        if (count == 0) {
            break; // the plugin has fewer than it said: take what came
        }
    } while (next < shared_->parameter_total);
    return result;
}

std::vector<std::string> Sandbox::outputs(SandboxSlot slot)
{
    std::vector<std::string> result;
    {
        const std::lock_guard lock(control_mutex_);
        unload_deferred_locked();
        result = outputs_locked(slot);
    }
    unload_deferred();
    return result;
}

std::vector<std::string> Sandbox::outputs_locked(SandboxSlot slot)
{
    const auto index = static_cast<std::uint32_t>(slot);
    if (index >= slot_capacity || !used_[index]) {
        throw SandboxError("no plugin in that slot");
    }
    shared_->command = Command::list_outputs;
    shared_->slot = index;
    request("listing a plugin's outputs");
    const std::uint32_t count = std::min(shared_->output_count, further_outputs);
    std::vector<std::string> result;
    result.reserve(count);
    for (std::uint32_t n = 0; n < count; ++n) {
        std::string name =
            text_of(shared_->output_names[n], sizeof shared_->output_names[n]);
        if (name.empty()) {
            name = "Output " + std::to_string(n + 2);
        }
        result.push_back(std::move(name));
    }
    return result;
}

std::optional<std::string> Sandbox::save_state(SandboxSlot slot)
{
    std::optional<std::string> result;
    {
        const std::lock_guard lock(control_mutex_);
        unload_deferred_locked();
        result = save_state_locked(slot);
    }
    unload_deferred();
    return result;
}

std::optional<std::string> Sandbox::save_state_locked(SandboxSlot slot)
{
    const auto index = static_cast<std::uint32_t>(slot);
    if (index >= slot_capacity || !used_[index]) {
        throw SandboxError("no plugin in that slot");
    }
    std::string state;
    std::uint64_t total = 0;
    std::uint64_t next = 0;
    do {
        shared_->command = Command::save_state;
        shared_->slot = index;
        shared_->state_offset = next;
        request("saving a plugin's state");
        if (next == 0) {
            if (shared_->state_available == 0) {
                return std::nullopt;
            }
            total = shared_->state_total;
            if (total > max_state_bytes) {
                throw SandboxError("the plugin's state is too large");
            }
            state.reserve(static_cast<std::size_t>(total));
        } else if (shared_->state_total != total) {
            throw SandboxError("the plugin's state changed while it was saved");
        }
        const std::uint32_t count = std::min<std::uint32_t>(shared_->state_count, state_chunk);
        if (count == 0 && next < total) {
            throw SandboxError("the Sandbox gave less of the plugin's state than it said");
        }
        state.append(shared_->state, count);
        next += count;
    } while (next < total);
    return state;
}

void Sandbox::load_state(SandboxSlot slot, std::string_view state)
{
    {
        const std::lock_guard lock(control_mutex_);
        unload_deferred_locked();
        load_state_locked(slot, state);
    }
    unload_deferred();
}

void Sandbox::load_state_locked(SandboxSlot slot, std::string_view state)
{
    const auto index = static_cast<std::uint32_t>(slot);
    if (index >= slot_capacity || !used_[index]) {
        throw SandboxError("no plugin in that slot");
    }
    if (state.size() > max_state_bytes) {
        throw SandboxError("the plugin's state is too large");
    }
    std::size_t next = 0;
    do {
        const std::size_t count = std::min<std::size_t>(state.size() - next, state_chunk);
        shared_->command = Command::load_state;
        shared_->slot = index;
        shared_->state_offset = next;
        shared_->state_total = state.size();
        shared_->state_count = static_cast<std::uint32_t>(count);
        if (count != 0) { // an empty state has no data pointer to copy from
            std::memcpy(shared_->state, state.data() + next, count);
        }
        request("giving a plugin its state");
        next += count;
    } while (next < state.size());
}

void Sandbox::unload(SandboxSlot slot) noexcept
{
    const auto index = static_cast<std::uint32_t>(slot);
    if (index >= slot_capacity) {
        return;
    }
    // Whoever holds the control area (a slow load, say) unloads it when done;
    // this thread never waits for that.
    try {
        const std::lock_guard lock(deferred_mutex_);
        deferred_unloads_.push_back(index);
    } catch (...) {
        return; // out of memory: the slot stays taken until the Sandbox ends
    }
    unload_deferred();
}

void Sandbox::unload_deferred() noexcept
{
    // Looks again after letting go, so a slot deferred while another thread was
    // finishing is not left: if the lock is taken now, its holder looks later.
    for (;;) {
        {
            const std::lock_guard lock(deferred_mutex_);
            if (deferred_unloads_.empty()) {
                return;
            }
        }
        std::unique_lock lock(control_mutex_, std::try_to_lock);
        if (!lock.owns_lock()) {
            return;
        }
        unload_deferred_locked();
    }
}

void Sandbox::unload_deferred_locked() noexcept
{
    std::vector<std::uint32_t> slots;
    {
        const std::lock_guard lock(deferred_mutex_);
        slots.swap(deferred_unloads_);
    }
    for (const std::uint32_t index : slots) {
        if (!used_[index]) {
            continue;
        }
        used_[index] = false;
        loads_[index].store(0, std::memory_order_release);
        if (!process_running()) {
            continue;
        }
        shared_->command = Command::unload;
        shared_->slot = index;
        try {
            request("unloading a plugin");
        } catch (const SandboxError&) {
            // A Sandbox that cannot unload is ending or broken; the slot is free
            // either way, and the PluginHost notices a crash.
        }
    }
}

bool Sandbox::tunes_notes(SandboxSlot slot) const noexcept
{
    const auto index = static_cast<std::uint32_t>(slot);
    return index < slot_capacity && tunes_notes_[index].load(std::memory_order_acquire);
}

ExpressionWay Sandbox::expression_way(SandboxSlot slot) const noexcept
{
    const auto index = static_cast<std::uint32_t>(slot);
    return index < slot_capacity ? expression_ways_[index].load(std::memory_order_acquire)
                                 : ExpressionWay::most_recent;
}

bool Sandbox::takes_sidechain(SandboxSlot slot) const noexcept
{
    const auto index = static_cast<std::uint32_t>(slot);
    return index < slot_capacity && takes_sidechain_[index].load(std::memory_order_acquire);
}

std::uint32_t Sandbox::latency(SandboxSlot slot) const noexcept
{
    const auto index = static_cast<std::uint32_t>(slot);
    return index < slot_capacity
               ? std::min(shared_->latency[index].load(std::memory_order_acquire), max_latency)
               : 0;
}

std::vector<SandboxEdit> Sandbox::take_edits()
{
    std::vector<SandboxEdit> edits;
    const std::uint32_t written = shared_->edits_written.load(std::memory_order_acquire);
    std::uint32_t read = shared_->edits_read.load(std::memory_order_relaxed);
    // No more than there can be, whatever a broken Sandbox says.
    const std::uint32_t count = std::min(written - read, sandbox_protocol::edit_capacity);
    edits.reserve(count);
    for (std::uint32_t n = 0; n < count; ++n, ++read) {
        const sandbox_protocol::EditRecord record =
            shared_->edits[read % sandbox_protocol::edit_capacity];
        if (record.slot < slot_capacity
            && record.load == loads_[record.slot].load(std::memory_order_acquire)) {
            edits.push_back({.slot = SandboxSlot{record.slot}, .edit = record.edit});
        }
    }
    shared_->edits_read.store(written, std::memory_order_release);
    return edits;
}

void Sandbox::ask_of_locked(SandboxSlot slot)
{
    const auto index = static_cast<std::uint32_t>(slot);
    if (index >= slot_capacity || !used_[index]) {
        throw SandboxError("no plugin in that slot");
    }
    shared_->slot = index;
}

void Sandbox::write_title_locked(const std::string& title)
{
    // Cut to fit, at the end of a character.
    std::size_t length = std::min(title.size(), sizeof shared_->title - 1);
    while (length > 0 && length < title.size()
           && (static_cast<unsigned char>(title[length]) & 0xC0u) == 0x80u) {
        --length;
    }
    std::copy_n(title.begin(), length, shared_->title);
    shared_->title[length] = '\0';
}

void Sandbox::open_editor(SandboxSlot slot, const std::string& title, std::uint64_t owner)
{
    {
        const std::lock_guard lock(control_mutex_);
        unload_deferred_locked();
        ask_of_locked(slot);
        write_title_locked(title);
        shared_->owner = owner;
        shared_->command = Command::open_editor;
        request("opening a plugin's editor");
    }
    unload_deferred();
}

void Sandbox::close_editor(SandboxSlot slot)
{
    {
        const std::lock_guard lock(control_mutex_);
        unload_deferred_locked();
        ask_of_locked(slot);
        shared_->command = Command::close_editor;
        request("closing a plugin's editor");
    }
    unload_deferred();
}

void Sandbox::title_editor(SandboxSlot slot, const std::string& title)
{
    {
        const std::lock_guard lock(control_mutex_);
        unload_deferred_locked();
        ask_of_locked(slot);
        write_title_locked(title);
        shared_->command = Command::title_editor;
        request("naming a plugin's editor");
    }
    unload_deferred();
}

void Sandbox::show_editors(bool show)
{
    {
        const std::lock_guard lock(control_mutex_);
        unload_deferred_locked();
        shared_->show = show ? 1u : 0u;
        shared_->command = Command::show_editors;
        request(show ? "showing the plugins' editors" : "hiding the plugins' editors");
    }
    unload_deferred();
}

PluginEditorState Sandbox::editor_state(SandboxSlot slot) const noexcept
{
    const auto index = static_cast<std::uint32_t>(slot);
    const std::uint32_t state =
        index < slot_capacity ? shared_->editor[index].load(std::memory_order_acquire)
                              : sandbox_protocol::editor_none;
    return state == sandbox_protocol::editor_shown    ? PluginEditorState::shown
           : state == sandbox_protocol::editor_hidden ? PluginEditorState::hidden
                                                      : PluginEditorState::closed;
}

bool Sandbox::running() noexcept
{
    return process_running();
}

bool Sandbox::failed() noexcept
{
    return too_late_.load(std::memory_order_relaxed) || !process_running();
}

void Sandbox::end() noexcept
{
    const std::lock_guard lock(process_mutex_);
    process_.kill();
}

bool Sandbox::runs_now(SandboxSlot slot) const noexcept
{
    const auto index = static_cast<std::uint32_t>(slot);
    const std::uint32_t crashed = shared_->crashed.load(std::memory_order_acquire);
    if (crashed != sandbox_protocol::crashed_none) {
        return crashed == index;
    }
    return index < slot_capacity && shared_->running[index].load(std::memory_order_acquire) != 0;
}

void Sandbox::count_block(bool late, double seconds) noexcept EVENFLOW_REALTIME
{
    late_seconds_ = std::max(0.0, late_seconds_ + (late ? seconds : -seconds));
    if (late_seconds_ >= max_late_seconds) {
        too_late_.store(true, std::memory_order_relaxed);
    }
}

bool Sandbox::begin_block(std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    if (shared_->block_done.load(std::memory_order_acquire) != last_block_) {
        return false;
    }
    shared_->frames = std::min(frames, max_block_frames);
    shared_->entry_count = 0;
    further_wanted_ = 0;
    return true;
}

void Sandbox::add_to_block(SandboxSlot slot, bool chained, bool reset) noexcept EVENFLOW_REALTIME
{
    const auto index = static_cast<std::uint32_t>(slot);
    if (index >= slot_capacity || shared_->entry_count >= slot_capacity) {
        return;
    }
    shared_->entries[shared_->entry_count++] =
        sandbox_protocol::Entry{.slot = index, .chained = chained ? 1u : 0u,
                                .reset = reset ? 1u : 0u, .outputs = 0, .further_at = 0,
                                .sidechain = 0, .transport_count = 0};
    shared_->slots[index].event_count = 0;
    shared_->slots[index].ended_count = 0;
}

void Sandbox::tell_transport(std::span<const PluginTransport> transport) noexcept
    EVENFLOW_REALTIME
{
    if (shared_->entry_count == 0) {
        return;
    }
    sandbox_protocol::Entry& entry = shared_->entries[shared_->entry_count - 1];
    entry.transport_count = static_cast<std::uint32_t>(
        std::min<std::size_t>(transport.size(), transport_capacity));
    std::copy_n(transport.begin(), entry.transport_count,
                shared_->slots[entry.slot].transport);
}

std::optional<std::uint32_t> Sandbox::want_outputs(std::uint32_t outputs) noexcept
    EVENFLOW_REALTIME
{
    const auto count = static_cast<std::uint32_t>(std::popcount(outputs));
    if (shared_->entry_count == 0 || count > further_in_block - further_wanted_) {
        return std::nullopt;
    }
    sandbox_protocol::Entry& entry = shared_->entries[shared_->entry_count - 1];
    entry.outputs = outputs;
    entry.further_at = further_wanted_;
    further_wanted_ += count;
    return entry.further_at;
}

std::array<float*, 2> Sandbox::give_sidechain(SandboxSlot slot) noexcept EVENFLOW_REALTIME
{
    const auto index = std::min(static_cast<std::uint32_t>(slot), slot_capacity - 1);
    for (std::uint32_t n = shared_->entry_count; n > 0; --n) {
        if (shared_->entries[n - 1].slot == index) {
            shared_->entries[n - 1].sidechain = 1;
            break;
        }
    }
    return {shared_->slots[index].sidechain[0], shared_->slots[index].sidechain[1]};
}

const float* Sandbox::further_output(std::uint32_t place, std::size_t channel) const noexcept
    EVENFLOW_REALTIME
{
    return shared_->further[std::min(place, further_in_block - 1)]
        .channels[std::min<std::size_t>(channel, 1)];
}

std::uint32_t Sandbox::times_broken(SandboxSlot slot) const noexcept EVENFLOW_REALTIME
{
    const auto index = static_cast<std::uint32_t>(slot);
    return index < slot_capacity ? shared_->broken[index].load(std::memory_order_acquire) : 0;
}

float* Sandbox::input(SandboxSlot slot, std::size_t channel) noexcept EVENFLOW_REALTIME
{
    const auto index = std::min(static_cast<std::uint32_t>(slot), slot_capacity - 1);
    return shared_->slots[index].input[std::min<std::size_t>(channel, 1)];
}

bool Sandbox::add_event(SandboxSlot slot, const PluginEvent& event) noexcept EVENFLOW_REALTIME
{
    const auto index = static_cast<std::uint32_t>(slot);
    if (index >= slot_capacity) {
        return false;
    }
    sandbox_protocol::SlotMemory& memory = shared_->slots[index];
    if (memory.event_count >= event_capacity) {
        return false;
    }
    memory.events[memory.event_count++] = event;
    return true;
}

std::uint32_t Sandbox::event_room(SandboxSlot slot) const noexcept EVENFLOW_REALTIME
{
    const auto index = static_cast<std::uint32_t>(slot);
    return index < slot_capacity
               ? event_capacity - std::min(shared_->slots[index].event_count, event_capacity)
               : 0;
}

void Sandbox::play_in_time(std::chrono::nanoseconds block) noexcept
{
    shared_->block_time.store(block.count(), std::memory_order_relaxed);
}

void Sandbox::submit() noexcept EVENFLOW_REALTIME
{
    shared_->block_requested.store(++last_block_, std::memory_order_release);
    block_request_.post();
}

bool Sandbox::wait(std::chrono::nanoseconds timeout) noexcept EVENFLOW_REALTIME
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        // A wake-up left over from a block that was late is used up here and
        // changes nothing: only the counter says the block is done.
        if (shared_->block_done.load(std::memory_order_acquire) == last_block_) {
            return true;
        }
        const auto left = deadline - std::chrono::steady_clock::now();
        if (left <= std::chrono::nanoseconds::zero()) {
            return false;
        }
        (void)block_done_.wait_for(left);
    }
}

const float* Sandbox::output(SandboxSlot slot, std::size_t channel) const noexcept
    EVENFLOW_REALTIME
{
    const auto index = std::min(static_cast<std::uint32_t>(slot), slot_capacity - 1);
    return shared_->slots[index].output[std::min<std::size_t>(channel, 1)];
}

std::span<const EndedNote> Sandbox::ended_notes(SandboxSlot slot) const noexcept
    EVENFLOW_REALTIME
{
    const auto index = std::min(static_cast<std::uint32_t>(slot), slot_capacity - 1);
    const sandbox_protocol::SlotMemory& memory = shared_->slots[index];
    return std::span<const EndedNote>(memory.ended, std::min(memory.ended_count, ended_capacity));
}

} // namespace evenflow::engine
