// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/timeline_export.hpp>

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include "live_capture.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <variant>

namespace evenflow::engine {
namespace {

// How long the part is, in samples.
double length_of(const TempoMap& song, Tick from, Tick to, double sample_rate)
{
    return (song.seconds_at(static_cast<double>(to)) - song.seconds_at(static_cast<double>(from)))
           * sample_rate;
}

// The samples of a part of that length are those on its first tick or after, and before its end.
std::uint64_t samples_in(double length)
{
    // A millionth of a sample is the rounding of the sum, not one more sample.
    return static_cast<std::uint64_t>(std::max(1.0, std::ceil(length - 1e-6)));
}

// Below -90 dBFS.
constexpr float quiet = 3.1622776e-5F;

// A file being written: where its sound comes out, and what of it has yet to be written.
struct Output {
    std::unique_ptr<AudioFileWriter> file;
    std::uint32_t left = 0;
    std::uint64_t early = 0; // frames to leave out before the first
    std::vector<float> samples[2];

    void take(const RenderedChannels& block)
    {
        const auto skipped =
            static_cast<std::size_t>(std::min<std::uint64_t>(early, block[left].size()));
        early -= skipped;
        for (std::uint32_t side = 0; side < 2; ++side) {
            const std::vector<float>& from = block[left + side];
            samples[side].insert(samples[side].end(),
                                 from.begin() + static_cast<std::ptrdiff_t>(skipped), from.end());
        }
    }
    void write(std::size_t frames)
    {
        file->write(std::span(samples[0]).first(frames), std::span(samples[1]).first(frames));
        for (std::vector<float>& side : samples) {
            side.erase(side.begin(), side.begin() + static_cast<std::ptrdiff_t>(frames));
        }
    }
};

bool is_outboard_input(std::span<const Outboard> outboards, const HardwareInput& input)
{
    return std::ranges::any_of(outboards, [&input](const Outboard& outboard) {
        return std::ranges::count(outboard.inputs, input.left) > 0
               || (input.right && std::ranges::count(outboard.inputs, *input.right) > 0);
    });
}

// Whether what a track hears of the device is of an Outboard.
bool hears_outboard(const Track& track, std::span<const HardwareInput> inputs,
                    std::span<const Outboard> outboards)
{
    const auto from = std::ranges::find(inputs, track.audio_input.hardware, &HardwareInput::name);
    return track.kind == TrackKind::audio && !track.audio_input.hardware.empty()
           && track.audio_input.monitor == InputMonitor::on && from != inputs.end()
           && is_outboard_input(outboards, *from);
}

} // namespace

bool sounds_through_hardware(const Device& device)
{
    if (const auto* const effect = std::get_if<EffectDevice>(&device)) {
        const EffectType& type = effect_type(effect->effect);
        return effect->enabled && type.hardware && effect->cables.input.has_value()
               && (type.instrument || effect->cables.output.has_value());
    }
    const auto* const gates = std::get_if<PitchGateDevice>(&device);
    return gates != nullptr && gates->audio_input.has_value();
}

std::vector<TrackId> tracks_from_hardware(const Project& project,
                                          std::span<const HardwareInput> inputs,
                                          std::span<const Outboard> outboards)
{
    std::vector<TrackId> found;
    const auto look_on = [&](const Track& track) {
        bool through = hears_outboard(track, inputs, outboards);
        for_each_device(track.devices, [&through](const Device& device) {
            through = through || sounds_through_hardware(device);
        });
        if (through) {
            found.push_back(track.id);
        }
    };
    for (const Track& track : project.tracks()) {
        look_on(track);
    }
    look_on(project.main());
    return found;
}

std::vector<TrackId> tracks_to_export(const Project& project, bool inside_groups)
{
    std::vector<TrackId> found;
    for (const Track& track : project.tracks()) {
        if (inside_groups || !track.group) {
            found.push_back(track.id);
        }
    }
    return found;
}

// The files of an export while they are written, and how much of the sound is for them.
class TimelineExport::Files {
public:
    Files(const TempoMap& song, const ExportSettings& settings)
        : settings_(settings),
          length_(length_of(song, settings.from, settings.to, settings.sample_rate)),
          frames_(settings.as_loop ? static_cast<std::uint64_t>(std::max(1.0, std::round(length_)))
                                   : samples_in(length_)),
          most_(settings.tail && !settings.as_loop
                    ? frames_
                          + static_cast<std::uint64_t>(std::max(
                              0.0, std::round(*settings.tail
                                              * static_cast<double>(settings.sample_rate))))
                    : frames_)
    {
        for (const ExportFile& file : settings.files) {
            outputs.push_back(
                {.file = std::make_unique<AudioFileWriter>(file.path, settings.sample_rate,
                                                           settings.format,
                                                           static_cast<std::uint32_t>(
                                                               outputs.size())),
                 .samples = {}});
        }
    }

