// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/transport.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::engine {

namespace {

// Further off the incoming clock than this, in seconds, the transport catches up
// or waits, until it is as close as `close`.
constexpr double too_far = 0.001;
constexpr double close = 0.0001;
// The same of the shared beat, whose place is known more finely.
constexpr double too_far_from_others = 0.0003;
constexpr double close_to_others = 0.00003;
// It makes up what it is off in about this time, in seconds, playing no more than
// so much faster or slower.
constexpr double make_up_seconds = 0.25;
constexpr double most_change = 0.1;

// What it is off by more of the modular's clock, in seconds, it jumps. With few pulses to a
// quarter note a change of tempo is known late.
constexpr double jumps_from = 0.1;

// `ticks` to the nearest whole number of clocks, of so many ticks.
Tick nearest_clocks(double ticks, Tick clock) noexcept EVENFLOW_REALTIME
{
    return static_cast<Tick>(std::round(ticks / static_cast<double>(clock))) * clock;
}

} // namespace

bool Transport::play() noexcept
{
    return commands_.try_push({.kind = Command::Kind::play});
}

bool Transport::play_for_launch() noexcept
{
    return commands_.try_push({.kind = Command::Kind::play_for_launch});
}

bool Transport::stop() noexcept
{
    return commands_.try_push({.kind = Command::Kind::stop});
}

bool Transport::locate(Tick tick) noexcept
{
    return commands_.try_push({.kind = Command::Kind::locate, .tick = std::max<Tick>(tick, 0)});
}

bool Transport::go(Tick tick, const LaunchQuantization& quantization) noexcept
{
    if (quantization == LaunchQuantization::none()) {
        return locate(tick);
    }
    return commands_.try_push({.kind = Command::Kind::go,
                               .tick = std::max<Tick>(tick, 0),
                               .quantization = quantization});
}

bool Transport::stay() noexcept
{
    return commands_.try_push({.kind = Command::Kind::stay});
}

void Transport::set_tempo(Tempo tempo) noexcept
{
    requested_tempo_.store(tempo.hundredths_of_bpm(), std::memory_order_relaxed);
}

void Transport::set_time_signature(const TimeSignature& signature) noexcept
{
    requested_signature_.store(packed(signature), std::memory_order_relaxed);
}

void Transport::hold_tempo(Tempo tempo) noexcept
{
    held_tempo_.store(tempo.hundredths_of_bpm(), std::memory_order_relaxed);
}

void Transport::hold_time_signature(const TimeSignature& signature) noexcept
{
    held_signature_.store(packed(signature), std::memory_order_relaxed);
}

TransportState Transport::state() const noexcept
{
    const Tick goes_to = published_goes_to_.load(std::memory_order_relaxed);
    return TransportState{
        .playing = published_playing_.load(std::memory_order_relaxed),
        .tick = published_tick_.load(std::memory_order_relaxed),
        .tempo = Tempo::from_hundredths_of_bpm(published_tempo_.load(std::memory_order_relaxed)),
        .meter = {.signature = unpacked(published_signature_.load(std::memory_order_relaxed)),
                  .origin = published_origin_.load(std::memory_order_relaxed),
                  .bars_before = published_bars_.load(std::memory_order_relaxed)},
        .clock_lost = published_clock_lost_.load(std::memory_order_relaxed),
        .tempo_held = held_tempo_.load(std::memory_order_relaxed) != 0,
        .time_signature_held = held_signature_.load(std::memory_order_relaxed) != 0,
        .goes_to = goes_to < 0 ? std::nullopt : std::optional(goes_to),
        .leaves_at = published_leaves_at_.load(std::memory_order_relaxed),
        .count_in = published_count_in_.load(std::memory_order_relaxed),
    };
}

void Transport::prepare(std::uint32_t sample_rate) noexcept
{
    const TickRate rate(sample_rate, rate_.tempo());
    // The same fraction of a tick over the new denominator, rounded down.
    for (TickPosition* const position : {&position_, &home_}) {
        position->fraction =
            position->fraction * rate.fraction_denominator() / rate_.fraction_denominator();
    }
    rate_ = rate;
    // Another device brings another clock.
    in_time_ = false;
    launch_waits_ = false;
    count_in_.reset();
    clock_lost_ = false;
    tempo_ = rate_.tempo();
    publish(tempo_);
}

