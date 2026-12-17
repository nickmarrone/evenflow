// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/engine.hpp>

#include <evenflow/engine/resample.hpp>

#include "block_renderer.hpp"
#include "plugin_state.hpp"
#include "render_graph.hpp"
#include "stretch_engine.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

namespace evenflow::engine {

Engine::Engine()
    : block_renderer_(std::make_unique<BlockRenderer>(performance_)),
      live_midi_(std::make_unique<LiveMidi>())
{
}

Engine::Engine(PerformanceMonitor::Clock clock)
    : performance_(clock),
      block_renderer_(std::make_unique<BlockRenderer>(performance_)),
      live_midi_(std::make_unique<LiveMidi>())
{
}

Engine::~Engine() = default;

void Engine::prepare(const AudioFormat& format)
{
    const double rate = std::round(format.sample_rate);
    // `!(a && b)` also refuses NaN.
    if (!(rate >= 1.0 && rate <= static_cast<double>(std::numeric_limits<std::uint32_t>::max()))) {
        throw std::invalid_argument("Engine::prepare: the sample rate must be a positive whole number");
    }
    transport_.prepare(static_cast<std::uint32_t>(rate));
    midi_silenced_ = false;
    live_midi_->prepare(format.midi_input_ports);
    midi_delays_.assign(format.midi_output_ports, MidiDelay{});
    midi_clocks_.assign(format.midi_output_ports, MidiClock{});
    incoming_clock_.prepare(rate);
    clock_delay_ = MidiDelay{};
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
    device_block_frames_ = std::max<std::size_t>(format.max_block_frames, 1);
    left_.assign(capacity, 0.0);
    right_.assign(capacity, 0.0);
    click_.assign(capacity, 0.0);
    // No block runs now, so the graphs can make room for the new capacity. What
    // the last device was still to play is not for this one.
    graphs_.for_each_held([&](RenderGraph& graph) {
        graph.reserve_block(capacity, device_block_frames_);
        graph.clear_delays();
    });
    // The render threads start, or more of them, if more are asked for.
    block_renderer_->prepare({.sample_rate = rate,
                              .block_frames = format.max_block_frames,
                              .realtime = format.realtime,
                              .fade_frames = fade_frames_,
                              .ramp_frames = ramp_frames_});
    meter_slot_frames_ = LevelMeter::slot_frames_for(rate);
    // Plugins are activated for the rate and block size too.
    if ((rate_changed || capacity_changed) && compiled_project_) {
        compile(*compiled_project_);
    }
}

void Engine::set_render_threads(std::size_t threads)
{
    block_renderer_->set_render_threads(threads);
}

std::size_t Engine::render_threads() const noexcept
{
    return block_renderer_->render_threads();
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
            const std::size_t ports = std::min(midi_delays_.size(), block.midi_outputs.size());
            const RenderGraph* const newest = graphs_.playing();
            const auto instruments = newest != nullptr ? newest->instruments()
                                                       : std::span<InstrumentNotes* const>{};
            graphs_.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
                graph.silence_midi(block.midi_outputs, instruments);
            });
            for (std::size_t port = 0; port < ports; ++port) {
                midi_clocks_[port].finish(*block.midi_outputs[port]);
                midi_delays_[port].finish(*block.midi_outputs[port]);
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
    block_renderer_->work_ahead(graphs_);
    performance_.end_block(begin, block.frames);
}

