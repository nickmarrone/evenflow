// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/engine.hpp>

#include <evenflow/engine/resample.hpp>

#include "render_graph.hpp"
#include "stretch_engine.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <thread>

namespace evenflow::engine {

Engine::Engine() : block_sandboxes_(std::make_unique<BlockSandboxes>()) {}

Engine::Engine(PerformanceMonitor::Clock clock)
    : performance_(clock), block_sandboxes_(std::make_unique<BlockSandboxes>())
{
}

Engine::~Engine()
{
    delete pending_.exchange(nullptr);
    delete current_;
    for (Retiring& retiring : retiring_) {
        delete retiring.graph;
    }
    reclaim();
}

void Engine::prepare(const AudioFormat& format)
{
    const double rate = std::round(format.sample_rate);
    // `!(a && b)` also refuses NaN.
    if (!(rate >= 1.0 && rate <= static_cast<double>(std::numeric_limits<std::uint32_t>::max()))) {
        throw std::invalid_argument("Engine::prepare: the sample rate must be a positive whole number");
    }
    transport_.prepare(static_cast<std::uint32_t>(rate));
    midi_silenced_ = false;
    released_.store(false, std::memory_order_release);
    const auto new_rate = static_cast<std::uint32_t>(rate);
    const bool rate_changed = new_rate != device_rate_;
    device_rate_ = new_rate;
    metronome_.prepare(static_cast<std::uint32_t>(rate));
    performance_.prepare(rate);
    fade_frames_ =
        std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(rate * fade_seconds)));
    seconds_per_frame_ = 1.0 / rate;
    preview_frames_ = static_cast<std::uint32_t>(
        std::max(1.0, std::min(std::round(rate * preview_seconds), 4.0e9)));
    ramp_frames_ = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::lround(rate * mixer_ramp_seconds)));
    // A longer block is rendered in parts the Sandbox takes in one go.
    const std::size_t capacity =
        std::clamp<std::uint32_t>(format.max_block_frames, 1, Sandbox::max_block_frames);
    const bool capacity_changed = capacity != left_.size();
    left_.assign(capacity, 0.0);
    right_.assign(capacity, 0.0);
    click_.assign(capacity, 0.0);
    // No block runs now, so the graphs can make room for the new capacity.
    if (current_ != nullptr) {
        current_->reserve_block(capacity);
    }
    for (Retiring& retiring : retiring_) {
        if (retiring.graph != nullptr) {
            retiring.graph->reserve_block(capacity);
        }
    }
    if (RenderGraph* pending = pending_.load(std::memory_order_acquire); pending != nullptr) {
        pending->reserve_block(capacity);
    }
    // The render threads start, or more of them, if more are asked for.
    const std::size_t threads = render_threads_ != 0 ? render_threads_ : default_render_threads();
    if (pool_ == nullptr || pool_->threads() < threads) {
        pool_.reset();
        pool_ = std::make_unique<WorkerPool>(threads);
    }
    pool_->limit(threads);
    meter_slot_frames_ = LevelMeter::slot_frames_for(rate);
    // Plugins are activated for the rate and block size too.
    if ((rate_changed || capacity_changed) && compiled_project_) {
        compile(*compiled_project_);
    }
}

void Engine::set_render_threads(std::size_t threads)
{
    render_threads_ = std::min(threads, WorkerPool::max_threads);
    if (pool_ != nullptr) {
        pool_->limit(render_threads_ != 0 ? render_threads_ : default_render_threads());
    }
}

std::size_t Engine::render_threads() const noexcept
{
    return pool_ != nullptr ? pool_->active_threads() : 1;
}

void Engine::process(const AudioBlock& block) noexcept EVENFLOW_REALTIME
{
    // Each MIDI port starts the block with nothing to send.
    for (MidiBuffer* port : block.midi_outputs) {
        port->clear();
    }
    if (released_.load(std::memory_order_acquire)) {
        // The engine has stopped: nothing is played and every output, CV
        // included, is at 0 at once (CV-7). Notes still sounding end first,
        // once (MID-11).
        if (!midi_silenced_) {
            midi_silenced_ = true;
            if (current_ != nullptr) {
                current_->silence_midi(block.midi_outputs);
            }
            for (Retiring& retiring : retiring_) {
                if (retiring.graph != nullptr) {
                    retiring.graph->silence_midi(block.midi_outputs);
                }
            }
        }
        for (float* output : block.outputs) {
            std::fill_n(output, block.frames, 0.0f);
        }
        return;
    }
    // A block that overruns is counted and nothing more (RT-4).
    const std::int64_t begin = performance_.begin_block();
    process_block(block);
    performance_.end_block(begin, block.frames);
}