TransportBlock Transport::process(std::uint32_t frames, const IncomingClock* clock) noexcept
    EVENFLOW_REALTIME
{
    events_ = {};
    const std::optional<Tempo> followed = clock != nullptr ? clock->tempo() : std::nullopt;
    taken_tempo_ = requested_tempo_.load(std::memory_order_relaxed);
    taken_held_tempo_ = held_tempo_.load(std::memory_order_relaxed);
    taken_held_signature_ = held_signature_.load(std::memory_order_relaxed);
    follows_ = followed.has_value();
    tempo_ = followed.value_or(Tempo::from_hundredths_of_bpm(taken_tempo_));
    rate_ = TickRate(rate_.sample_rate(), tempo_);
    take_time_signature();
    take_shared_tempo();

    const std::optional<Tick> ready = jump_to_;
    while (const auto command = commands_.try_pop()) {
        apply(*command, clock);
    }
    if (const auto frame = std::exchange(plays_at_, std::nullopt); frame && !runs()) {
        if (clock != nullptr && plays_for_launch_) {
            launch_waits_ = true;
        } else if (clock != nullptr || shared_ != nullptr || count_in_bars_ > 0) {
            start_playing(clock);
        } else {
            start_within(*frame, next_tick_);
        }
    }
    if (std::exchange(jumps_now_, false) && jump_to_ == ready) {
        jump(); // or it is another one by now
    }
    if ((clock != nullptr || shared_ != nullptr) && count_in_) {
        count_in_.reset(); // now the clock says when the music starts
        start_playing(clock);
    }
    if (clock != nullptr && clock->is_modular()) {
        obey_modular(*clock);
    } else {
        // It waited for the pulse of a clock, or the bar of others, that are no more.
        if (waits_ == Waits::for_run) {
            waits_ = Waits::no;
        } else if (waits_ == Waits::for_user
                   || (waits_ == Waits::for_others && shared_ == nullptr)) {
            waits_ = Waits::no;
            start_playing(clock);
        }
        if (clock != nullptr) {
            obey(*clock);
        } else if (shared_ != nullptr) {
            obey_others(frames);
        }
    }
    if (std::exchange(stops_at_once_, false)) {
        launch_waits_ = false;
        halt();
    }
    if (playing_ || clock == nullptr) {
        launch_waits_ = false;
    } else if (launch_waits_ && clock->running()) {
        start_playing(clock);
    }
    follow_song();
    give_tempo();
    rate_ = TickRate(rate_.sample_rate(), shared_ != nullptr && clock == nullptr
                                              ? keep_with_others(tempo_, frames)
                                              : keep_in_time(clock, tempo_, frames));

    events_.starts = playing_ && starts_;
    events_.launches_wait = launch_waits_ || count_in_ || waits_ != Waits::no;
    return advance(frames);
}

void Transport::follow_song() noexcept EVENFLOW_REALTIME
{
    if (tempo_of_song()) {
        tempo_ = song_->tempo_at(position_.tick);
        rate_ = TickRate(rate_.sample_rate(), tempo_);
    } else if (song_ != nullptr && song_->changes_tempo() && !follows_) {
        tempo_ = Tempo::from_hundredths_of_bpm(taken_held_tempo_);
        rate_ = TickRate(rate_.sample_rate(), tempo_);
    }
    if (bars_of_song()) {
        meter_ = song_->meter_at(next_tick_);
    } else if (song_ != nullptr && song_->changes_signature()) {
        change_time_signature(unpacked(taken_held_signature_));
    }
}

std::optional<Tick> Transport::next_change(const TransportBlock& block) const noexcept
    EVENFLOW_REALTIME
{
    if (!block.playing() || song_ == nullptr) {
        return std::nullopt;
    }
    std::optional<Tick> next;
    if (tempo_of_song()) {
        next = song_->next_step(block.start().tick);
    }
    if (bars_of_song()) {
        const std::optional<Tick> bar = song_->next_signature(block.first_tick());
        next = next && bar ? std::min(next, bar) : next ? next : bar;
    }
    return next && *next < block.end_tick() ? next : std::nullopt;
}