const IncomingClock* Engine::follow_clock(const AudioBlock& block,
                                          const RenderGraph* graph) noexcept EVENFLOW_REALTIME
{
    const std::optional<std::size_t> source =
        graph != nullptr ? graph->clock_source() : std::nullopt;
    clock_messages_.clear();
    if (source != clock_source_) {
        clock_source_ = source;
        incoming_clock_.prepare(device_rate_);
        // What waits of the other source's is not for this one.
        clock_delay_.finish(clock_messages_);
        clock_messages_.clear();
    }
    if (!source) {
        return nullptr;
    }
    if (*source < block.midi_inputs.size()) {
        for (const MidiEvent& event : block.midi_inputs[*source]->events()) {
            if (event.frame < block.frames && event.message.is_clock_message()) {
                clock_messages_.push(event.frame, event.message);
            }
        }
    }
    const std::int64_t offset = graph->clock_offset();
    clock_delay_.process(clock_messages_, block.frames,
                         static_cast<std::size_t>(std::max<std::int64_t>(0, offset)));
    // It cannot have come before it did, but it can count as if it had.
    incoming_clock_.process(clock_messages_.events(), block.frames,
                            static_cast<double>(std::max<std::int64_t>(0, -offset)));
    return &incoming_clock_;
}

void Engine::process_block(const AudioBlock& block) noexcept EVENFLOW_REALTIME
{
    graphs_.take_offered(fade_frames_);
    RenderGraph* const current = graphs_.playing();
    // The transport runs whether or not anything plays (TR-1).
    const TransportBlock transport =
        transport_.process(block.frames, follow_clock(block, current));

    if (test_problem_requested_.exchange(false, std::memory_order_acq_rel)) {
        post_problem({ProblemKind::test, 0, 0});
    }
    if (transport.loses_clock()) {
        post_problem({ProblemKind::lost_sync, 0, 0});
    }

    if (current != nullptr) {
        for (TrackNode& track : current->tracks()) {
            track.playing.player.follow_transport(transport);
        }
    }
    apply_commands(transport);
    apply_previews();
    apply_bends();
    apply_retriggers();
    if (current != nullptr) {
        for (TrackNode& track : current->tracks()) {
            track.playing.player.begin_block(transport);
        }
    }
    for (std::size_t port = 0; port < live_midi_->ports(); ++port) {
        live_midi_->set_delay(port, current != nullptr ? current->midi_input_delay(port) : 0);
    }
    live_midi_->begin_block(block.midi_inputs, block.frames);
    const std::size_t ports = std::min(midi_delays_.size(), block.midi_outputs.size());
    for (std::size_t port = 0; port < ports; ++port) {
        midi_clocks_[port].process(transport, current != nullptr && current->sends_clock(port),
                                   *block.midi_outputs[port]);
    }
    const TrackId selected{selected_track_.load(std::memory_order_relaxed)};
    // The MIDI Tracks' notes of this block's ticks, on their frames, and those
    // that came in, on the frames they are due (SYNC-6). A
    // graph being replaced ends the notes of tracks the edit removed.
    const auto instruments =
        current != nullptr ? current->instruments() : std::span<InstrumentNotes* const>{};
    graphs_.for_each([](RenderGraph& graph) noexcept EVENFLOW_REALTIME { graph.begin_midi(); });
    graphs_.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
        graph.render_midi(transport, live_midi_->events(), selected, block.midi_outputs,
                          instruments);
    });
    // They leave with the audio of the same time (LAT-1), give or take what the
    // user set for the port (SYNC-3).
    for (std::size_t port = 0; port < ports; ++port) {
        midi_delays_[port].process(*block.midi_outputs[port], block.frames,
                                   current != nullptr ? current->midi_output_delay(port) : 0);
    }

    const std::size_t capacity = left_.size();
    main_meter_.configure(meter_slot_frames_);
    // Read once a block, so one block never splits between outputs.
    const std::int32_t click_channel = metronome_.output();
    const MainOutputs main = main_outputs();
    for (std::size_t done = 0; done < block.frames;) {
        const std::size_t count =
            capacity == 0 ? std::size_t{block.frames} - done
                          : std::min(capacity, std::size_t{block.frames} - done);
        if (capacity != 0) {
            std::size_t late = block_renderer_->render(graphs_, transport, done, count,
                                                       left_.data(), right_.data());
            for (; late != 0; --late) {
                post_problem({ProblemKind::sandbox_late, 0, 0});
            }
            graphs_.rendered(count);
            // The metronome follows the signature of the graph in play (TR-5).
            metronome_.render(transport,
                              current != nullptr ? current->time_signature() : TimeSignature{},
                              done, count, click_.data());
            if (current != nullptr) {
                current->delay_click(click_.data(), count, fade_frames_);
            }
            if (click_channel < 0) {
                for (std::size_t n = 0; n < count; ++n) {
                    left_[n] += click_[n];
                    right_[n] += click_[n];
                }
            }
            // Main's volume (MIX-7) scales what Main carries, the metronome
            // included when it goes there.
            if (current != nullptr) {
                current->apply_main_volume(left_.data(), right_.data(), count, ramp_frames_);
            }
            // Main's level is of what its fader leaves (MIX-5).
            main_meter_.add(left_.data(), right_.data(), count);
        }
        for (std::size_t c = 0; c < block.outputs.size(); ++c) {
            float* output = block.outputs[c] + done;
            if (main.contains(static_cast<std::uint32_t>(c)) && capacity != 0) {
                const double* sum = c == main.left ? left_.data() : right_.data();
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
        // The tracks' own hardware outputs add to what is there (TRK-21).
        if (current != nullptr && capacity != 0) {
            current->add_hardware(block.outputs, done, count);
        }
        // CV outputs carry only their voltage, whatever else was written there
        // (CV-1, CV-5): the same value on every frame, unfiltered, or on a
        // dynamic line the voltage of each frame.
        if (current != nullptr) {
            for (const CvLine& line : current->cv_lines()) {
                if (line.channel < block.outputs.size() && !line.dynamic) {
                    std::fill_n(block.outputs[line.channel] + done, count, line.sample);
                }
            }
            if (capacity != 0) {
                current->render_cv(transport, block.outputs, done, count, seconds_per_frame_);
            }
        }
        done += count;
    }
    if (current != nullptr) {
        for (CvLine& line : current->cv_lines()) {
            if (line.is_clipping() && !line.playing.reported) {
                line.playing.reported = true;
                post_problem({ProblemKind::cv_clipping, line.channel, 0});
            }
        }
        // A plugin that cannot play (PLG-50), and a Device that began to put out a
        // broken signal (SIG-5), once.
        const auto report = [&](Chain& chain) noexcept EVENFLOW_REALTIME {
            while (const std::optional<DeviceId> plugin = chain.take_missing()) {
                post_problem({ProblemKind::missing_plugin, static_cast<std::uint32_t>(*plugin), 0});
            }
            while (const std::optional<DeviceId> device = chain.take_broken()) {
                post_problem({ProblemKind::broken_device, static_cast<std::uint32_t>(*device), 0});
            }
        };
        for (TrackNode& track : current->tracks()) {
            report(track.chain);
            for (SendNode& send : track.sends) {
                if (send.take_broken()) {
                    post_problem({ProblemKind::broken_loop, static_cast<std::uint32_t>(track.id),
                                  static_cast<std::int64_t>(send.to)});
                }
            }
        }
        report(current->main().chain);
    }

    if (capacity != 0) {
        main_level_.publish(main_meter_.take());
    }
    if (current != nullptr) {
        for (TrackNode& track : current->tracks()) {
            track.publish_clips();
        }
    }
}

void Engine::release() noexcept
{
    released_.store(true, std::memory_order_release);
}

void Engine::set_cv_outputs(std::vector<CvOutput> outputs)
{
    set_outputs(main_outputs(), std::move(outputs), hardware_outputs_);
}

void Engine::set_main_outputs(const MainOutputs& main)
{
    set_outputs(main, cv_outputs_, hardware_outputs_);
}

void Engine::set_outputs(const MainOutputs& main, std::vector<CvOutput> outputs,
                         std::vector<HardwareOutput> hardware)
{
    if (main.left == main.right) {
        throw std::invalid_argument("Engine::set_outputs: Main needs two different outputs");
    }
    for (std::size_t n = 0; n < outputs.size(); ++n) {
        const CvOutput& output = outputs[n];
        if (main.contains(output.channel)) {
            throw std::invalid_argument("Engine::set_outputs: a CV output is one of Main's");
        }
        // `!(a && b)` also refuses NaN.
        if (!(output.span_volts > 0.0 && std::isfinite(output.span_volts))) {
            throw std::invalid_argument("Engine::set_outputs: a span is a positive voltage");
        }
        if (!is_valid(output.calibration)) {
            throw std::invalid_argument(
                "Engine::set_outputs: a calibration has a positive gain");
        }
        if (output.test_volts && !std::isfinite(*output.test_volts)) {
            throw std::invalid_argument("Engine::set_outputs: a test level is a voltage");
        }
        if (output.name.empty()) {
            throw std::invalid_argument("Engine::set_outputs: a CV output has a name");
        }
        for (std::size_t other = 0; other < n; ++other) {
            if (outputs[other].name == output.name || outputs[other].channel == output.channel) {
                throw std::invalid_argument(
                    "Engine::set_outputs: a name or a channel is used twice");
            }
        }
    }
    std::vector<std::uint32_t> taken;
    for (std::size_t n = 0; n < hardware.size(); ++n) {
        const HardwareOutput& output = hardware[n];
        if (output.name.empty()) {
            throw std::invalid_argument("Engine::set_outputs: a hardware output has a name");
        }
        for (std::size_t other = 0; other < n; ++other) {
            if (hardware[other].name == output.name) {
                throw std::invalid_argument("Engine::set_outputs: a name is used twice");
            }
        }
        const std::optional<std::uint32_t> left = output.left;
        for (const std::optional<std::uint32_t> channel : {left, output.right}) {
            if (!channel) {
                continue;
            }
            if (std::ranges::find(taken, *channel) != taken.end()
                || std::ranges::find(outputs, *channel, &CvOutput::channel) != outputs.end()) {
                throw std::invalid_argument(
                    "Engine::set_outputs: a hardware output's channel is another's or CV");
            }
            taken.push_back(*channel);
        }
    }
    // Main first: until the graph compiled here plays, what is written to a CV
    // output covers Main, and Main has left the channels that become CV.
    main_outputs_.store(main, std::memory_order_relaxed);
    cv_outputs_ = std::move(outputs);
    hardware_outputs_ = std::move(hardware);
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

namespace {
// Refuses MIDI ports without a name, or with the same one.
template <typename Ports, typename NameOf>
void require_port_names(const Ports& ports, NameOf name_of, const std::string& caller)
{
    for (auto port = ports.begin(); port != ports.end(); ++port) {
        const std::string& name = std::invoke(name_of, *port);
        if (name.empty()) {
            throw std::invalid_argument(caller + ": a MIDI port has a name");
        }
        if (std::ranges::find(ports.begin(), port, name, name_of) != port) {
            throw std::invalid_argument(caller + ": a name is used twice");
        }
    }
}

template <class Port>
void require_offsets(const std::vector<Port>& ports, const std::string& caller)
{
    for (const Port& port : ports) {
        if (!(std::abs(port.offset_ms) <= max_midi_offset_ms)) { // NaN is refused too
            throw std::invalid_argument(caller + ": an offset is out of range");
        }
    }
}

} // namespace

void Engine::set_midi_outputs(std::vector<MidiOutputPort> ports)
{
    require_port_names(ports, &MidiOutputPort::name, "Engine::set_midi_outputs");
    require_offsets(ports, "Engine::set_midi_outputs");
    midi_outputs_ = std::move(ports);
    if (compiled_project_) {
        compile(*compiled_project_);
    }
}

void Engine::set_midi_inputs(std::vector<MidiInputPort> ports)
{
    require_port_names(ports, &MidiInputPort::name, "Engine::set_midi_inputs");
    require_offsets(ports, "Engine::set_midi_inputs");
    if (ports.size() > max_midi_inputs) {
        throw std::invalid_argument("Engine::set_midi_inputs: too many MIDI input ports");
    }
    if (std::ranges::count(ports, true, &MidiInputPort::sync) > 1) {
        throw std::invalid_argument("Engine::set_midi_inputs: there is one clock source at most");
    }
    midi_inputs_ = std::move(ports);
    if (compiled_project_) {
        compile(*compiled_project_);
    }
}

bool Engine::follows_clock() const noexcept
{
    return std::ranges::any_of(midi_inputs_, &MidiInputPort::sync);
}

void Engine::set_selected_track(std::optional<TrackId> track) noexcept
{
    selected_track_.store(static_cast<std::uint64_t>(track.value_or(TrackId{})),
                          std::memory_order_relaxed);
}

bool Engine::cv_clipping(std::uint32_t channel) const noexcept
{
    const RenderGraph* graph = graphs_.seen_playing();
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

bool Engine::cv_level_clipping(DeviceId device) const noexcept
{
    const RenderGraph* graph = graphs_.seen_playing();
    if (graph == nullptr) {
        return false;
    }
    const auto& levels = graph->cv_levels();
    const auto found = std::ranges::find(levels, device, &CvLevelNode::id);
    return found != levels.end() && graph->cv_lines()[found->line].is_clipping();
}

std::vector<PluginParameter> Engine::plugin_parameters(DeviceId device)
{
    const std::shared_ptr<HostedPlugin> plugin = plugins_.find(device);
    if (plugin == nullptr) {
        return {};
    }
    try {
        std::vector<PluginParameter> parameters = plugin->sandbox().parameters(plugin->slot());
        for (const ParameterValue& held : plugin->parameters().held_values()) {
            const auto found =
                std::ranges::find(parameters, held.parameter, &PluginParameter::id);
            if (found != parameters.end()) {
                found->value = held.value;
            }
        }
        return parameters;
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
    return plugin->parameters().set(parameter, value);
}

std::vector<DevicePluginEdit> Engine::take_plugin_edits()
{
    return plugins_.take_edits();
}

std::optional<PluginParameter> Engine::plugin_parameter(DeviceId device,
                                                        std::uint32_t parameter) const
{
    const std::shared_ptr<HostedPlugin> plugin = plugins_.find(device);
    const PluginParameter* const found =
        plugin != nullptr ? plugin->parameters().find(parameter) : nullptr;
    return found != nullptr ? std::optional(*found) : std::nullopt;
}

void Engine::open_plugin_editor(DeviceId device, const std::string& title, std::uint64_t owner)
{
    const std::shared_ptr<HostedPlugin> plugin = plugins_.find(device);
    if (plugin == nullptr) {
        throw SandboxError("the plugin is not loaded");
    }
    plugin->sandbox().open_editor(plugin->slot(), title, owner);
}

void Engine::close_plugin_editor(DeviceId device)
{
    if (plugin_editor_state(device) != PluginEditorState::closed) {
        const std::shared_ptr<HostedPlugin> plugin = plugins_.find(device);
        plugin->sandbox().close_editor(plugin->slot());
    }
}

void Engine::title_plugin_editor(DeviceId device, const std::string& title)
{
    if (plugin_editor_state(device) != PluginEditorState::closed) {
        const std::shared_ptr<HostedPlugin> plugin = plugins_.find(device);
        plugin->sandbox().title_editor(plugin->slot(), title);
    }
}

std::vector<DeviceId> Engine::plugin_editors() const
{
    return plugins_.editors();
}

PluginEditorState Engine::plugin_editor_state(DeviceId device) const
{
    const std::shared_ptr<HostedPlugin> plugin = plugins_.find(device);
    return plugin != nullptr ? plugin->sandbox().editor_state(plugin->slot())
                             : PluginEditorState::closed;
}

void Engine::show_plugin_editors(bool show)
{
    plugins_.show_editors(show);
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
        std::optional<std::string> bytes = plugin->sandbox().save_state(plugin->slot());
        if (!bytes) {
            return std::nullopt;
        }
        return write_plugin_state({.bytes = std::move(*bytes),
                                   .values = plugin->parameters().held_values()});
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

std::vector<DeviceId> Engine::crashed_plugins() const
{
    return plugins_.crashed();
}

bool Engine::reload_plugins(std::vector<PluginReload> plugins)
{
    bool any = false;
    for (PluginReload& plugin : plugins) {
        any = plugins_.reload(std::move(plugin)) || any;
    }
    if (any && compiled_project_) {
        compile(*compiled_project_);
    }
    return any;
}

bool Engine::poll_plugins()
{
    if (!plugins_.collect_changes() || !compiled_project_) {
        return false;
    }
    compile(*compiled_project_);
    return true;
}

bool Engine::wait_for_plugin_loads(std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        (void)poll_plugins();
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
    block_renderer_->set_plugin_wait(hosting.wait);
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

void Engine::convert_clips(const Project& project)
{
    if (device_rate_ == 0) {
        return;
    }
    std::vector<std::shared_ptr<const AudioData>> sources;
    for (const Track& track : project.tracks()) {
        for (const Slot& slot : track.slots) {
            if (!slot.clip || !slot.clip->audio
                || slot.clip->audio->sample_rate() == device_rate_) {
                continue;
            }
            const std::shared_ptr<const AudioData>& audio = slot.clip->audio;
            if (std::ranges::find(converted_, audio, &Converted::source) == converted_.end()
                && std::ranges::find(sources, audio) == sources.end()) {
                sources.push_back(audio);
            }
        }
    }
    std::vector<std::shared_ptr<const AudioData>> results = resample_all(sources, device_rate_);
    for (std::size_t n = 0; n < sources.size(); ++n) {
        converted_.push_back(Converted{
            .source = std::move(sources[n]), .audio = std::move(results[n]), .used = false});
    }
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
    convert_clips(project);
    // Loads that finished since are in this graph.
    (void)plugins_.collect_changes();
    if (plugin_state_folders_.empty()) {
        plugins_.set_state_folders({project.folder() / "state"});
    }
    plugins_.begin_compile(device_rate_, static_cast<std::uint32_t>(left_.size()));
    auto graph = std::make_unique<RenderGraph>(
        project,
        [this](const std::shared_ptr<const AudioData>& audio) { return at_device_rate(audio); },
        cv_outputs_, midi_outputs_, midi_inputs_, device_rate_,
        [this](const PluginDevice& plugin) { return plugins_.resolve(plugin); },
        [this](TrackId track, const PitchSetting& pitch) { return stretchers_for(track, pitch); },
        hardware_outputs_);
    graph->reserve_block(left_.size(), device_block_frames_);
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
    compensated_latency_ = graph->latency();
    graphs_.offer(std::move(graph));
}

namespace {

// Whether an effect setting that is not a Destination and so fixes the compiled
// graph's latency changed (FX-7): such an edit needs a new graph.
template <typename Devices>
bool latency_setting_changed_in(const Devices& before, const Devices& after)
{
    for (const Device& old_device : before) {
        const auto* const old_effect = std::get_if<EffectDevice>(&old_device);
        if (old_effect == nullptr) {
            continue;
        }
        const auto found = std::ranges::find(after, old_effect->id, id_of);
        const auto* const new_effect =
            found != after.end() ? std::get_if<EffectDevice>(&*found) : nullptr;
        if (new_effect == nullptr || new_effect->effect != old_effect->effect) {
            continue;
        }
        const std::span<const EffectSetting> settings =
            effect_type(old_effect->effect).settings;
        for (std::size_t n = 0; n < settings.size() && n < old_effect->values.size()
                                   && n < new_effect->values.size();
             ++n) {
            if (!settings[n].modulated && old_effect->values[n] != new_effect->values[n]) {
                return true;
            }
        }
    }
    return false;
}

bool latency_setting_changed(const Project& before, const Project& after)
{
    if (latency_setting_changed_in(before.main().devices, after.main().devices)) {
        return true;
    }
    for (const Track& track : before.tracks()) {
        const auto found = std::ranges::find(after.tracks(), track.id, &Track::id);
        if (found != after.tracks().end()
            && latency_setting_changed_in(track.devices, found->devices)) {
            return true;
        }
    }
    return false;
}

} // namespace

void Engine::update_mixer(const Project& project)
{
    // A setting that fixes a compiled graph's latency (FX-7) needs a new graph
    // rather than a new value on the one playing.
    if (compiled_project_ && latency_setting_changed(*compiled_project_, project)) {
        compiled_project_ = project;
        compile(project);
        return;
    }
    // The copy a new device rate recompiles from (prepare()) keeps up too.
    if (compiled_project_) {
        compiled_project_->take_mixer_from(project);
    }
    // The first visited is the one that will play, if not yet.
    const RenderGraph* latest = nullptr;
    bool complete = true;
    graphs_.for_each_latest([&](RenderGraph& graph) {
        graph.set_mixer(project);
        if (latest == nullptr) {
            latest = &graph;
            complete = !compiled_project_ || graph.has_sends_of(*compiled_project_);
        }
    });
    if (!complete) {
        compile(*compiled_project_);
    }
}

bool Engine::launch_clip(TrackId track, ClipId clip) noexcept
{
    // A launch while stopped starts the transport (TR-3), or waits for the clock
    // source to do so. The play command
    // goes first, so the audio thread sees it no later than the launch, or
    // at worst one block later (see deferred_).
    if (!transport_.play_for_launch()) {
        return false;
    }
    return commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::launch, .track = track, .clip = clip});
}

bool Engine::launch_scene(SceneId scene) noexcept
{
    if (!transport_.play_for_launch()) {
        return false;
    }
    return commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::launch_scene, .scene = scene});
}

bool Engine::launch_group(TrackId group, SceneId scene) noexcept
{
    if (!transport_.play_for_launch()) {
        return false;
    }
    return commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::launch_group, .track = group, .scene = scene});
}