void Engine::process_block(const AudioBlock& block) noexcept EVENFLOW_REALTIME
{
    // The transport runs whether or not anything plays (TR-1).
    const TransportBlock transport = transport_.process(block.frames);
    // How far stretched clips move on in their clips with each frame (AUD-10).
    ticks_per_frame_ = transport.rate().ticks_per_sample();

    if (test_problem_requested_.exchange(false, std::memory_order_acq_rel)) {
        post_problem({ProblemKind::test, 0, 0});
    }

    take_pending_graph();
    apply_commands(transport);
    apply_previews();
    apply_bends();
    take_parameters();
    if (current_ != nullptr) {
        for (TrackNode& track : current_->tracks()) {
            if (!transport.playing()) {
                // Stop halts playback (TR-2): every clip fades out, and
                // nothing waits to launch.
                track.player.stop(fade_frames_);
            }
            track.player.begin_block(transport);
        }
        // The MIDI Tracks' notes of this block's ticks, on their frames
        // (SYNC-6).
        current_->render_midi(transport, block.midi_outputs);
    }
    // A graph that was replaced ends the notes of tracks the edit removed.
    for (Retiring& retiring : retiring_) {
        if (retiring.graph != nullptr) {
            retiring.graph->render_midi(transport, block.midi_outputs);
        }
    }

    const std::size_t capacity = left_.size();
    main_meter_.configure(meter_slot_frames_);
    // Read once a block, so one block never splits between outputs.
    const std::int32_t click_channel = metronome_.output();
    for (std::size_t done = 0; done < block.frames;) {
        const std::size_t count =
            capacity == 0 ? std::size_t{block.frames} - done
                          : std::min(capacity, std::size_t{block.frames} - done);
        if (capacity != 0) {
            render(done, count);
            // The metronome follows the signature of the graph in play (TR-5).
            metronome_.render(transport,
                              current_ != nullptr ? current_->time_signature() : TimeSignature{},
                              done, count, click_.data());
            if (click_channel < 0) {
                for (std::size_t n = 0; n < count; ++n) {
                    left_[n] += click_[n];
                    right_[n] += click_[n];
                }
            }
            // Main's volume (MIX-7) scales what Main carries, the metronome
            // included when it goes there.
            if (current_ != nullptr) {
                current_->apply_main_volume(left_.data(), right_.data(), count, ramp_frames_);
            }
            // Main's level is of what its fader leaves (MIX-5).
            main_meter_.add(left_.data(), right_.data(), count);
        }
        for (std::size_t c = 0; c < block.outputs.size(); ++c) {
            float* output = block.outputs[c] + done;
            if (c < 2 && capacity != 0) {
                // Main goes to the first two outputs (TRK-13).
                const double* sum = c == 0 ? left_.data() : right_.data();
                // The metronome, if it has this channel to itself, joins what
                // Main puts there.
                const bool click = static_cast<std::int32_t>(c) == click_channel;
                for (std::size_t n = 0; n < count; ++n) {
                    output[n] = static_cast<float>(click ? sum[n] + click_[n] : sum[n]);
                }
            } else if (capacity != 0 && static_cast<std::int32_t>(c) == click_channel) {
                for (std::size_t n = 0; n < count; ++n) {
                    output[n] = static_cast<float>(click_[n]);
                }
            } else {
                std::fill_n(output, count, 0.0f);
            }
        }
        // CV outputs carry only their voltage, whatever else was written there
        // (CV-1, CV-5): the same value on every frame, unfiltered, unless a
        // pitch and gate device sends to it, when it is the device's voltage
        // on each frame.
        if (current_ != nullptr) {
            for (const CvLine& line : current_->cv_lines()) {
                if (line.channel < block.outputs.size() && !line.dynamic) {
                    std::fill_n(block.outputs[line.channel] + done, count, line.sample);
                }
            }
            if (capacity != 0) {
                current_->render_cv(transport, block.outputs, done, count, seconds_per_frame_);
            }
        }
        done += count;
    }
    if (current_ != nullptr) {
        for (CvLine& line : current_->cv_lines()) {
            if (line.is_clipping() && !line.reported) {
                line.reported = true;
                post_problem({ProblemKind::cv_clipping, line.channel, 0});
            }
        }
        // A plugin that cannot play (PLG-50), once.
        for (TrackNode& track : current_->tracks()) {
            for (PluginNode& plugin : track.plugins) {
                if (plugin.plugin == nullptr && !plugin.loading && !plugin.reported) {
                    plugin.reported = true;
                    post_problem({ProblemKind::missing_plugin,
                                  static_cast<std::uint32_t>(plugin.id), 0});
                }
            }
        }
    }

    if (capacity != 0) {
        main_level_.publish(main_meter_.take());
    }
    if (current_ != nullptr) {
        for (TrackNode& track : current_->tracks()) {
            if (track.kind == TrackKind::midi) {
                const MidiPlayer& midi = track.midi_player;
                track.published_clip.store(
                    midi.is_playing() ? static_cast<std::uint64_t>(midi.playing_clip()) : 0,
                    std::memory_order_relaxed);
                track.published_position.store(static_cast<std::size_t>(midi.position()),
                                               std::memory_order_relaxed);
                track.published_pending.store(
                    midi.has_pending_launch() ? static_cast<std::uint64_t>(midi.pending_clip()) : 0,
                    std::memory_order_relaxed);
                continue;
            }
            const Voice& playing = track.player.playing();
            track.published_clip.store(
                playing.audio != nullptr ? static_cast<std::uint64_t>(playing.clip) : 0,
                std::memory_order_relaxed);
            track.published_position.store(playing.position, std::memory_order_relaxed);
            const PendingAction& pending = track.player.pending();
            track.published_pending.store(pending.kind == PendingAction::Kind::launch
                                              ? static_cast<std::uint64_t>(pending.clip)
                                              : 0,
                                          std::memory_order_relaxed);
        }
    }
}

