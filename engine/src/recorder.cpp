// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/recorder.hpp>

#include <evenflow/engine/engine.hpp>

#include "render_graph.hpp"
#include "sound_takes.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace evenflow::engine {
namespace {

// The device's frame on which a tick of the block, or its end, is rendered.
std::uint64_t frame_of(const TransportBlock& block, std::uint64_t part_frame, Tick tick) noexcept
    EVENFLOW_REALTIME
{
    return part_frame + static_cast<std::uint64_t>(block.rate().samples_until(block.start(), tick));
}

// The track of the Project with this id, or null.
const Track* find_track(const std::optional<Project>& project, TrackId id)
{
    if (!project) {
        return nullptr;
    }
    const auto found = std::ranges::find(project->tracks(), id, &Track::id);
    return found != project->tracks().end() ? &*found : nullptr;
}


} // namespace

Recorder::Recorder(Engine& engine) : engine_(engine), sounds_(std::make_unique<SoundTakes>()) {}

Recorder::~Recorder() = default;

void Recorder::prepare(std::size_t block_frames)
{
    sounds_->prepare(block_frames);
}

void Recorder::follow_project(const Project& project, RenderGraph& graph)
{
    std::erase_if(armed_, [&](TrackId id) {
        const auto track = std::ranges::find(project.tracks(), id, &Track::id);
        return track == project.tracks().end() || !track->can_record();
    });
    graph.set_armed(armed_);
}

bool Recorder::can_arm(TrackId id) const
{
    const Track* const track = find_track(engine_.compiled_project_, id);
    if (track == nullptr || !track->can_record()) {
        return false;
    }
    const std::string& input = track->audio_input.hardware;
    return input.empty()
           || std::ranges::find(engine_.connections_.hardware_inputs, input, &HardwareInput::name)
                  != engine_.connections_.hardware_inputs.end();
}

void Recorder::arm(TrackId track, bool armed)
{
    if (armed && !can_arm(track)) {
        throw std::invalid_argument("Recorder::arm: the track has no input to record");
    }
    std::erase(armed_, track);
    if (armed) {
        armed_.push_back(track);
    }
    engine_.graphs_.for_each_latest([this](RenderGraph& graph) { graph.set_armed(armed_); });
    (void)engine_.follow_live();
}

void Recorder::disarm_all()
{
    armed_.clear();
    engine_.graphs_.for_each_latest([](RenderGraph& graph) { graph.set_armed({}); });
    (void)engine_.follow_live();
}

bool Recorder::is_armed(TrackId track) const noexcept
{
    return std::ranges::find(armed_, track) != armed_.end();
}

std::shared_ptr<VoltageTape> Recorder::tape_voltage(const TapedSignal& signal)
{
    tapes_.push_back(std::make_shared<VoltageTape>(signal));
    const auto tape = tapes_.back();
    if (engine_.compiled_project_) {
        engine_.compile(*engine_.compiled_project_);
    }
    return tape;
}

void Recorder::stop_voltage(const std::shared_ptr<VoltageTape>& tape)
{
    if (std::erase(tapes_, tape) > 0 && engine_.compiled_project_) {
        engine_.compile(*engine_.compiled_project_);
    }
}

void Recorder::set_on(bool on) noexcept
{
    if (!on) {
        requested_.store(0, std::memory_order_release);
        return;
    }
    if (is_on()) {
        return;
    }
    overran_.store(false, std::memory_order_relaxed);
    recordings_ = std::max(recordings_ + 1, 1U);
    requested_.store(recordings_, std::memory_order_release);
}

Recorder::State Recorder::state() const noexcept
{
    const bool on = is_on();
    return {.on = on,
            .now = on && now_.load(std::memory_order_acquire),
            .until = until_.load(std::memory_order_acquire),
            .overran = overran_.load(std::memory_order_acquire),
            .adds_notes = adds_notes_.load(std::memory_order_relaxed),
            .told_until = engine_.device_frames()};
}

bool Recorder::end_without_device() noexcept
{
    if (!engine_.released_.load(std::memory_order_seq_cst)
        || engine_.in_block_.load(std::memory_order_seq_cst)) {
        return false;
    }
    return close();
}