bool Engine::stop_track(TrackId track) noexcept
{
    return commands_.try_push(ClipCommand{.kind = ClipCommand::Kind::stop, .track = track});
}

void Engine::reclaim() noexcept
{
    graphs_.reclaim();
}

TrackPlayback Engine::playback(TrackId track) const noexcept
{
    const RenderGraph* graph = graphs_.seen_playing();
    const TrackNode* node = graph != nullptr ? graph->find(track) : nullptr;
    if (node == nullptr) {
        return {};
    }
    TrackPlayback playback;
    if (const std::uint64_t clip = node->playing.clip.read()) {
        playback.clip = ClipId{clip};
        playback.progress = node->playing.progress.read();
    }
    if (const std::uint64_t pending = node->playing.pending.read()) {
        playback.pending = ClipId{pending};
    }
    return playback;
}

LevelReading Engine::track_level(TrackId track) noexcept
{
    RenderGraph* graph = graphs_.seen_playing();
    TrackNode* node = graph != nullptr ? graph->find(track) : nullptr;
    return node != nullptr ? node->playing.level.read() : LevelReading{};
}

std::optional<double> Engine::modulated_volume_db(TrackId track) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    const std::optional<double> gain =
        graph != nullptr ? graph->modulated(TrackVolumeDestination{track}) : std::nullopt;
    return gain ? std::optional<double>(gain_to_db(*gain)) : std::nullopt;
}