void Engine::release() noexcept
{
    released_.store(true, std::memory_order_release);
}

void Engine::set_cv_outputs(std::vector<CvOutput> outputs)
{
    for (std::size_t n = 0; n < outputs.size(); ++n) {
        const CvOutput& output = outputs[n];
        if (output.channel < 2) {
            throw std::invalid_argument("Engine::set_cv_outputs: Main uses the first two outputs");
        }
        // `!(a && b)` also refuses NaN.
        if (!(output.span_volts > 0.0 && std::isfinite(output.span_volts))) {
            throw std::invalid_argument("Engine::set_cv_outputs: a span is a positive voltage");
        }
        if (!is_valid(output.calibration)) {
            throw std::invalid_argument(
                "Engine::set_cv_outputs: a calibration has a positive gain");
        }
        if (output.test_volts && !std::isfinite(*output.test_volts)) {
            throw std::invalid_argument("Engine::set_cv_outputs: a test level is a voltage");
        }
        if (output.name.empty()) {
            throw std::invalid_argument("Engine::set_cv_outputs: a CV output has a name");
        }
        for (std::size_t other = 0; other < n; ++other) {
            if (outputs[other].name == output.name || outputs[other].channel == output.channel) {
                throw std::invalid_argument(
                    "Engine::set_cv_outputs: a name or a channel is used twice");
            }
        }
    }
    cv_outputs_ = std::move(outputs);
    if (compiled_project_) {
        compile(*compiled_project_);
    }
}

void Engine::hold_cv_test_level(const std::string& name, std::optional<double> volts)
{
    const auto found = std::ranges::find(cv_outputs_, name, &CvOutput::name);
    if (found == cv_outputs_.end()) {
        throw std::invalid_argument("Engine::hold_cv_test_level: no such CV output");
    }
    if (volts && !std::isfinite(*volts)) {
        throw std::invalid_argument("Engine::hold_cv_test_level: a test level is a voltage");
    }
    found->test_volts = volts;
    if (compiled_project_) {
        compile(*compiled_project_);
    }
}

void Engine::set_midi_outputs(std::vector<std::string> names)
{
    for (std::size_t n = 0; n < names.size(); ++n) {
        if (names[n].empty()) {
            throw std::invalid_argument("Engine::set_midi_outputs: a MIDI output has a name");
        }
        for (std::size_t other = 0; other < n; ++other) {
            if (names[other] == names[n]) {
                throw std::invalid_argument("Engine::set_midi_outputs: a name is used twice");
            }
        }
    }
    midi_outputs_ = std::move(names);
    if (compiled_project_) {
        compile(*compiled_project_);
    }
}