std::uint32_t Recorder::taken_channels(TrackId track) const noexcept
{
    const TakenIn from = taken_in(track);
    return from.tracks || from.main || (from.hardware && from.hardware->right) ? 2U
           : from.hardware                                        ? 1U
                                                                  : 0U;
}

std::vector<std::uint32_t> Recorder::taken_hardware(TrackId track) const
{
    std::vector<std::uint32_t> channels;
    if (const auto hardware = taken_in(track).hardware) {
        channels.push_back(hardware->left);
        if (hardware->right) {
            channels.push_back(*hardware->right);
        }
    }
    return channels;
}

std::optional<Recorder::BegunSound> Recorder::record_sound(TrackId track,
                                                       std::shared_ptr<SoundRecorder> recorder,
                                                       std::shared_ptr<RecordedSound> sound,
                                                       std::uint64_t round_trip)
{
    std::unique_ptr<SoundTake> take =
        make_take(track, std::move(recorder), std::move(sound), round_trip);
    if (!take) {
        return std::nullopt;
    }
    const BegunSound begun{.take = take->number, .late = take->late};
    return sounds_->add(std::move(take)) ? std::optional(begun) : std::nullopt;
}

std::optional<Recorder::BegunSound>
Recorder::record_voltage(TrackId track, const std::shared_ptr<VoltageTape>& tape,
                         std::shared_ptr<SoundRecorder> recorder,
                         std::shared_ptr<RecordedSound> sound)
{
    auto take = std::make_unique<SoundTake>();
    take->number = ++sounds_begun_;
    take->track = track;
    take->recorder = std::move(recorder);
    take->sound = std::move(sound);
    take->voltage = tape;
    take->late = engine_.compensated_latency_;
    std::size_t already = 0; // in the newest graph
    bool found = false;
    engine_.graphs_.for_each_latest([&](const RenderGraph& graph) {
        already = found ? already : graph.lateness_of(*tape);
        found = true;
    });
    const std::size_t behind = static_cast<std::size_t>(take->late)
                               - std::min<std::size_t>(take->late, already);
    for (std::size_t side = 0; side < 2; ++side) {
        take->whole[side].assign(engine_.device_block_frames_, 0.0F);
        take->brought[side].assign(engine_.device_block_frames_, 0.0F);
        take->held[side].assign(behind, 0.0F);
    }
    const BegunSound begun{.take = take->number, .late = take->late};
    return sounds_->add(std::move(take)) ? std::optional(begun) : std::nullopt;
}

std::optional<Recorder::BegunSound> Recorder::remember_sound(TrackId track,
                                                         std::shared_ptr<SoundMemory> memory,
                                                         std::uint64_t round_trip)
{
    std::unique_ptr<SoundTake> take = make_take(track, nullptr, nullptr, round_trip);
    if (!take) {
        return std::nullopt;
    }
    take->memory = std::move(memory);
    const BegunSound begun{.take = take->number, .late = take->late};
    return sounds_->add(std::move(take)) ? std::optional(begun) : std::nullopt;
}

void Recorder::stop_sound(std::uint32_t take) noexcept
{
    sounds_->stop(take);
    sounds_->reclaim();
}

bool Recorder::records_main() const noexcept
{
    return sounds_->has_main();
}

bool Recorder::records_sound(TrackId track) const noexcept
{
    if (sounds_->has(track)) {
        return true;
    }
    // Of a MIDI Track, its notes.
    const Track* const found = find_track(engine_.compiled_project_, track);
    return is_on() && is_armed(track) && found != nullptr && found->kind == TrackKind::midi;
}

std::optional<std::uint64_t> Recorder::heard_late(TrackId id) const
{
    // Played ahead by all that it takes to be heard; what is left is what the clips wait.
    const Track* const track = find_track(engine_.compiled_project_, id);
    const auto start = engine_.starts_late_.find(id);
    if (track == nullptr || !track->placed_as_heard || start == engine_.starts_late_.end()
        || !engine_.plays_live(*track)) {
        return std::nullopt;
    }
    return start->second;
}

std::uint64_t Recorder::notes_late(std::uint64_t output_latency) const noexcept
{
    return engine_.compensated_latency_ + engine_.device_block_frames_ + output_latency;
}