std::optional<double> Engine::modulated_pan(TrackId track) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->modulated(TrackPanDestination{track}) : std::nullopt;
}

std::optional<double> Engine::modulated_send_db(TrackId track, TrackId to) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    const std::optional<double> gain =
        graph != nullptr ? graph->modulated(SendLevelDestination{track, to}) : std::nullopt;
    return gain ? std::optional<double>(gain_to_db(*gain)) : std::nullopt;
}

std::optional<bool> Engine::modulated_mute(TrackId track) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    const std::optional<double> mute =
        graph != nullptr ? graph->modulated(TrackMuteDestination{track}) : std::nullopt;
    return mute ? std::optional<bool>(*mute >= 0.5) : std::nullopt;
}

std::optional<double> Engine::modulated_cv_level(DeviceId device) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->modulated(CvLevelDestination{device}) : std::nullopt;
}

std::optional<double> Engine::modulated_strength(AmountId amount) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->modulated(AmountDestination{amount}) : std::nullopt;
}

std::optional<double> Engine::modulated_parameter(DeviceId device,
                                                  std::uint32_t parameter) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->modulated(PluginParameterDestination{device, parameter})
                            : std::nullopt;
}

std::optional<double>
Engine::modulated_effect_setting(const EffectSettingDestination& setting) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->modulated_setting(setting) : std::nullopt;
}