TransportBlock Transport::advance(std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    const TickPosition start = position_;
    const Tick first_tick = next_tick_;
    if (playing_ && frames > 0) {
        // The block holds every tick up to and including its last sample's.
        next_tick_ = rate_.advance(start, frames - 1).tick + 1;
        position_ = rate_.advance(start, frames);
        starts_ = false;
    }
    const std::optional<TransportBlock::CountIn> counted = count(frames);
    publish(tempo_);
    return TransportBlock(playing_, start, rate_, frames, first_tick, next_tick_, events_, meter_,
                          loop_from(first_tick), tempo_of_song() ? song_ : nullptr, counted);
}

std::optional<TransportBlock::CountIn> Transport::count(std::uint32_t frames) noexcept
    EVENFLOW_REALTIME
{
    if (!count_in_ || frames == 0) {
        return std::nullopt;
    }
    CountIn& counts = *count_in_;
    if (counts.length == 0) {
        counts.length = counts.bars * meter_.signature.ticks_per_bar();
    }
    const TransportBlock::CountIn part{
        .start = counts.at,
        .first_tick = counts.next_tick,
        .end_tick = std::min(rate_.advance(counts.at, frames - 1).tick + 1, counts.length),
        .length = counts.length};
    counts.next_tick = part.end_tick;
    counts.at = rate_.advance(counts.at, frames);
    return part;
}

bool Transport::count_in_ends(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    const std::optional<TransportBlock::CountIn>& part = block.count_in();
    return part && block.rate().samples_until(part->start, part->length) < block.frames();
}

TransportBlock Transport::end_count_in(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    const TransportBlock::CountIn part = *block.count_in();
    const auto frames =
        static_cast<std::uint32_t>(block.rate().samples_until(part.start, part.length));
    const TransportBlock first(false, block.start(), rate_, frames, block.first_tick(),
                               block.end_tick(), events_, meter_, {}, nullptr, part);
    count_in_.reset();
    begin_playing();
    events_ = {.starts = true};
    return first;
}

std::optional<LoopRange> Transport::loop_from(Tick first_tick) const noexcept EVENFLOW_REALTIME
{
    return loop_ && !follows_ && came_from_ < loop_->end && first_tick <= loop_->end
               ? loop_
               : std::nullopt;
}

void Transport::go_round() noexcept EVENFLOW_REALTIME
{
    if (!loop_) {
        return;
    }
    // What is left over of the tick its end fell in is carried along, so that no pass is
    // longer or shorter than the range (TR-19).
    const Tick back = loop_->end - loop_->start;
    position_.tick -= back;
    next_tick_ = loop_->start;
    came_from_ = loop_->start;
    ahead_ -= static_cast<double>(back);
    place_bars();
    events_.moved -= back;
    events_.starts = true;
}

TransportBlock Transport::end_before(const TransportBlock& block, Tick tick) noexcept
    EVENFLOW_REALTIME
{
    const std::uint32_t frames = block.sample_offset(tick);
    position_ = rate_.advance(block.start(), frames);
    next_tick_ = tick;
    TransportBlock first(playing_, block.start(), rate_, frames, block.first_tick(), tick, events_,
                         meter_, block.loop(), block.song());
    if (frames > 0) {
        events_ = {}; // told
    }
    return first;
}

bool Transport::change(std::optional<Tempo> tempo,
                       const std::optional<TimeSignature>& signature) noexcept EVENFLOW_REALTIME
{
    // Unless the user has just held or released it, which comes with the next block.
    const auto hold = [](std::atomic<std::int32_t>& held, std::int32_t& taken,
                         std::int32_t value) noexcept EVENFLOW_REALTIME {
        std::int32_t before = taken;
        (void)held.compare_exchange_strong(before, value, std::memory_order_relaxed);
        taken = value;
    };
    if (signature && song_ != nullptr && song_->changes_signature()) {
        hold(held_signature_, taken_held_signature_, packed(*signature));
        change_time_signature(*signature);
    } else if (signature) {
        // Unless the user has just set another, which comes with the next block.
        std::int32_t taken = taken_signature_;
        if (requested_signature_.compare_exchange_strong(taken, packed(*signature),
                                                         std::memory_order_relaxed)) {
            taken_signature_ = packed(*signature);
        }
        change_time_signature(*signature);
    }
    if (!tempo || follows_) {
        return false;
    }
    if (song_ != nullptr && song_->changes_tempo()) {
        hold(held_tempo_, taken_held_tempo_, tempo->hundredths_of_bpm());
        return false;
    }
    std::int32_t taken = taken_tempo_;
    if (requested_tempo_.compare_exchange_strong(taken, tempo->hundredths_of_bpm(),
                                                 std::memory_order_relaxed)) {
        taken_tempo_ = tempo->hundredths_of_bpm();
    }
    tempo_ = *tempo;
    rate_ = TickRate(rate_.sample_rate(), tempo_);
    return true;
}