std::vector<std::shared_ptr<SlotRecording>>
Recorder::record_into_slots(std::span<const IntoSlot> slots)
{
    std::vector<std::shared_ptr<SlotRecording>> begun;
    if (slots.empty() || !engine_.compiled_project_ || engine_.device_rate_ == 0) {
        return begun;
    }
    slot_groups_ = std::max(slot_groups_ + 1, 1U);
    std::vector<std::unique_ptr<SoundTake>> takes;
    for (const IntoSlot& slot : slots) {
        std::unique_ptr<SoundTake> take;
        if (slot.sound != nullptr) {
            take = make_take(slot.track, slot.recorder, slot.sound, slot.round_trip);
            if (!take) {
                return {};
            }
        }
        begun.push_back(std::make_shared<SlotRecording>(
            SlotRecording::Wanted{.track = slot.track,
                                  .clip = slot.clip,
                                  .group = slot_groups_,
                                  .length = slot.length,
                                  .channels = slot.sound != nullptr ? slot.sound->channels() : 0},
            engine_.device_rate_, take ? take->late : 0, engine_.device_block_frames_));
        if (take) {
            take->slot = begun.back();
            takes.push_back(std::move(take));
        }
    }
    // The play command goes first, as a launch's does.
    bool begins = engine_.transport_.play_for_launch();
    for (std::unique_ptr<SoundTake>& take : takes) {
        begins = begins && sounds_->add(std::move(take));
    }
    if (!begins) {
        for (const std::shared_ptr<SlotRecording>& recording : begun) {
            recording->drop(); // no graph has it, and its sound ends
        }
        return {};
    }
    slots_.insert(slots_.end(), begun.begin(), begun.end());
    engine_.compile(*engine_.compiled_project_);
    return begun;
}

bool Recorder::end_slots(std::uint32_t group) noexcept
{
    return engine_.commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::end_recordings, .group = group});
}

void Recorder::stop_slot(SlotRecording& recording) noexcept
{
    recording.stop();
}

void Recorder::set_slot_notes(SlotRecording& recording, std::vector<MidiNote> notes,
                            std::vector<ControllerCurve> controllers)
{
    recording.notes = std::move(notes);
    recording.controllers = std::move(controllers);
    if (engine_.compiled_project_) {
        engine_.compile(*engine_.compiled_project_);
    }
}

void Recorder::forget_slot(const std::shared_ptr<SlotRecording>& recording)
{
    if (std::erase(slots_, recording) > 0 && engine_.compiled_project_) {
        engine_.compile(*engine_.compiled_project_);
    }
}

std::unique_ptr<SoundTake> Recorder::make_take(TrackId track,
                                             std::shared_ptr<SoundRecorder> recorder,
                                             std::shared_ptr<RecordedSound> sound,
                                             std::uint64_t round_trip)
{
    const TakenIn from = taken_in(track);
    if (!from.hardware && !from.tracks && !from.main) {
        return nullptr;
    }
    auto take = std::make_unique<SoundTake>();
    take->number = ++sounds_begun_;
    take->track = track;
    take->recorder = std::move(recorder);
    take->sound = std::move(sound);
    take->input = from.hardware;
    take->takes_tracks = from.tracks;
    take->takes_main = from.main;
    take->late = engine_.compensated_latency_ + (from.hardware ? round_trip : 0);
    if (from.hardware && engine_.outboard_of(*from.hardware) != nullptr) {
        // What it was played by left so early that it is in its place (LAT-10).
        take->late = engine_.compensated_latency_ - engine_.main_takes_;
    }
    if (from.hardware) {
        take->late = heard_late(track).value_or(take->late);
    }
    for (std::vector<float>& side : take->whole) {
        side.assign(engine_.device_block_frames_, 0.0F);
    }
    if (from.tracks) {
        const std::size_t behind =
            static_cast<std::size_t>(take->late) - std::min<std::size_t>(take->late, from.tracks_late);
        for (std::vector<float>& side : take->brought) {
            side.assign(engine_.device_block_frames_, 0.0F);
        }
        for (std::vector<float>& side : take->held) {
            side.assign(behind, 0.0F);
        }
    }
    return take;
}

TakenIn Recorder::taken_in(TrackId track) const noexcept
{
    std::optional<TakenIn> taken; // of the newest graph
    engine_.graphs_.for_each_latest([&](const RenderGraph& graph) {
        if (!taken) {
            taken = graph.taken_in(track);
        }
    });
    return taken.value_or(TakenIn{});
}