std::optional<EffectReading> Engine::effect_readings(DeviceId device) noexcept
{
    RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->effect_readings(device) : std::nullopt;
}

std::optional<double> Engine::modulated_voice_pitch(DeviceId device, std::size_t voice) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->modulated(VoicePitchDestination{device, voice})
                            : std::nullopt;
}

void Engine::post_problem(const Problem& problem) noexcept EVENFLOW_REALTIME
{
    if (!problems_.try_push(problem)) {
        dropped_problems_.fetch_add(1, std::memory_order_relaxed);
    }
}

void Engine::apply_commands(const TransportBlock& transport) noexcept EVENFLOW_REALTIME
{
    // While launches wait for the clock source, the tracks keep them.
    const bool playing = transport.playing() || transport.launches_wait();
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
    RenderGraph* const graph = graphs_.playing();
    if (graph == nullptr) {
        return;
    }
    const std::optional<Tick> asked =
        transport.playing() ? std::optional(transport.first_tick()) : std::nullopt;
    switch (command.kind) {
    case ClipCommand::Kind::launch: graph->launch_clip(command.track, command.clip, asked); break;
    case ClipCommand::Kind::stop: graph->stop_track(command.track, asked); break;
    case ClipCommand::Kind::launch_scene: graph->launch_scene(command.scene, asked); break;
    case ClipCommand::Kind::launch_group:
        graph->launch_group(command.track, command.scene, asked);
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
        RenderGraph* const graph = graphs_.playing();
        TrackNode* const track = graph != nullptr ? graph->find(command->track) : nullptr;
        if (track != nullptr && track->kind == TrackKind::midi) {
            track->playing.previews.play(command->pitch, command->velocity, preview_frames_);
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
        RenderGraph* const graph = graphs_.playing();
        TrackNode* const track = graph != nullptr ? graph->find(command->track) : nullptr;
        if (track != nullptr && track->pitch_gate != nullptr) {
            track->pitch_gate->voices.set_bend(command->bend);
        }
    }
}

bool Engine::retrigger_lfo(ModulatorId lfo) noexcept
{
    return retriggers_.try_push(lfo);
}

void Engine::apply_retriggers() noexcept EVENFLOW_REALTIME
{
    while (const auto lfo = retriggers_.try_pop()) {
        if (RenderGraph* const graph = graphs_.playing()) {
            graph->retrigger(*lfo);
        }
    }
}

} // namespace evenflow::engine