TransportBlock Transport::process_rest(std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    follow_song();
    return advance(frames);
}

void Transport::take_time_signature() noexcept EVENFLOW_REALTIME
{
    const std::int32_t requested = requested_signature_.load(std::memory_order_relaxed);
    if (requested != taken_signature_) {
        taken_signature_ = requested;
        if (song_ == nullptr || !song_->changes_signature()) {
            change_time_signature(unpacked(requested));
        }
    }
}

void Transport::change_time_signature(const TimeSignature& signature) noexcept EVENFLOW_REALTIME
{
    if (signature == meter_.signature) {
        return;
    }
    if (playing_) {
        meter_ = meter_.changed(signature, next_tick_);
    } else {
        meter_.signature = signature;
    }
}

void Transport::place_bars() noexcept EVENFLOW_REALTIME
{
    if (next_tick_ <= 0 || next_tick_ < meter_.origin) {
        meter_ = {.signature = meter_.signature};
    }
}

void Transport::apply(const Command& command, const IncomingClock* clock) noexcept EVENFLOW_REALTIME
{
    switch (command.kind) {
    case Command::Kind::play:
        start_playing(clock);
        break;
    case Command::Kind::play_for_launch:
        if (clock == nullptr) {
            start_playing(clock);
        } else {
            launch_waits_ = !playing_;
        }
        break;
    case Command::Kind::stop:
        launch_waits_ = false;
        if (playing_ || count_in_ || waits_ != Waits::no) {
            halt();
        } else {
            const bool there =
                position_.tick == home_.tick && position_.fraction == home_.fraction;
            home_ = there ? TickPosition{} : home_;
            place(home_);
        }
        break;
    case Command::Kind::go:
        if (playing_) {
            jump_to_.reset();
            going_ = Going{.to = command.tick, .quantization = command.quantization};
        } else {
            home_ = {.tick = command.tick};
            place(home_);
        }
        break;
    case Command::Kind::stay:
        jump_to_.reset();
        going_.reset();
        break;
    case Command::Kind::locate:
        going_.reset();
        home_ = {.tick = command.tick};
        if (playing_) {
            jump_to_ = command.tick;
        } else {
            place(home_);
        }
        break;
    }
}

void Transport::start_playing(const IncomingClock* clock) noexcept EVENFLOW_REALTIME
{
    launch_waits_ = false;
    if (playing_ || count_in_) {
        return;
    }
    if (clock != nullptr && clock->is_modular() && clock->arriving()) {
        waits_ = Waits::for_user;
        return;
    }
    if (clock == nullptr && shared_ != nullptr) {
        if (waits_ == Waits::for_others) {
            return;
        }
        if (!shared_->alone) {
            wait_for_bar(shared_->ticks);
            return;
        }
        gives_beat_ = SharedStart{.into_bar = into_shared_bar()};
        begin_playing();
        return;
    }
    if (clock == nullptr && count_in_bars_ > 0) {
        count_in_ = CountIn{.bars = count_in_bars_};
        return;
    }
    begin_playing();
    if (clock == nullptr || clock->is_modular() || !clock->running()) {
        return;
    }
    if (const auto source = clock->position()) {
        const double whole = std::floor(source->after);
        const std::int64_t denominator = rate_.fraction_denominator();
        place({.tick = source->tick + static_cast<Tick>(whole),
               .fraction = std::min(static_cast<std::int64_t>((source->after - whole)
                                                              * static_cast<double>(denominator)),
                                    denominator - 1)});
        home_ = position_;
        in_time_ = true;
        apart_ = 0;
    }
}