// ---- Audio thread ---------------------------------------------------------------

bool Recorder::goes_round(bool any_armed) noexcept EVENFLOW_REALTIME
{
    if (!records_from_) {
        rounds_ = any_armed;
    }
    return !is_on() || rounds_;
}

int Recorder::count_in(bool any_armed, bool slot_waits) const noexcept EVENFLOW_REALTIME
{
    return (is_on() && any_armed) || slot_waits ? count_in_.load(std::memory_order_relaxed) : 0;
}

void Recorder::follow(RenderGraph& graph, const TransportBlock& block, const Now& now) noexcept
    EVENFLOW_REALTIME
{
    tell_song(graph, block, now);
    record(graph, block, now);
}

void Recorder::tell_hand(const HeldControl& control, bool holds,
                         const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    if (records_from_ && !outside_) {
        tell({.kind = holds ? RecordedEvent::Kind::moves : RecordedEvent::Kind::lets_go,
              .tick = block.first_tick(),
              .destination = control.destination,
              .value = control.value});
    }
}

const LoopRange* Recorder::punch_range(const RenderGraph* graph) const noexcept EVENFLOW_REALTIME
{
    return graph != nullptr && is_on() && punches_.load(std::memory_order_relaxed)
               ? &graph->range()
               : nullptr;
}

void Recorder::tell_song(RenderGraph& graph, const TransportBlock& block, const Now& now)
    noexcept EVENFLOW_REALTIME
{
    using Kind = RecordedEvent::Kind;
    const auto keep = [this](RecordedEvent event) noexcept EVENFLOW_REALTIME {
        event.kept = true;
        if (!told_->try_push(event)) {
            song_from_.reset(); // it begins anew once there is room
            return false;
        }
        return true;
    };
    const bool wanted =
        std::ranges::any_of(graph.tracks(), [](const TrackNode& track) {
            return track.armed.load(std::memory_order_relaxed);
        });
    if (!wanted || !block.playing()) {
        if (song_from_) {
            (void)keep({.kind = Kind::ends, .tick = *song_from_, .frame = song_from_frame_});
        }
        song_from_.reset();
        return;
    }
    const Tick first = block.first_tick();
    const bool anew = song_from_ != first;
    if (anew) {
        if (song_from_) {
            (void)keep({.kind = Kind::breaks,
                        .tick = went_round_.value_or(*song_from_),
                        .frame = song_from_frame_,
                        .round = went_round_.has_value()});
        }
        (void)keep({.kind = Kind::begins,
                    .tick = first,
                    .tempo = block.rate().tempo(),
                    .frame = frame_of(block, now.frame(), first)});
    }
    if (now.lost_some && now.part == 0) {
        (void)keep({.kind = Kind::gap, .tick = first, .frame = frame_of(block, now.frame(), first),
                    .lost = now.lost});
    }
    song_from_ = block.end_tick();
    song_from_frame_ = frame_of(block, now.frame(), block.end_tick());
    const auto pass = [&](Tick tick) noexcept EVENFLOW_REALTIME {
        return keep({.kind = Kind::passes,
                     .tick = tick,
                     .tempo = block.rate().tempo(),
                     .frame = frame_of(block, now.frame(), tick)});
    };
    if (goes_otherwise(song_speed_, block, anew) && !pass(first)) {
        return;
    }
    constexpr Tick beat = ticks_per_quarter_note;
    for (Tick next = (first + beat - 1) / beat * beat; next < block.end_tick(); next += beat) {
        if (!pass(next)) {
            return;
        }
    }
}

bool Recorder::goes_otherwise(ToldSpeed& told, const TransportBlock& block, bool anew) noexcept
    EVENFLOW_REALTIME
{
    const double speed = block.rate().ticks_per_sample();
    const bool same = speed == std::exchange(told.speed, speed);
    const bool was_steady = std::exchange(told.steady, anew || same);
    // In a ramp every block has a tempo of its own: there the beats do (REC-14).
    return !anew && same != was_steady;
}