bool Engine::cv_clipping(std::uint32_t channel) const noexcept
{
    // As in playback(): the adopted graph stays valid for this call.
    const RenderGraph* graph = adopted_.load(std::memory_order_acquire);
    if (graph == nullptr) {
        return false;
    }
    for (const CvLine& line : graph->cv_lines()) {
        if (line.channel == channel) {
            return line.is_clipping();
        }
    }
    return false;
}

std::vector<PluginParameter> Engine::plugin_parameters(DeviceId device)
{
    const std::shared_ptr<HostedPlugin> plugin = plugins_.find(device);
    if (plugin == nullptr) {
        return {};
    }
    try {
        return plugin->sandbox().parameters(plugin->slot());
    } catch (const SandboxError&) {
        return {};
    }
}

bool Engine::set_plugin_parameter(DeviceId device, std::uint32_t parameter, double value) noexcept
{
    const std::shared_ptr<HostedPlugin> plugin = plugins_.find(device);
    if (plugin == nullptr || !std::isfinite(value)) {
        return false;
    }
    return parameter_commands_.try_push(
        ParameterCommand{.instance = plugin->serial(), .parameter = parameter, .value = value});
}

void Engine::set_plugin_state_folders(std::vector<std::filesystem::path> folders)
{
    plugin_state_folders_ = std::move(folders);
    if (!plugin_state_folders_.empty()) {
        plugins_.set_state_folders(plugin_state_folders_);
    } else if (compiled_project_) {
        plugins_.set_state_folders({compiled_project_->folder() / "state"});
    }
}

void Engine::forget_plugins()
{
    plugins_.forget();
}

std::optional<std::string> Engine::plugin_state(DeviceId device)
{
    const std::shared_ptr<HostedPlugin> plugin = plugins_.find(device);
    if (plugin == nullptr || plugins_.state_refused(device)) {
        return std::nullopt;
    }
    try {
        return plugin->sandbox().save_state(plugin->slot());
    } catch (const SandboxError&) {
        if (std::ranges::find(plugin_state_failures_, device) == plugin_state_failures_.end()) {
            plugin_state_failures_.push_back(device);
        }
        return std::nullopt;
    }
}

std::vector<DeviceId> Engine::take_plugin_state_failures()
{
    return std::exchange(plugin_state_failures_, {});
}

std::vector<DeviceId> Engine::plugins_with_refused_state() const
{
    return plugins_.state_refused();
}

std::vector<std::int64_t> Engine::plugin_sandbox_processes() const
{
    return plugins_.sandbox_processes();
}

std::vector<DeviceId> Engine::missing_plugins() const
{
    return plugins_.missing();
}

std::vector<DeviceId> Engine::loading_plugins() const
{
    return plugins_.loading_devices();
}

bool Engine::poll_plugin_loads()
{
    if (!plugins_.collect_loads() || !compiled_project_) {
        return false;
    }
    compile(*compiled_project_);
    return true;
}