void Transport::begin_playing() noexcept EVENFLOW_REALTIME
{
    playing_ = true;
    starts_ = true;
    in_time_ = false;
    home_ = position_;
    came_from_ = next_tick_;
}

void Transport::halt() noexcept EVENFLOW_REALTIME
{
    count_in_.reset();
    waits_ = Waits::no;
    events_.halts = events_.halts || playing_;
    playing_ = false;
    if (jump_to_) {
        place({.tick = *std::exchange(jump_to_, std::nullopt)}); // now it can
    }
    if (const auto going = std::exchange(going_, std::nullopt)) {
        home_ = {.tick = going->to};
        place(home_);
    }
}

void Transport::jump() noexcept EVENFLOW_REALTIME
{
    if (!jump_to_) {
        return;
    }
    const Tick to = *std::exchange(jump_to_, std::nullopt);
    events_.moved += to - next_tick_;
    place({.tick = to});
    starts_ = true;
    in_time_ = false; // with a clock source, only its clocks count from here
}

Tick Transport::boundary_from(Tick first_tick, const Meter& meter) const noexcept EVENFLOW_REALTIME
{
    const Tick boundary = next_launch_boundary(first_tick, going_->quantization, meter);
    const auto loop = loop_from(first_tick);
    return loop ? std::min(boundary, loop->end) : boundary;
}

std::optional<Tick> Transport::leaves_at() const noexcept EVENFLOW_REALTIME
{
    return going_ ? std::optional(boundary_from(next_tick_, meter_)) : std::nullopt;
}

std::optional<Tick> Transport::leaves_in(const TransportBlock& block) const noexcept
    EVENFLOW_REALTIME
{
    if (!going_ || !block.playing()) {
        return std::nullopt;
    }
    const Tick boundary = boundary_from(block.first_tick(), block.meter());
    return block.contains(boundary) ? std::optional(boundary) : std::nullopt;
}

void Transport::arrive() noexcept EVENFLOW_REALTIME
{
    const auto going = std::exchange(going_, std::nullopt);
    if (!going) {
        return;
    }
    // As where the loop goes round, what is left over of the tick is carried along.
    const Tick way = going->to - next_tick_;
    position_.tick += way;
    next_tick_ = going->to;
    came_from_ = next_tick_;
    home_ = {.tick = going->to};
    place_bars();
    events_.moved += way;
    events_.starts = true;
    in_time_ = false; // as after a jump
}

void Transport::place(TickPosition position) noexcept EVENFLOW_REALTIME
{
    position_ = position;
    next_tick_ = position.tick + (position.fraction > 0 ? 1 : 0);
    came_from_ = next_tick_;
    place_bars();
}

void Transport::obey(const IncomingClock& clock) noexcept EVENFLOW_REALTIME
{
    if (clock.stops()) {
        halt();
    }
    if (const auto tick = clock.places(); tick && !playing_) {
        place({.tick = *tick});
        home_ = position_;
    }
    if (const auto start = clock.starts()) {
        start_within(start->frame, start->tick);
    } else if (clock.moves() && playing_) {
        if (const auto source = clock.position()) {
            move_by(nearest_clocks(behind(*source), clock.step()));
            in_time_ = true;
            apart_ = 0;
        }
    }
}

void Transport::start_within(std::uint32_t frame, Tick tick) noexcept EVENFLOW_REALTIME
{
    halt();
    playing_ = true;
    starts_ = true;
    events_.lead_in = frame;
    position_ = rate_.before(tick, frame);
    next_tick_ = tick;
    home_ = {.tick = tick};
    came_from_ = tick;
    place_bars();
    in_time_ = true;
    apart_ = 0;
    catching_up_ = false;
}

void Transport::move_by(Tick ticks) noexcept EVENFLOW_REALTIME
{
    jump_to_.reset();
    going_.reset();
    events_.moved += ticks;
    position_.tick += ticks;
    next_tick_ += ticks;
    came_from_ = next_tick_;
    place_bars();
    starts_ = true;
}