void Recorder::record(RenderGraph& graph, const TransportBlock& block, const Now& now)
    noexcept EVENFLOW_REALTIME
{
    const std::optional<Tick> round = std::exchange(went_round_, std::nullopt);
    const std::uint32_t wanted = requested_.load(std::memory_order_acquire);
    using Kind = RecordedEvent::Kind;
    // Unless another was asked for meanwhile.
    const auto switch_off = [&]() noexcept EVENFLOW_REALTIME {
        std::uint32_t mine = wanted;
        (void)requested_.compare_exchange_strong(mine, 0, std::memory_order_acq_rel);
    };
    if (records_from_ && (wanted != records_for_ || !block.playing())) {
        tell({.kind = Kind::ends, .tick = *records_from_, .frame = records_from_frame_});
        records_from_.reset();
        outside_ = false;
        leave_sounds(records_from_frame_);
        now_.store(false, std::memory_order_release);
        if (wanted == records_for_) {
            switch_off(); // the transport has stopped
            return;
        }
    }
    if (wanted == 0) {
        nears_from_.reset();
        ahead_from_.reset();
        return;
    }
    if (records_for_ != wanted) {
        records_for_ = wanted;
        told_all_ = true;
    }
    if (!block.playing()) {
        nears_from_.reset();
        come_nearer(graph, now, block.count_in().has_value());
        return;
    }
    const Tick first = block.first_tick();
    if (const LoopRange* const range = punch_range(&graph);
        range != nullptr && (first < range->start || first >= range->end)) {
        if (records_from_ && !outside_) {
            tell({.kind = Kind::breaks, .tick = *records_from_, .frame = records_from_frame_});
            leave_sounds(records_from_frame_);
            outside_ = true;
            now_.store(false, std::memory_order_release);
        }
        const bool near = first < range->start
                          && block.along().samples_until(block.start(), range->start)
                                 <= std::int64_t{seconds_ahead} * block.rate().sample_rate();
        if (near) {
            const bool begins = nears_from_ != first;
            if (begins) {
                tell({.kind = Kind::nears,
                      .tick = first,
                      .tempo = block.rate().tempo(),
                      .frame = frame_of(block, now.frame(), first)});
            }
            tell_beats(block, now, goes_otherwise(recorded_speed_, block, begins));
            nears_from_ = block.end_tick();
        } else {
            nears_from_.reset();
        }
        come_nearer(graph, now, near);
        return;
    }
    const bool anew = outside_ || records_from_ != first;
    if (anew) {
        if (records_from_ && !outside_) {
            tell({.kind = Kind::breaks,
                  .tick = round.value_or(*records_from_), // which no sample may have reached
                  .frame = records_from_frame_,
                  .round = round.has_value()});
        }
        // From standing after a count-in, or straight on.
        const bool ahead = ahead_from_ && (!nears_from_ || nears_from_ == first);
        tell({.kind = Kind::begins,
              .tick = first,
              .tempo = block.rate().tempo(),
              .frame = frame_of(block, now.frame(), first),
              .file_frame = ahead ? *ahead_from_ : 0,
              .ahead = ahead});
        outside_ = false;
    }
    nears_from_.reset();
    ahead_from_.reset();
    for (const TrackNode& track : graph.tracks()) {
        track.playing.player.record(block, track.all_clips(), track.id, anew,
                                    [this](const RecordedEvent& event) noexcept
                                        EVENFLOW_REALTIME { tell(event); });
    }
    if (const auto tempo = engine_.transport_.set_by_hand(); anew || tempo != recorded_tempo_) {
        recorded_tempo_ = tempo;
        tell({.kind = Kind::tempo, .tick = first, .tempo = tempo});
    }
    if (const auto signature = engine_.transport_.signature_set_by_hand();
        anew || signature != recorded_signature_) {
        recorded_signature_ = signature;
        tell({.kind = Kind::signature, .tick = first, .signature = signature});
    }
    record_sounds(graph, block, now, anew);
    if (told_all_) {
        records_from_ = block.end_tick();
        records_from_frame_ = frame_of(block, now.frame(), block.end_tick());
        now_.store(true, std::memory_order_release);
        until_.store(block.end_tick(), std::memory_order_release);
    } else {
        records_from_.reset();
        leave_sounds(frame_of(block, now.frame(), first));
        now_.store(false, std::memory_order_release);
        overran_.store(true, std::memory_order_release);
        switch_off();
    }
}