bool Engine::wait_for_plugin_loads(std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        (void)poll_plugin_loads();
        if (!plugins_.loading()) {
            return true;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void Engine::set_plugin_hosting(PluginHosting hosting)
{
    plugin_wait_.store(hosting.wait ? hosting.wait->count() : -1, std::memory_order_relaxed);
    plugins_.set_hosting(std::move(hosting));
    if (compiled_project_) {
        compile(*compiled_project_);
    }
}

void Engine::update(const Project& project)
{
    compiled_project_ = project;
    compile(project);
}

std::shared_ptr<const AudioData>
Engine::at_device_rate(const std::shared_ptr<const AudioData>& audio)
{
    if (!audio || device_rate_ == 0 || audio->sample_rate() == device_rate_) {
        return audio;
    }
    for (Converted& entry : converted_) {
        if (entry.source == audio) {
            entry.used = true;
            return entry.audio;
        }
    }
    converted_.push_back(Converted{
        .source = audio,
        .audio = std::make_shared<const AudioData>(resample(*audio, device_rate_)),
        .used = true});
    return converted_.back().audio;
}

std::shared_ptr<StretcherPool> Engine::stretchers_for(TrackId track, const PitchSetting& pitch)
{
    if (device_rate_ == 0) {
        return nullptr;
    }
    for (Stretchers& entry : stretchers_) {
        if (entry.track == track && entry.pool->pitch() == pitch) {
            if (entry.pool->sample_rate() != device_rate_) {
                entry.pool = std::make_shared<StretcherPool>(device_rate_, pitch);
            }
            entry.used = true;
            return entry.pool;
        }
    }
    return stretchers_
        .emplace_back(Stretchers{.track = track,
                                 .pool = std::make_shared<StretcherPool>(device_rate_, pitch),
                                 .used = true})
        .pool;
}

void Engine::compile(const Project& project)
{
    for (Converted& entry : converted_) {
        entry.used = false;
    }
    for (Stretchers& entry : stretchers_) {
        entry.used = false;
    }
    // Loads that finished since are in this graph.
    (void)plugins_.collect_loads();
    if (plugin_state_folders_.empty()) {
        plugins_.set_state_folders({project.folder() / "state"});
    }
    plugins_.begin_compile(device_rate_, static_cast<std::uint32_t>(left_.size()));
    auto graph = std::make_unique<RenderGraph>(
        project,
        [this](const std::shared_ptr<const AudioData>& audio) { return at_device_rate(audio); },
        cv_outputs_, midi_outputs_,
        [this](const PluginDevice& plugin) { return plugins_.resolve(plugin); },
        [this](TrackId track, const PitchSetting& pitch) { return stretchers_for(track, pitch); });
    graph->reserve_block(left_.size());
    // Stretchers no clip plays through now go (the graphs still playing them
    // keep them alive until the audio thread is done).
    std::erase_if(stretchers_, [](const Stretchers& entry) { return !entry.used; });
    // Instances of plugins no longer in the Project unload once the graphs
    // still playing them are freed.
    plugins_.end_compile();
    // Copies of audio no clip holds any more are dropped (the graphs that
    // still play them keep them alive until the audio thread is done).
    std::erase_if(converted_, [](const Converted& entry) { return !entry.used; });
    reclaim();
    // A graph handed over before and not taken yet was never seen by the
    // audio thread: free it here.
    delete pending_.exchange(graph.release(), std::memory_order_acq_rel);
}

void Engine::update_mixer(const Project& project) noexcept
{
    // The graph waiting to be taken first, then the one in play: a graph
    // taken in between is then found in the second, and one taken before is
    // found in the first, so no change is lost. Only this thread frees
    // graphs, so both stay valid for this call.
    // The copy a new device rate recompiles from (prepare()) keeps up too.
    if (compiled_project_) {
        compiled_project_->take_mixer_from(project);
    }
    if (RenderGraph* waiting = pending_.load(std::memory_order_acquire)) {
        waiting->set_mixer(project);
    }
    if (RenderGraph* playing = adopted_.load(std::memory_order_acquire)) {
        playing->set_mixer(project);
    }
}

bool Engine::launch_clip(TrackId track, ClipId clip) noexcept
{
    // A launch while stopped starts the transport (TR-3). The play command
    // goes first, so the audio thread sees it no later than the launch, or
    // at worst one block later (see deferred_).
    if (!transport_.play()) {
        return false;
    }
    return commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::launch, .track = track, .clip = clip});
}

bool Engine::launch_scene(SceneId scene) noexcept
{
    if (!transport_.play()) {
        return false;
    }
    return commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::launch_scene, .scene = scene});
}

bool Engine::stop_track(TrackId track) noexcept
{
    return commands_.try_push(ClipCommand{.kind = ClipCommand::Kind::stop, .track = track});
}

void Engine::reclaim() noexcept
{
    while (const auto graph = retired_.try_pop()) {
        delete *graph;
    }
}

TrackPlayback Engine::playback(TrackId track) const noexcept
{
    // The adopted graph is never freed while it is adopted, and only this
    // thread frees graphs, so it stays valid for this call.
    const RenderGraph* graph = adopted_.load(std::memory_order_acquire);
    const TrackNode* node = graph != nullptr ? graph->find(track) : nullptr;
    if (node == nullptr) {
        return {};
    }
    TrackPlayback playback;
    if (const std::uint64_t clip = node->published_clip.load(std::memory_order_relaxed)) {
        playback.clip = ClipId{clip};
        playback.position = node->published_position.load(std::memory_order_relaxed);
    }
    if (const std::uint64_t pending = node->published_pending.load(std::memory_order_relaxed)) {
        playback.pending = ClipId{pending};
    }
    return playback;
}

LevelReading Engine::track_level(TrackId track) noexcept
{
    // As in playback(): the adopted graph stays valid for this call.
    RenderGraph* graph = adopted_.load(std::memory_order_acquire);
    TrackNode* node = graph != nullptr ? graph->find(track) : nullptr;
    return node != nullptr ? node->level.read() : LevelReading{};
}