void Transport::obey_modular(const IncomingClock& clock) noexcept EVENFLOW_REALTIME
{
    if (clock.stops()) {
        halt();
    }
    if (clock.plays() && !playing_) {
        waits_ = Waits::for_run;
    }
    const Tick start = loop_ ? loop_->start : 0;
    if (clock.resets() && !playing_) {
        place({.tick = start});
        home_ = position_;
    }
    if (waits_ != Waits::no) {
        const auto pulse = waits_ == Waits::for_run ? clock.start_pulse() : clock.pulse();
        if (pulse) {
            const Tick tick = next_tick_;
            start_within(static_cast<std::uint32_t>(pulse->frame), tick);
            apart_ = tick - pulse->tick;
            return;
        }
        if (waits_ == Waits::for_user && !clock.arriving()) {
            waits_ = Waits::no;
            begin_playing();
        }
    }
    if (const auto pulse = clock.reset_pulse(); pulse && playing_) {
        // The start is where that pulse was, or will be in this block.
        const double since = static_cast<double>(-pulse->frame) * rate_.ticks_per_sample();
        move_by(start + static_cast<Tick>(std::llround(since)) - position_.tick);
        in_time_ = true;
        apart_ = start - pulse->tick;
    }
}

double Transport::behind(const IncomingClock::Position& source) const noexcept EVENFLOW_REALTIME
{
    return static_cast<double>(source.tick - position_.tick) + source.after
           - static_cast<double>(position_.fraction)
                 / static_cast<double>(rate_.fraction_denominator());
}

Tempo Transport::keep_in_time(const IncomingClock* clock, Tempo tempo,
                              std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    if (!playing_ || clock == nullptr) {
        in_time_ = false;
        clock_lost_ = false;
        return tempo;
    }
    if (!clock->arriving()) {
        // It plays on at the last tempo (SYNC-13).
        events_.loses_clock = in_time_;
        clock_lost_ = clock_lost_ || in_time_;
        in_time_ = false;
        return tempo;
    }
    clock_lost_ = false;
    const auto source = clock->position();
    if (!source) {
        return tempo;
    }
    double ticks = behind(*source);
    if (!in_time_) {
        apart_ = -nearest_clocks(ticks, clock->step());
        in_time_ = true;
        catching_up_ = false;
    }
    ticks += static_cast<double>(apart_);
    const double rate = rate_.sample_rate();
    const double seconds = ticks / (rate_.ticks_per_sample() * rate);
    if (clock->is_modular() && std::abs(seconds) > jumps_from) {
        move_by(static_cast<Tick>(std::llround(ticks)));
        catching_up_ = false;
        return tempo;
    }
    catching_up_ = std::abs(seconds) > (catching_up_ ? close : too_far);
    if (!catching_up_) {
        return tempo;
    }
    return catch_up(tempo, seconds, frames);
}

Tempo Transport::catch_up(Tempo tempo, double seconds, std::uint32_t frames) const noexcept
    EVENFLOW_REALTIME
{
    // A long block does not go past what it makes up.
    const double within =
        std::max(make_up_seconds, static_cast<double>(frames) / rate_.sample_rate());
    return Tempo::from_bpm(tempo.bpm()
                           * (1.0 + std::clamp(seconds / within, -most_change, most_change)));
}

// ---- The beat shared with others (SYNC-20) ------------------------------------------------

void Transport::take_shared_tempo() noexcept EVENFLOW_REALTIME
{
    gives_tempo_.reset();
    gives_beat_.reset();
    took_tempo_.reset();
    if (shared_ == nullptr) {
        agreed_tempo_ = 0;
        return;
    }
    if (shared_->tempo.hundredths_of_bpm() != agreed_tempo_) {
        agreed_tempo_ = shared_->tempo.hundredths_of_bpm();
        // What the song has where it is, or has held, may be the same.
        const bool song = song_ != nullptr && song_->changes_tempo();
        const Tempo here = !song                    ? tempo_
                           : taken_held_tempo_ != 0 ? Tempo::from_hundredths_of_bpm(taken_held_tempo_)
                                                    : song_->tempo_at(position_.tick);
        if (here != shared_->tempo && change(shared_->tempo, std::nullopt)) {
            took_tempo_ = shared_->tempo;
        }
    }
}