void Recorder::come_nearer(RenderGraph& graph, const Now& now, bool nears) noexcept EVENFLOW_REALTIME
{
    using TakeState = SoundTake::State;
    if (!nears) {
        ahead_from_.reset();
    } else if (!ahead_from_) {
        ahead_from_ = now.frame();
    }
    for (TrackNode& track : graph.tracks()) {
        track.playing.notes_recorded = false;
    }
    for (SoundTake* const take : sounds_->active()) {
        if (!take->goes_by_song()) {
            continue;
        }
        if (nears && take->state == TakeState::waits) {
            take->state = TakeState::nears;
            take->begins_at = now.block_frame;
        } else if (!nears && take->state == TakeState::nears) {
            // It came to nothing: there is to be another.
            take->state = TakeState::leaves;
            take->ends_at = now.block_frame;
        }
    }
}

void Recorder::record_sounds(RenderGraph& graph, const TransportBlock& block, const Now& now,
                             bool anew) noexcept EVENFLOW_REALTIME
{
    using Kind = RecordedEvent::Kind;
    using TakeState = SoundTake::State;
    const Tick first = block.first_tick();
    bool passes = goes_otherwise(recorded_speed_, block, anew);
    bool any = false;
    for (SoundTake* const take : sounds_->active()) {
        if (!take->goes_by_song()) {
            continue;
        }
        const bool stops = take->stop.load(std::memory_order_acquire);
        if ((take->state == TakeState::waits || take->state == TakeState::nears) && !stops) {
            const bool ahead = take->state == TakeState::nears;
            take->begins_at = ahead ? take->begins_at : now.block_frame;
            take->state = TakeState::records;
            passes = passes || !anew;
            tell({.kind = Kind::sound_begins,
                  .tick = first,
                  .track = take->track,
                  .frame = frame_of(block, now.frame(), first),
                  .take = take->number,
                  .file_frame = take->begins_at,
                  .ahead = ahead});
        } else if (take->state == TakeState::records && stops) {
            passes = passes || !anew;
            tell({.kind = Kind::sound_ends,
                  .tick = first,
                  .track = take->track,
                  .frame = frame_of(block, now.frame(), first),
                  .take = take->number});
            take->state = TakeState::leaves;
            take->ends_at = frame_of(block, now.frame(), first) + take->late;
        }
        any = any || take->state == TakeState::records;
    }
    for (TrackNode& track : graph.tracks()) {
        const bool takes =
            track.kind == TrackKind::midi && track.armed.load(std::memory_order_relaxed);
        const bool took = std::exchange(track.playing.notes_recorded, takes);
        any = any || takes;
        if (takes && (anew || !took)) {
            passes = passes || !anew;
            tell({.kind = Kind::notes_begin, .tick = first, .track = track.id});
        } else if (!takes && took) {
            passes = passes || !anew;
            tell({.kind = Kind::notes_end, .tick = first, .track = track.id});
        }
    }
    if (!any && !passes) {
        return;
    }
    if (now.lost_some && now.part == 0) {
        tell({.kind = Kind::gap, .tick = first, .frame = frame_of(block, now.frame(), first),
              .lost = now.lost});
    }
    tell_beats(block, now, passes);
}

void Recorder::tell_beats(const TransportBlock& block, const Now& now, bool here)
    noexcept EVENFLOW_REALTIME
{
    const auto tell_place = [&](Tick tick) noexcept EVENFLOW_REALTIME {
        tell({.kind = RecordedEvent::Kind::passes,
              .tick = tick,
              .tempo = block.rate().tempo(),
              .frame = frame_of(block, now.frame(), tick)});
    };
    if (here) {
        tell_place(block.first_tick());
    }
    constexpr Tick beat = ticks_per_quarter_note;
    for (Tick next = (block.first_tick() + beat - 1) / beat * beat; next < block.end_tick();
         next += beat) {
        tell_place(next);
    }
}

void Recorder::leave_sounds(std::uint64_t frame) noexcept EVENFLOW_REALTIME
{
    for (SoundTake* const take : sounds_->active()) {
        if (take->state == SoundTake::State::records && take->goes_by_song()) {
            take->state = SoundTake::State::leaves;
            take->ends_at = frame + take->late;
        }
    }
}