std::optional<double> Engine::modulated_volume_db(TrackId track) noexcept
{
    // As in playback(): the adopted graph stays valid for this call.
    RenderGraph* graph = adopted_.load(std::memory_order_acquire);
    const TrackNode* node = graph != nullptr ? graph->find(track) : nullptr;
    if (node == nullptr) {
        return std::nullopt;
    }
    const double value = node->published_volume_db.load(std::memory_order_relaxed);
    if (std::isnan(value)) {
        return std::nullopt;
    }
    return value;
}

void Engine::post_problem(const Problem& problem) noexcept EVENFLOW_REALTIME
{
    if (!problems_.try_push(problem)) {
        dropped_problems_.fetch_add(1, std::memory_order_relaxed);
    }
}

void Engine::take_pending_graph() noexcept EVENFLOW_REALTIME
{
    if (pending_.load(std::memory_order_relaxed) == nullptr) {
        return;
    }
    // The graph being replaced keeps playing its fades for a while; if every
    // place for one is taken, swap at a later block (a few ms at most).
    Retiring* retiring = nullptr;
    if (current_ != nullptr) {
        for (Retiring& candidate : retiring_) {
            if (candidate.graph == nullptr) {
                retiring = &candidate;
                break;
            }
        }
        if (retiring == nullptr) {
            return;
        }
    }
    RenderGraph* next = pending_.exchange(nullptr, std::memory_order_acq_rel);
    if (next == nullptr) {
        return;
    }
    if (current_ != nullptr) {
        next->take_over_from(*current_, fade_frames_);
        // Every fade that may use the old graph's audio started by now, and
        // is over fade_frames_ from now.
        *retiring = Retiring{.graph = current_, .frames_left = fade_frames_};
    }
    current_ = next;
    adopted_.store(next, std::memory_order_release);
}

void Engine::apply_commands(const TransportBlock& transport) noexcept EVENFLOW_REALTIME
{
    const bool playing = transport.playing();
    // Commands held from the last block: by now the transport plays if a
    // launch started it, or a Stop came after them and they are dropped.
    const std::size_t held = deferred_count_;
    deferred_count_ = 0;
    if (playing) {
        for (std::size_t i = 0; i < held; ++i) {
            apply(deferred_[i], transport);
        }
    }
    while (const auto command = commands_.try_pop()) {
        if (playing) {
            apply(*command, transport);
        } else if (deferred_count_ < deferred_.size()) {
            // Kept in order for one block, stops included, so a stop sent
            // after a launch still wins.
            deferred_[deferred_count_++] = *command;
        }
    }
}

void Engine::apply(const ClipCommand& command, const TransportBlock& transport) noexcept
    EVENFLOW_REALTIME
{
    if (command.kind == ClipCommand::Kind::launch_scene) {
        if (current_ != nullptr) {
            current_->launch_scene(command.scene, transport.first_tick(), fade_frames_);
        }
        return;
    }
    TrackNode* track = current_ != nullptr ? current_->find(command.track) : nullptr;
    if (track == nullptr) {
        return;
    }
    if (track->kind == TrackKind::midi) {
        apply_midi(*track, command, transport);
        return;
    }
    // The request is at the block's first tick: it takes effect on the next
    // boundary from there, or at once on one (TR-12) or without quantization.
    switch (command.kind) {
    case ClipCommand::Kind::launch:
        for (const ClipNode& clip : track->clips) {
            if (clip.id == command.clip) {
                if (!clip.active) {
                    break; // an inactive clip does not play (AUD-46)
                }
                if (clip.launch_step == 0) {
                    track->player.launch(clip, fade_frames_);
                } else {
                    track->player.launch_at(
                        clip, next_launch_boundary(transport.first_tick(), clip.launch_step));
                }
                break;
            }
        }
        break;
    case ClipCommand::Kind::launch_scene: break; // handled above
    case ClipCommand::Kind::stop:
        // A track's stop control waits for the global quantization (GRID-3).
        if (current_->stop_step() == 0) {
            track->player.stop(fade_frames_);
        } else {
            track->player.stop_at(
                next_launch_boundary(transport.first_tick(), current_->stop_step()));
        }
        break;
    }
}