void Transport::give_tempo() noexcept EVENFLOW_REALTIME
{
    if (shared_ != nullptr && tempo_.hundredths_of_bpm() != agreed_tempo_) {
        agreed_tempo_ = tempo_.hundredths_of_bpm();
        gives_tempo_ = tempo_;
    }
}

Tick Transport::into_shared_bar() const noexcept EVENFLOW_REALTIME
{
    const Tick own = meter_.signature.ticks_per_bar();
    const Tick into = std::max<Tick>(next_tick_ - meter_.origin, 0) % own;
    return into % shared_->bar;
}

void Transport::wait_for_bar(double from) noexcept EVENFLOW_REALTIME
{
    const auto bar = static_cast<double>(shared_->bar);
    const auto into = static_cast<double>(into_shared_bar());
    waits_ = Waits::for_others;
    starts_at_ = std::ceil((from - into) / bar) * bar + into;
}

void Transport::obey_others(std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    if (shared_->stops) {
        halt();
    }
    if (shared_->plays && !playing_) {
        wait_for_bar(std::max(*shared_->plays, shared_->ticks));
    }
    if (waits_ != Waits::for_others) {
        return;
    }
    const auto bar = static_cast<double>(shared_->bar);
    double left = starts_at_ - shared_->ticks;
    if (left > 2.0 * bar || left < -0.5 * bar) {
        // It is among others now, who are elsewhere.
        wait_for_bar(shared_->ticks);
        left = starts_at_ - shared_->ticks;
    }
    const double samples = std::max(0.0, std::round(left / rate_.ticks_per_sample()));
    if (samples < static_cast<double>(frames)) {
        const Tick tick = next_tick_;
        start_within(static_cast<std::uint32_t>(samples), tick);
        waits_ = Waits::no;
        ahead_ = static_cast<double>(tick) - starts_at_;
    }
}

Tempo Transport::keep_with_others(Tempo tempo, std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    clock_lost_ = false;
    if (!playing_ || gives_beat_) {
        in_time_ = false; // from the next block on, for a beat that begins here
        return tempo;
    }
    const double position = static_cast<double>(position_.tick)
                            + static_cast<double>(position_.fraction)
                                  / static_cast<double>(rate_.fraction_denominator());
    double ticks = shared_->ticks + ahead_ - position;
    if (!in_time_ || std::abs(ticks) > static_cast<double>(shared_->bar)) {
        // With whichever beat is nearest.
        ahead_ = -static_cast<double>(
            nearest_clocks(shared_->ticks - position, ticks_per_quarter_note));
        ticks = shared_->ticks + ahead_ - position;
        in_time_ = true;
        catching_up_ = false;
    }
    const double seconds =
        ticks / (rate_.ticks_per_sample() * static_cast<double>(rate_.sample_rate()));
    catching_up_ = std::abs(seconds) > (catching_up_ ? close_to_others : too_far_from_others);
    return catching_up_ ? catch_up(tempo, seconds, frames) : tempo;
}

void Transport::publish(Tempo tempo) noexcept EVENFLOW_REALTIME
{
    published_playing_.store(playing_, std::memory_order_relaxed);
    published_clock_lost_.store(clock_lost_, std::memory_order_relaxed);
    const Tick bar = meter_.signature.ticks_per_bar();
    const Tick left = count_in_ ? count_in_->length - count_in_->at.tick : 0;
    published_count_in_.store(static_cast<int>((std::max<Tick>(left, 0) + bar - 1) / bar),
                              std::memory_order_relaxed);
    published_tick_.store(std::max<Tick>(position_.tick, 0), std::memory_order_relaxed);
    published_tempo_.store(tempo.hundredths_of_bpm(), std::memory_order_relaxed);
    published_signature_.store(packed(meter_.signature), std::memory_order_relaxed);
    published_origin_.store(meter_.origin, std::memory_order_relaxed);
    published_bars_.store(meter_.bars_before, std::memory_order_relaxed);
    published_goes_to_.store(going_ ? going_->to : -1, std::memory_order_relaxed);
    published_leaves_at_.store(leaves_at().value_or(0), std::memory_order_relaxed);
}

} // namespace evenflow::engine