    std::vector<Output> outputs;

    // Its first time round is not kept.
    [[nodiscard]] std::uint64_t left_out() const
    {
        return settings_.as_loop ? samples_in(length_) : 0;
    }
    // Writes what there is to write of a block. False once the files have all.
    bool add(const RenderedChannels& block)
    {
        const auto fade =
            static_cast<std::uint64_t>(0.01 * static_cast<double>(settings_.sample_rate));
        std::uint64_t ready = most_ - done_;
        for (Output& output : outputs) {
            output.take(block);
            ready = std::min<std::uint64_t>(ready, output.samples[0].size());
        }
        std::size_t count = 0;
        for (; count < ready; ++count, ++done_) {
            if (done_ < frames_) {
                continue;
            }
            // The noise of gear is never quiet (EXP-19).
            if (still_ >= settings_.sample_rate && settings_.on_device == nullptr) {
                break; // nothing sounds any more
            }
            const bool sounds = std::ranges::any_of(outputs, [count](const Output& output) {
                return std::abs(output.samples[0][count]) >= quiet
                       || std::abs(output.samples[1][count]) >= quiet;
            });
            still_ = sounds ? 0 : still_ + 1;
            if (most_ - done_ <= fade) {
                // It still sounds where it has to end.
                const float part =
                    static_cast<float>(most_ - done_ - 1) / static_cast<float>(fade);
                for (Output& output : outputs) {
                    output.samples[0][count] *= part;
                    output.samples[1][count] *= part;
                }
            }
        }
        for (Output& output : outputs) {
            output.write(count);
        }
        return count == ready && done_ < most_;
    }
    // How much of the range is written, from 0 to 1.
    [[nodiscard]] double progress() const
    {
        return std::min(1.0, static_cast<double>(done_) / static_cast<double>(frames_));
    }
    // With the tail.
    [[nodiscard]] std::uint64_t frames_in_all() const { return most_; }
    // Puts all of them in their places, once all are complete.
    [[nodiscard]] std::vector<Written> finish()
    {
        for (Output& output : outputs) {
            output.file->complete();
        }
        std::vector<Written> written;
        for (Output& output : outputs) {
            output.file->finish();
            written.push_back({.clipped = output.file->clipped(),
                               .peak = output.file->peak(),
                               .frames = output.file->frames()});
        }
        return written;
    }

private:
    const ExportSettings& settings_;
    double length_; // in samples
    std::uint64_t frames_;
    std::uint64_t most_;
    std::uint64_t done_ = 0;
    std::uint64_t still_ = 0; // for how long all of them have been quiet
};

struct TimelineExport::LiveDevice {
    Engine::DeviceSetup setup;
    std::uint64_t run = 0;           // Engine::device_runs()
    std::uint64_t standing_from = 0; // Engine::device_frames()
};

TimelineExport::TimelineExport(Project project, ExportSettings settings)
    : project_(std::move(project)), settings_(std::move(settings))
{
    if (settings_.on_device != nullptr) {
        Engine& device = *settings_.on_device;
        live_ = std::make_unique<LiveDevice>(LiveDevice{.setup = device.device_setup(),
                                                        .run = device.device_runs(),
                                                        .standing_from = device.device_frames()});
        settings_.sample_rate =
            static_cast<std::uint32_t>(std::lround(live_->setup.format.sample_rate));
        settings_.block_frames = live_->setup.format.max_block_frames;
        // Live input that is of no Outboard is not in it (EXP-2).
        std::vector<TrackId> closed;
        for (const Track& track : project_.tracks()) {
            if (track.kind == TrackKind::audio && !track.audio_input.hardware.empty()
                && !hears_outboard(track, live_->setup.connections.hardware_inputs,
                                   live_->setup.connections.outboards)) {
                closed.push_back(track.id);
            }
        }
        for (const TrackId track : closed) {
            project_.set_input_monitor(track, InputMonitor::off);
        }
    }
    if (settings_.files.empty() || settings_.from < 0 || settings_.to <= settings_.from
        || settings_.sample_rate == 0 || settings_.block_frames == 0
        || (settings_.as_loop && !LoopRange{settings_.from, settings_.to}.valid())) {
        throw std::invalid_argument("TimelineExport: nothing to render");
    }
    thread_ = std::thread([this] { run(); });
}

TimelineExport::~TimelineExport()
{
    cancel();
    thread_.join();
}

void TimelineExport::run() noexcept
{
    State end = State::failed;
    try {
        end = live_ ? play_on_device() : render();
    } catch (const std::exception& error) {
        failure_ = error.what();
    }
    state_.store(end, std::memory_order_release);
}

std::string TimelineExport::names_of(const std::vector<DeviceId>& devices) const
{
    std::string names;
    for (const Track& track : project_.tracks()) {
        for_each_device(track.devices, [&](const Device& device) {
            const auto* const plugin = std::get_if<PluginDevice>(&device);
            if (plugin != nullptr
                && std::find(devices.begin(), devices.end(), plugin->id) != devices.end()) {
                names += (names.empty() ? "\"" : ", \"") + plugin->name + "\" on \"" + track.name
                         + "\"";
            }
        });
    }
    return names;
}

void TimelineExport::set_up(Engine& engine)
{
    project_.set_loops(settings_.as_loop);
    if (settings_.as_loop) {
        project_.set_loop_range({settings_.from, settings_.to});
    } else {
        engine.stop_at(settings_.to);
    }
    settings_.hosting.loading = PluginLoading::background; // so that it can be cancelled
    engine.plugins().set_hosting(settings_.hosting);
    for (auto& [device, states] : settings_.plugin_states) {
        engine.plugins().start_with(device, std::move(states));
    }
    engine.transport().set_tempo(project_.tempo());
    engine.transport().set_time_signature(project_.time_signature());
}

void TimelineExport::begin_playing(Engine& engine) const
{
    if (settings_.launch) {
        (void)engine.launch_clip(settings_.launch->track, settings_.launch->clip);
    } else {
        (void)engine.transport().play();
    }
}

bool TimelineExport::wait_for_plugins(Engine& engine)
{
    while (!engine.wait_for_plugin_loads(std::chrono::milliseconds(50))) {
        if (cancelled_.load(std::memory_order_relaxed)) {
            return false;
        }
    }
    return true;
}

void TimelineExport::leave_out_latency(const Engine& engine, Files& files) const
{
    for (std::size_t n = 0; n < files.outputs.size(); ++n) {
        const std::optional<TrackId> track = settings_.files[n].track;
        files.outputs[n].early = files.left_out()
                                 + (track ? engine.output_latency(*track)
                                          : engine.compensated_latency());
    }
}

TimelineExport::State TimelineExport::render()
{
    // First, so that a folder that takes no file is known before anything loads.
    Files files(project_.tempo_map(), settings_);
    const auto engine = std::make_unique<Engine>();
    engine->set_render_threads(settings_.render_threads);
    settings_.hosting.offline = true;
    settings_.hosting.wait = settings_.plugin_limit;

    // Main has the first two channels to itself, and each other output its own.
    std::uint32_t channels = 2;
    for (HardwareOutput& output : settings_.hardware) {
        output.left = channels++;
        if (output.right) {
            output.right = channels++;
        }
    }
    engine->connect({.main = {.left = 0, .right = 1}, .hardware_outputs = settings_.hardware});
    std::vector<Engine::TrackOutput> tracks;
    for (std::size_t n = 0; n < files.outputs.size(); ++n) {
        if (const std::optional<TrackId> track = settings_.files[n].track) {
            files.outputs[n].left = channels;
            tracks.push_back({.track = *track,
                              .left = channels,
                              .right = channels + 1,
                              .before_strip = settings_.files[n].before_strip});
            channels += 2;
        }
    }
    engine->set_track_outputs(std::move(tracks));
    set_up(*engine);
    engine->set_stops_at_places(false);

    OfflineRenderer renderer(*engine, {.sample_rate = static_cast<double>(settings_.sample_rate),
                                       .max_block_frames = settings_.block_frames,
                                       .output_channels = channels});
    engine->update(project_);
    if (!wait_for_plugins(*engine)) {
        return State::cancelled;
    }
    state_.store(State::rendering, std::memory_order_release);

    (void)engine->transport().locate(settings_.from);
    begin_playing(*engine);
    leave_out_latency(*engine, files);
    for (bool more = true; more;) {
        if (cancelled_.load(std::memory_order_relaxed)) {
            return State::cancelled;
        }
        const auto began = std::chrono::steady_clock::now();
        const RenderedChannels block = renderer.render(settings_.block_frames);
        while (const std::optional<Problem> problem = engine->pop_problem()) {
            if (problem->kind == ProblemKind::sandbox_late) {
                const std::string names = names_of(engine->plugins().running_now());
                throw std::runtime_error((names.empty() ? std::string("A plugin") : names)
                                         + " crashed or did not answer.");
            }
        }
        more = files.add(block);
        progress_.store(files.progress(), std::memory_order_relaxed);
        if (const double rests = rests_.load(std::memory_order_relaxed); rests > 0.0) {
            constexpr std::chrono::duration<double> longest{0.1}; // it is to hear cancel() soon
            const std::chrono::duration<double> worked = std::chrono::steady_clock::now() - began;
            std::this_thread::sleep_for(std::min(rests * worked, longest));
        }
    }
    written_ = files.finish();
    return State::done;
}

namespace {

// Has an engine play on a device in place of the one that does, for as long as there is this.
class Lent {
public:
    Lent(Engine& device, Engine& plays, LiveCapture& guest) : device_(device), plays_(plays)
    {
        device_.lend_device(guest);
    }
    ~Lent()
    {
        // Its next block ends every note, and leaves all outputs at 0 V.
        plays_.release();
        const std::uint64_t from = device_.device_frames();
        for (int tries = 0; tries < 100 && device_.device_is_lent(); ++tries) {
            if (device_.device_frames() > from + 2 * std::uint64_t{plays_.device_block_frames()}) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        device_.take_device_back();
    }
    Lent(const Lent&) = delete;
    Lent& operator=(const Lent&) = delete;
    Lent(Lent&&) = delete;
    Lent& operator=(Lent&&) = delete;

private:
    Engine& device_;
    Engine& plays_;
};

// Has an engine that stands play for so long into nowhere, so that it has what it is to play.
void run_idle(Engine& engine, const AudioFormat& format, std::size_t frames)
{
    const std::vector<float> silence(format.max_block_frames, 0.0F);
    std::vector<std::vector<float>> sound(format.output_channels,
                                          std::vector<float>(format.max_block_frames));
    const std::vector<const float*> inputs(format.input_channels, silence.data());
    std::vector<float*> outputs;
    for (std::vector<float>& channel : sound) {
        outputs.push_back(channel.data());
    }
    std::vector<MidiBuffer> midi(format.midi_output_ports);
    std::vector<MidiBuffer*> midi_outputs;
    for (MidiBuffer& port : midi) {
        midi_outputs.push_back(&port);
    }
    for (std::size_t done = 0; done < frames; done += format.max_block_frames) {
        engine.process({.inputs = inputs,
                        .outputs = outputs,
                        .frames = format.max_block_frames,
                        .midi_outputs = midi_outputs,
                        .midi_inputs = {}});
    }
}

} // namespace

TimelineExport::State TimelineExport::play_on_device()
{
    using namespace std::chrono_literals;
    constexpr double standing_seconds = 1.0; // EXP-18
    constexpr double room_seconds = 5.0;     // for a disk that stands still
    constexpr const char* gone = "The audio device went away.";
    Engine& device = *settings_.on_device;
    Files files(project_.tempo_map(), settings_);
    const auto engine = std::make_unique<Engine>();
    engine->take_setup(live_->setup);
    settings_.hosting.offline = false;

    // Main and the tracks also go to channels that the device does not have.
    AudioFormat format = live_->setup.format;
    std::vector<Engine::TrackOutput> tracks;
    for (std::size_t n = 0; n < files.outputs.size(); ++n) {
        files.outputs[n].left = format.output_channels;
        tracks.push_back({.track = settings_.files[n].track.value_or(main_track),
                          .left = format.output_channels,
                          .right = format.output_channels + 1,
                          .before_strip = settings_.files[n].before_strip});
        format.output_channels += 2;
    }
    engine->set_track_outputs(std::move(tracks));
    set_up(*engine);
    engine->prepare(format);
    engine->update(project_);
    if (!wait_for_plugins(*engine)) {
        return State::cancelled;
    }
    (void)engine->transport().locate(settings_.from);
    engine->wait_for_disk(true);
    const auto rate = static_cast<double>(settings_.sample_rate);
    run_idle(*engine, format, static_cast<std::size_t>(rate));
    engine->wait_for_disk(false);
    while (engine->pop_problem()) {
    }
    engine->update_anew(project_);
    begin_playing(*engine);
    leave_out_latency(*engine, files);

    LiveCapture capture(*engine, device.performance(), format,
                        static_cast<std::uint32_t>(2 * files.outputs.size()),
                        static_cast<std::size_t>(room_seconds * rate));
    const auto device_ran = [&] { return device.device_runs() == live_->run; };
    const auto standing = static_cast<std::uint64_t>(standing_seconds * rate);
    while (device.device_frames() < live_->standing_from + standing) {
        if (cancelled_.load(std::memory_order_relaxed)) {
            return State::cancelled;
        }
        if (!device_ran()) {
            throw std::runtime_error(gone);
        }
        std::this_thread::sleep_for(5ms);
    }

    // Where in the song a frame is that was played.
    const TempoMap& song = project_.tempo_map();
    const double begins = song.seconds_at(static_cast<double>(settings_.from));
    const double lasts = song.seconds_at(static_cast<double>(settings_.to)) - begins;
    const auto spoil = [&](Spoilt::By by, std::uint64_t frame) {
        double at = static_cast<double>(frame) / rate;
        at = settings_.as_loop ? std::fmod(at, lasts) : std::min(at, lasts);
        const auto tick = static_cast<Tick>(song.tick_at(begins + at));
        spoilt_.push_back({.by = by, .at = tick});
    };
    state_.store(State::rendering, std::memory_order_release);
    {
        const Lent lent(device, *engine, capture);
        RenderedChannels block(format.output_channels);
        for (bool more = true; more;) {
            if (cancelled_.load(std::memory_order_relaxed)) {
                return State::cancelled;
            }
            if (!device_ran() || !device.device_is_lent()) {
                throw std::runtime_error(gone);
            }
            if (capture.overflowed()) {
                throw std::runtime_error("The disk did not keep up.");
            }
            while (const auto dropout = capture.take_dropout()) {
                spoil(Spoilt::By::dropout, *dropout);
            }
            while (const std::optional<Problem> problem = engine->pop_problem()) {
                if (problem->kind == ProblemKind::slow_disk) {
                    spoil(Spoilt::By::slow_disk, capture.played());
                } else if (problem->kind == ProblemKind::sandbox_late) {
                    spoil(Spoilt::By::dropout, capture.played());
                }
            }
            (void)engine->poll_plugins();
            if (const auto crashed = engine->plugins().crashed(); !crashed.empty()) {
                throw std::runtime_error(names_of(crashed) + " crashed.");
            }
            for (std::vector<float>& channel : block) {
                channel.clear();
            }
            if (capture.read(block, static_cast<std::size_t>(rate / 4.0)) == 0) {
                std::this_thread::sleep_for(5ms);
                continue;
            }
            more = files.add(block);
            progress_.store(files.progress(), std::memory_order_relaxed);
        }
    }
    written_ = files.finish();
    return State::done;
}

} // namespace evenflow::engine
