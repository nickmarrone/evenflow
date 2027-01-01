// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/tempo_sync.hpp>

#include <evenflow/engine/transport.hpp>

#include <ableton/Link.hpp>
#include <ableton/link/HostTimeFilter.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

#if defined(__has_feature)
#if __has_feature(realtime_sanitizer)
#include <sanitizer/rtsan_interface.h>
#define EVENFLOW_TEMPO_SYNC_RTSAN 1
#endif
#endif

namespace evenflow::engine {

using std::chrono::microseconds;

namespace {

constexpr double micros_per_second = 1'000'000.0;
constexpr double micros_per_minute = 60.0 * micros_per_second;

// Further off than this from when a block was asked for, its time is not what the blocks before
// it say: some were left out.
constexpr double most_apart_in_micros = 20'000.0;

microseconds after(microseconds time, double seconds) noexcept
{
    return time + microseconds(std::llround(seconds * micros_per_second));
}

} // namespace

struct TempoSync::Shared {
    explicit Shared(Tempo tempo) : link(tempo.bpm()) {}

    ableton::Link link;
    // Blocks are not asked for exactly in time: the line through many of them is.
    ableton::link::HostTimeFilter<ableton::Link::Clock> times;
};

TempoSync::TempoSync() = default;

TempoSync::~TempoSync()
{
    in_use_.store(nullptr);
}

void TempoSync::switch_on(Tempo tempo, bool plays)
{
    if (on()) {
        return;
    }
    if (shared_ == nullptr) {
        shared_ = std::make_unique<Shared>(tempo);
    }
    auto state = shared_->link.captureAppSessionState();
    state.setTempo(tempo.bpm(), shared_->link.clock().micros());
    // Whether we play is known here alone, as long as starts and stops are not shared: that we
    // do is not to start the others, but that we stop is then a change, which they hear of.
    shared_->link.enableStartStopSync(false);
    state.setIsPlaying(plays, shared_->link.clock().micros());
    shared_->link.commitAppSessionState(state);
    shared_->link.enableStartStopSync(together_.load());
    times_given_.store(0);
    began_tempo_.store(tempo.hundredths_of_bpm());
    shared_->link.enable(true);
    in_use_.store(shared_.get(), std::memory_order_release);
}

void TempoSync::switch_off()
{
    if (on()) {
        in_use_.store(nullptr, std::memory_order_release);
        shared_->link.enable(false); // and stays there, as a block may still use it
    }
}

bool TempoSync::on() const noexcept
{
    return in_use_.load(std::memory_order_relaxed) != nullptr;
}

std::size_t TempoSync::others() const noexcept
{
    return on() ? shared_->link.numPeers() : 0;
}

void TempoSync::start_and_stop_together(bool together) noexcept
{
    together_.store(together);
    if (shared_ != nullptr) {
        shared_->link.enableStartStopSync(together);
    }
}

void TempoSync::set_quantum(std::optional<int> beats) noexcept
{
    quantum_.store(beats ? std::clamp(*beats, 1, most_beats) : 0);
}

std::optional<int> TempoSync::quantum() const noexcept
{
    const int beats = quantum_.load();
    return beats > 0 ? std::optional(beats) : std::nullopt;
}

std::optional<TempoSync::Given> TempoSync::given() const noexcept
{
    const std::uint32_t times = times_given_.load(std::memory_order_acquire);
    if (times == 0) {
        return std::nullopt;
    }
    return Given{.tempo = Tempo::from_hundredths_of_bpm(given_tempo_.load()), .times = times};
}

const SharedBeat* TempoSync::hear(std::uint32_t frames, std::uint32_t sample_rate,
                                  Tick bar) noexcept EVENFLOW_REALTIME
{
    Shared* const shared = in_use_.load(std::memory_order_acquire);
    if (shared == nullptr) {
        heard_ = false;
        return nullptr;
    }
    const bool first = !std::exchange(heard_, true);
    if (first || sample_rate != sample_rate_) {
        sample_rate_ = sample_rate;
        samples_ = 0.0;
        shared->times.reset();
    }
    if (first) { // the others may have been found, and theirs taken, before this block
        own_tempo_ = began_tempo_.load(std::memory_order_relaxed);
        known_tempo_ = own_tempo_;
    }
    const auto now = shared->link.clock().micros();
    const double rate = static_cast<double>(sample_rate);
    // In microseconds of the samples, which keeps the sums small.
    microseconds time = shared->times.sampleTimeToHostTime(samples_ / rate * micros_per_second);
    if (std::abs(static_cast<double>((time - now).count()))
        > most_apart_in_micros + frames / rate * micros_per_second) {
        shared->times.reset();
        samples_ = 0.0;
        time = shared->times.sampleTimeToHostTime(0.0);
    }
    samples_ += frames;
    heard_at_ = after(time, latency_.load(std::memory_order_relaxed));

    const int quantum = quantum_.load(std::memory_order_relaxed);
    const Tick length = quantum > 0 ? quantum * ticks_per_quarter_note : std::max<Tick>(bar, 1);
    quarters_ = static_cast<double>(length) / static_cast<double>(ticks_per_quarter_note);
    const auto state = shared->link.captureAudioSessionState();

    // It is kept in whole microseconds for a beat, so ours may come back a little different.
    const double own = own_tempo_ / 100.0;
    const bool is_own = own_tempo_ != 0
                        && std::abs(micros_per_minute / own - micros_per_minute / state.tempo())
                               < 1.0;
    beat_ = {.tempo = is_own ? Tempo::from_hundredths_of_bpm(own_tempo_)
                             : Tempo::from_bpm(state.tempo()),
             .ticks = state.beatAtTime(heard_at_, quarters_)
                      * static_cast<double>(ticks_per_quarter_note),
             .bar = length,
             .alone = shared->link.numPeers() == 0};
    if (beat_.tempo.hundredths_of_bpm() != known_tempo_) {
        given_tempo_.store(beat_.tempo.hundredths_of_bpm(), std::memory_order_relaxed);
        times_given_.fetch_add(1, std::memory_order_release);
    }
    known_tempo_ = beat_.tempo.hundredths_of_bpm();

    // What they did before both had this on is not heard of.
    const bool together = together_.load(std::memory_order_relaxed);
    const bool play = state.isPlaying();
    if (together && was_together_ && !first && play != others_play_) {
        if (play) {
            beat_.plays = state.beatAtTime(state.timeForIsPlaying(), quarters_)
                          * static_cast<double>(ticks_per_quarter_note);
        } else {
            beat_.stops = true;
        }
    }
    others_play_ = play;
    was_together_ = together;
    return &beat_;
}

void TempoSync::tell(const Transport& transport) noexcept EVENFLOW_REALTIME
{
    Shared* const shared = in_use_.load(std::memory_order_acquire);
    const bool runs = transport.runs();
    const bool changed = runs != std::exchange(ran_, runs);
    if (shared == nullptr || !heard_) {
        return;
    }
    const auto tempo = transport.gives_tempo();
    const auto beat = transport.gives_beat();
    const bool plays = changed && runs != others_play_; // also if they do not hear of it yet
    if (!tempo && !beat && !plays) {
        return;
    }
    auto state = shared->link.captureAudioSessionState();
    if (tempo) {
        state.setTempo(tempo->bpm(), heard_at_);
        own_tempo_ = tempo->hundredths_of_bpm();
        known_tempo_ = own_tempo_;
    }
    if (beat) {
        state.requestBeatAtTime(static_cast<double>(beat->into_bar)
                                    / static_cast<double>(ticks_per_quarter_note),
                                after(heard_at_, static_cast<double>(beat->frame) / sample_rate_),
                                quarters_);
    }
    if (plays) {
        state.setIsPlaying(runs, heard_at_);
        others_play_ = runs;
    }
    // Only on a change of ours. It waits for nobody: it writes into buffers without locks, and
    // wakes the library's thread, as we wake our workers. RealtimeSanitizer lets no condition
    // variable be signalled, so for this one call it looks away.
#ifdef EVENFLOW_TEMPO_SYNC_RTSAN
    const __rtsan::ScopedDisabler wakes_a_thread;
#endif
    shared->link.commitAudioSessionState(state);
}

} // namespace evenflow::engine