bool Engine::preview_note(TrackId track, std::uint8_t pitch, std::uint8_t velocity) noexcept
{
    if (pitch > MidiNote::max_pitch || velocity == 0) {
        return false;
    }
    return previews_.try_push(PreviewCommand{
        .track = track, .pitch = pitch, .velocity = std::min(velocity, MidiNote::max_velocity)});
}

void Engine::apply_previews() noexcept EVENFLOW_REALTIME
{
    // Taken whether or not there is a graph, so that none waits for ever.
    while (const auto command = previews_.try_pop()) {
        if (current_ == nullptr) {
            continue;
        }
        TrackNode* track = current_->find(command->track);
        if (track != nullptr && track->kind == TrackKind::midi) {
            track->midi_player.preview(command->pitch, command->velocity, preview_frames_);
        }
    }
}

bool Engine::set_pitch_bend(TrackId track, double bend) noexcept
{
    if (!std::isfinite(bend)) {
        return false;
    }
    return bends_.try_push(BendCommand{.track = track, .bend = std::clamp(bend, -1.0, 1.0)});
}

void Engine::apply_bends() noexcept EVENFLOW_REALTIME
{
    while (const auto command = bends_.try_pop()) {
        if (current_ == nullptr) {
            continue;
        }
        TrackNode* track = current_->find(command->track);
        if (track != nullptr && track->pitch_gate != nullptr) {
            track->pitch_gate->voices.set_bend(command->bend);
        }
    }
}

void Engine::take_parameters() noexcept EVENFLOW_REALTIME
{
    while (const auto command = parameter_commands_.try_pop()) {
        const auto held = held_parameters_.begin();
        const auto end = held + static_cast<std::ptrdiff_t>(held_parameter_count_);
        const auto same = std::find_if(held, end, [&](const ParameterCommand& other) {
            return other.instance == command->instance && other.parameter == command->parameter;
        });
        if (same != end) {
            same->value = command->value;
            continue;
        }
        if (held_parameter_count_ == held_parameter_capacity) {
            // Too many for one plugin to catch up on: the oldest goes.
            std::move(held + 1, end, held);
            --held_parameter_count_;
        }
        held_parameters_[held_parameter_count_++] = *command;
    }
}

void Engine::send_parameters(std::uint32_t round) noexcept EVENFLOW_REALTIME
{
    std::size_t kept = 0;
    for (std::size_t n = 0; n < held_parameter_count_; ++n) {
        const ParameterCommand& command = held_parameters_[n];
        bool sent = current_ != nullptr
                    && current_->send_parameter(round, command.instance, command.parameter,
                                                command.value);
        for (const Retiring& retiring : retiring_) {
            if (!sent && retiring.graph != nullptr) {
                sent = retiring.graph->send_parameter(round, command.instance,
                                                      command.parameter, command.value);
            }
        }
        if (!sent) {
            held_parameters_[kept++] = command;
        }
    }
    held_parameter_count_ = kept;
}

void Engine::apply_midi(TrackNode& track, const ClipCommand& command,
                        const TransportBlock& transport) noexcept EVENFLOW_REALTIME
{
    switch (command.kind) {
    case ClipCommand::Kind::launch:
        for (const MidiClipNode& clip : track.midi_clips) {
            if (clip.id == command.clip) {
                if (!clip.active) {
                    break; // an inactive clip does not play (AUD-46)
                }
                if (clip.launch_step == 0) {
                    track.midi_player.launch(clip.id);
                } else {
                    track.midi_player.launch_at(
                        clip.id, next_launch_boundary(transport.first_tick(), clip.launch_step));
                }
                break;
            }
        }
        break;
    case ClipCommand::Kind::launch_scene: break; // handled by apply()
    case ClipCommand::Kind::stop:
        if (current_->stop_step() == 0) {
            track.midi_player.stop();
        } else {
            track.midi_player.stop_at(
                next_launch_boundary(transport.first_tick(), current_->stop_step()));
        }
        break;
    }
}