void Recorder::tell_places(RenderGraph& graph, const TransportBlock& transport, const Now& now)
    noexcept EVENFLOW_REALTIME
{
    const std::uint64_t here = now.frame();
    for (TrackNode& track : graph.tracks()) {
        if (track.kind != TrackKind::midi) {
            continue;
        }
        const MidiPlayer& midi = track.playing.player.midi();
        const bool plays = track.armed.load(std::memory_order_relaxed) && transport.playing()
                           && track.playing.player.with_grid() && midi.is_playing();
        TrackPlaying::PlaceTold& told = track.playing.place_told;
        TrackPlaying::PlaceTold place{.frame = here};
        Tick at = transport.first_tick();
        if (plays) {
            place.clip = midi.playing_clip();
            place.anchor = midi.anchor();
            place.rate = transport.rate().ticks_per_sample();
            if (transport.contains(place.anchor.transport)) { // it starts or comes round in here
                at = place.anchor.transport;
                place.frame = here + transport.sample_offset(at);
            }
        }
        const bool same = told.clip == place.clip && told.anchor == place.anchor
                          && told.rate == place.rate;
        // And once a beat, so that nothing that is not a whole number adds up.
        if (same
            && (!plays || static_cast<double>(place.frame - told.frame) * place.rate
                              < static_cast<double>(ticks_per_quarter_note))) {
            continue;
        }
        told = place;
        tell({.kind = RecordedEvent::Kind::clip_place,
              .track = track.id,
              .clip = place.clip,
              .place = static_cast<double>(place.anchor.clip + (at - place.anchor.transport)),
              .value = place.rate,
              .frame = place.frame});
    }
}

void Recorder::tell_notes(RenderGraph& graph, std::span<const LiveMidiEvent> played,
                          const Now& now) noexcept EVENFLOW_REALTIME
{
    using Kind = RecordedEvent::Kind;
    const std::uint64_t here = now.frame();
    for (const TrackNode& track : graph.tracks()) {
        if (track.late_notes && !track.late_notes->made.empty()
            && (track.armed.load(std::memory_order_relaxed)
                || track.playing.player.records_into_slot())) {
            // What CV makes is as if it had been played (TOOL-52), at the time it was made for.
            for (const LiveMidiEvent& event : track.late_notes->tape.events()) {
                const std::uint64_t at = here + event.frame;
                tell({.kind = Kind::midi,
                      .track = track.id,
                      .frame = at - std::min<std::uint64_t>(at, track.input_latency),
                      .message = event.message});
            }
        }
        if (track.kind != TrackKind::midi
            || !(track.block.hears_notes || track.armed.load(std::memory_order_relaxed)
                 || track.playing.player.records_into_slot())) {
            continue;
        }
        if (track.notes_from != nullptr) {
            for (const LiveMidiEvent& event : track.taken_notes()) {
                tell({.kind = Kind::midi,
                      .track = track.id,
                      .frame = here + event.frame,
                      .message = event.message});
            }
            continue;
        }
        for (const LiveMidiEvent& event : played) {
            if (track.midi_input.hears(event)) {
                const std::uint64_t at = here + event.frame;
                const auto early = static_cast<std::uint64_t>(graph.midi_input_early(event.port));
                tell({.kind = Kind::midi,
                      .track = track.id,
                      .frame = at - std::min(at, early),
                      .message = event.message,
                      .from_port = true});
            }
        }
    }
}

bool Recorder::close() noexcept EVENFLOW_REALTIME
{
    if (closed_.exchange(true, std::memory_order_acq_rel)) {
        return false;
    }
    end_all();
    return true;
}

void Recorder::end_all() noexcept EVENFLOW_REALTIME
{
    if (records_from_) {
        tell({.kind = RecordedEvent::Kind::ends,
              .tick = *records_from_,
              .frame = records_from_frame_,
              .device_gone = true});
        records_from_.reset();
        outside_ = false;
        now_.store(false, std::memory_order_release);
        requested_.store(0, std::memory_order_release);
    }
    if (song_from_) {
        (void)told_->try_push({.kind = RecordedEvent::Kind::ends,
                                   .tick = *song_from_,
                                   .frame = song_from_frame_,
                                   .device_gone = true,
                                   .kept = true});
        song_from_.reset();
    }
    nears_from_.reset();
    ahead_from_.reset();
    if (RenderGraph* const graph = engine_.graphs_.playing()) {
        for (TrackNode& track : graph->tracks()) {
            track.playing.player.leave_recording();
        }
    }
    sounds_->end_all();
}

} // namespace evenflow::engine