void Engine::render(std::size_t first, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    std::fill_n(left_.data(), frames, 0.0);
    std::fill_n(right_.data(), frames, 0.0);

    const MixBus bus{.left = left_.data(),
                     .right = right_.data(),
                     .pool = pool_.get(),
                     .meter_slot_frames = meter_slot_frames_,
                     .seconds_per_frame = seconds_per_frame_};
    // Solo is decided by the graph in play; a track that an edit removed fades
    // out in a replaced graph with the mute and solo it had.
    const bool any_solo = current_ != nullptr && current_->any_solo();
    run_plugins(bus, first, frames);
    if (current_ != nullptr) {
        current_->mix_tracks(bus, frames, any_solo, fade_frames_, ramp_frames_, ticks_per_frame_);
    }
    // Replaced graphs play on only what is fading out in them (tracks an
    // edit removed); after fade_frames_ they go back to the UI thread.
    for (Retiring& retiring : retiring_) {
        if (retiring.graph == nullptr) {
            continue;
        }
        retiring.graph->mix_tracks(bus, frames, any_solo, fade_frames_, ramp_frames_,
                                   ticks_per_frame_);
        retiring.frames_left -= std::min(retiring.frames_left, frames);
        if (retiring.frames_left == 0 && retired_.try_push(retiring.graph)) {
            retiring.graph = nullptr;
        }
    }
}

void Engine::run_plugins(const MixBus& bus, std::size_t first, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    // The tracks' clips render, and each chain is told whether it can play.
    bool any = current_ != nullptr
               && current_->prepare_plugins(bus, frames, fade_frames_, ticks_per_frame_);
    for (const Retiring& retiring : retiring_) {
        if (retiring.graph != nullptr) {
            any = retiring.graph->prepare_plugins(bus, frames, fade_frames_, ticks_per_frame_)
                  || any;
        }
    }
    if (!any) {
        return;
    }
    // Round by round (see render_graph.hpp): every Sandbox that has work in a
    // round is begun and handed its blocks before any is waited for, so they
    // run at once; then each is waited for against one deadline for the whole
    // block, the plugin wait from the first submit. A chain in one Sandbox is
    // done in the first round; one across Sandboxes takes a round for each run
    // of consecutive plugins in one Sandbox, so a block costs the longest chain's
    // rounds, never a block of latency. The set of Sandboxes is gathered in a
    // fixed array as the chains ask for them: nothing here allocates (RT-1).
    BlockSandboxes& sandboxes = *block_sandboxes_;
    sandboxes.begin_block(static_cast<std::uint32_t>(frames));
    const std::int64_t limit = plugin_wait_.load(std::memory_order_relaxed);
    const double half_block = 0.5e9 * static_cast<double>(frames) * seconds_per_frame_;
    const auto wait = std::chrono::nanoseconds{limit >= 0 ? limit : std::llround(half_block)};
    std::chrono::steady_clock::time_point deadline{};
    bool deadline_set = false;
    for (std::uint32_t round = 0;; ++round) {
        sandboxes.begin_round();
        bool more = current_ != nullptr
                    && current_->send_plugins(round, sandboxes, first, frames);
        for (const Retiring& retiring : retiring_) {
            if (retiring.graph != nullptr) {
                more = retiring.graph->send_plugins(round, sandboxes, first, frames) || more;
            }
        }
        // Values the user set go with the block, on its first frame (PLG-20).
        send_parameters(round);
        for (BlockSandboxes::Turn& turn : sandboxes.turns()) {
            if (turn.open) {
                turn.sandbox->submit();
            }
        }
        if (!deadline_set) {
            deadline = std::chrono::steady_clock::now() + wait;
            deadline_set = true;
        }
        for (BlockSandboxes::Turn& turn : sandboxes.turns()) {
            if (!turn.open) {
                continue;
            }
            const auto left = std::max(deadline - std::chrono::steady_clock::now(),
                                       std::chrono::steady_clock::duration::zero());
            if (turn.sandbox->wait(std::chrono::duration_cast<std::chrono::nanoseconds>(left))) {
                continue;
            }
            // Silence from the chains that ran in it, not a stalled block (PLG-12).
            turn.late = true;
            if (current_ != nullptr) {
                current_->plugins_late(round, *turn.sandbox);
            }
            for (const Retiring& retiring : retiring_) {
                if (retiring.graph != nullptr) {
                    retiring.graph->plugins_late(round, *turn.sandbox);
                }
            }
        }
        if (!more) {
            break;
        }
    }
    // Each Sandbox is reported once as late, until it has caught up.
    for (const BlockSandboxes::Turn& turn : sandboxes.turns()) {
        if (!turn.late) {
            turn.sandbox->set_late_reported(false);
        } else if (!turn.sandbox->late_reported()) {
            turn.sandbox->set_late_reported(true);
            post_problem({ProblemKind::sandbox_late, 0, 0});
        }
    }
}

} // namespace evenflow::engine
