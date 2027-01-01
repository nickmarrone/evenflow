// SPDX-License-Identifier: AGPL-3.0-or-later

#include "arpeggiator_effect.hpp"

#include <evenflow/engine/lfo.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::engine {

namespace {

using S = ArpeggiatorSetting;

// What is a hair before a frame is on it.
constexpr double hair = 1.0e-6;

std::size_t whole(double value) noexcept EVENFLOW_REALTIME
{
    return static_cast<std::size_t>(std::max(0.0, std::floor(value + 0.5)));
}

// The first frame at or after it.
double frame_at(double frames) noexcept EVENFLOW_REALTIME
{
    return std::max(0.0, std::ceil(frames - hair));
}

} // namespace

ArpeggiatorEffect::Settings
ArpeggiatorEffect::read(std::span<const double> values, const NoteTime& time) noexcept
    EVENFLOW_REALTIME
{
    const bool by_note = whole(values[S::unit]) == S::by_note;
    return {.order = whole(values[S::order]),
            .octaves = std::max<std::size_t>(1, whole(values[S::octaves])),
            .step = by_note
                        ? static_cast<double>(lfo_cycle_words[whole(values[S::note])].value.ticks(
                              time.ticks_per_bar))
                        : values[S::milliseconds] / 1000.0,
            .first_share = values[S::swing] / 100.0,
            .gate = values[S::gate] / 100.0,
            .repeats = std::max<std::size_t>(1, whole(values[S::repeats])),
            .hold = values[S::hold] >= 0.5,
            .start_again = whole(values[S::start_again]),
            .pattern = values[S::pattern] >= 0.5,
            .steps = std::clamp<std::size_t>(whole(values[S::steps]), 1, S::most_steps),
            .pattern_values = values.subspan(S::first_step)};
}

ArpeggiatorEffect::PatternStep
ArpeggiatorEffect::pattern_step(const Settings& s, std::size_t index) noexcept EVENFLOW_REALTIME
{
    if (!s.pattern) {
        return {};
    }
    const std::span<const double> its =
        s.pattern_values.subspan(index % s.steps * S::step_values, S::step_values);
    return {.on = its[S::step_on] >= 0.5,
            .velocity = its[S::step_velocity] / 100.0,
            .octave = static_cast<int>(std::lround(its[S::step_octave])),
            .tie = its[S::step_tie] >= 0.5};
}

bool ArpeggiatorEffect::with_bars(const Settings& s, const NoteTime& time) const noexcept
    EVENFLOW_REALTIME
{
    return time.playing && s.start_again == S::with_bar;
}

void ArpeggiatorEffect::reset() noexcept EVENFLOW_REALTIME
{
    key_count_ = 0;
    sounding_ = {};
    clock_ = Clock::none;
    last_tick_ = -never;
    step_ = played_ = place_ = 0;
    random_ = seed;
}

// ---- The keys ---------------------------------------------------------------

void ArpeggiatorEffect::remove_key(std::size_t place) noexcept EVENFLOW_REALTIME
{
    const auto end = static_cast<std::ptrdiff_t>(key_count_);
    const auto its = std::remove(by_pitch_.begin(), by_pitch_.begin() + end,
                                 static_cast<std::uint8_t>(place));
    std::for_each(by_pitch_.begin(), its, [place](std::uint8_t& each) noexcept EVENFLOW_REALTIME {
        each = static_cast<std::uint8_t>(each - (each > place ? 1 : 0));
    });
    const auto at = keys_.begin() + static_cast<std::ptrdiff_t>(place);
    std::move(at + 1, keys_.begin() + end, at);
    --key_count_;
}

void ArpeggiatorEffect::start_again(std::uint32_t frame, const NoteTime& time) noexcept
    EVENFLOW_REALTIME
{
    step_ = played_ = 0;
    next_ = frame * per_frame(time);
    second_of_two_ = false;
}

void ArpeggiatorEffect::press(const LiveMidiEvent& event, const Settings& s,
                              const NoteTime& time) noexcept EVENFLOW_REALTIME
{
    const std::uint8_t pitch = event.message.data1;
    const auto end = [this]() noexcept EVENFLOW_REALTIME {
        return keys_.begin() + static_cast<std::ptrdiff_t>(key_count_);
    };
    if (std::none_of(keys_.begin(), end(),
                     [](const Key& key) noexcept EVENFLOW_REALTIME { return key.down; })) {
        key_count_ = 0; // those that Hold kept
    }
    if (const auto same = std::find_if(
            keys_.begin(), end(),
            [pitch](const Key& key) noexcept EVENFLOW_REALTIME { return key.pitch == pitch; });
        same != end()) {
        remove_key(static_cast<std::size_t>(same - keys_.begin()));
    }
    const bool first = key_count_ == 0;
    keys_[key_count_] = {
        .pitch = pitch, .velocity = event.message.data2, .tune = event.tune, .down = true};
    std::size_t place = key_count_;
    for (; place > 0 && keys_[by_pitch_[place - 1]].pitch > pitch; --place) {
        by_pitch_[place] = by_pitch_[place - 1];
    }
    by_pitch_[place] = static_cast<std::uint8_t>(key_count_++);
    if (first || s.start_again == S::with_every_key) {
        start_again(event.frame, time);
    }
}

void ArpeggiatorEffect::release(std::uint8_t pitch, std::uint32_t frame, const Settings& s,
                                NoteWriter& out) noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < key_count_; ++n) {
        if (keys_[n].pitch != pitch) {
            continue;
        }
        if (s.hold) {
            keys_[n].down = false;
        } else {
            remove_key(n);
        }
        break;
    }
    if (key_count_ == 0) {
        end_open(frame, out);
    }
}

// ---- What sounds ------------------------------------------------------------

void ArpeggiatorEffect::end(std::size_t pitch, std::uint32_t frame, NoteWriter& out) noexcept
    EVENFLOW_REALTIME
{
    if (std::exchange(sounding_[pitch].on, false)) {
        out.end(static_cast<std::uint8_t>(pitch), frame);
    }
}

void ArpeggiatorEffect::end_open(std::uint32_t frame, NoteWriter& out) noexcept EVENFLOW_REALTIME
{
    for (std::size_t pitch = 0; pitch < pitches; ++pitch) {
        if (sounding_[pitch].open) {
            end(pitch, frame, out);
        }
    }
}

// ---- The steps --------------------------------------------------------------

ArpeggiatorEffect::Step ArpeggiatorEffect::next_step(const Settings& s,
                                                     const NoteTime& time) const noexcept
    EVENFLOW_REALTIME
{
    const double pair = 2.0 * s.step;
    const double shares[2]{pair * s.first_share, pair * (1.0 - s.first_share)};
    if (clock_ != Clock::bars) {
        return {.at = next_ / per_frame(time), .lasts = shares[second_of_two_ ? 1 : 0]};
    }
    const auto bar = static_cast<double>(time.ticks_per_bar);
    const auto origin = static_cast<double>(time.first_bar);
    // From here on; never the last one again, though Swing has moved it.
    const double from = std::max(time.tick - hair * time.ticks_per_frame * 2.0,
                                 last_tick_ + 1.0e-3);
    const bool bars = with_bars(s, time);
    double base = bars ? origin + std::floor((from - origin) / bar) * bar : origin;
    auto index = static_cast<std::int64_t>(std::floor((from - base) / pair)) * 2;
    double tick = base + static_cast<double>(index / 2) * pair;
    while (tick < from || (index == last_index_ && tick - last_tick_ < s.step / 2.0)) {
        tick += shares[index % 2 == 0 ? 0 : 1];
        ++index;
    }
    double end = never;
    if (bars) {
        if (tick >= base + bar - 1.0e-3) {
            base += bar;
            tick = base;
            index = 0;
        }
        end = base + bar;
    }
    const double lasts = shares[index % 2 == 0 ? 0 : 1];
    return {.at = (tick - time.tick) / time.ticks_per_frame,
            .lasts = std::min(lasts, end - tick),
            .index = index,
            .tick = tick,
            .last_of_bar = tick + lasts >= end - 1.0e-3};
}

void ArpeggiatorEffect::run_until(std::uint32_t frame, const Settings& s, const NoteTime& time,
                                  NoteWriter& out) noexcept EVENFLOW_REALTIME
{
    const auto limit = static_cast<double>(frame);
    while (true) {
        double due = never;
        std::size_t which = pitches;
        for (std::size_t pitch = 0; pitch < pitches; ++pitch) {
            const Sounding& note = sounding_[pitch];
            if (note.on && !note.open) {
                const double at = frame_at(
                    note.left / (note.in_ticks ? time.ticks_per_frame : time.seconds_per_frame));
                if (at < due) {
                    due = at;
                    which = pitch;
                }
            }
        }
        Step step{};
        double plays = never;
        if (key_count_ > 0) {
            step = next_step(s, time);
            plays = frame_at(step.at);
            // Its own clock starts again with the bar.
            const double bar =
                clock_ != Clock::bars && with_bars(s, time)
                    ? frame_at((next_bar_ - time.tick) / time.ticks_per_frame)
                    : never;
            if (bar <= plays && bar <= due && bar < limit) {
                start_again(static_cast<std::uint32_t>(bar), time);
                next_bar_ += static_cast<double>(time.ticks_per_bar);
                continue;
            }
        }
        if (std::min(due, plays) >= limit) {
            return;
        }
        if (due <= plays) {
            end(which, static_cast<std::uint32_t>(due), out);
        } else {
            play(step, static_cast<std::uint32_t>(plays), s, time, out);
        }
    }
}

std::size_t ArpeggiatorEffect::draw(std::size_t count) noexcept EVENFLOW_REALTIME
{
    random_ ^= random_ << 13U;
    random_ ^= random_ >> 7U;
    random_ ^= random_ << 17U;
    return static_cast<std::size_t>((random_ >> 32U) * count >> 32U);
}

std::size_t ArpeggiatorEffect::next_place(std::size_t count, const Settings& s) noexcept
    EVENFLOW_REALTIME
{
    const std::size_t note = played_ / s.repeats;
    const bool again = played_ % s.repeats != 0;
    const bool first = played_ == 0;
    ++played_;
    const auto there_and_back = [&]() noexcept EVENFLOW_REALTIME {
        const std::size_t round = std::max<std::size_t>(1, 2 * count - 2);
        const std::size_t at = note % round;
        return at < count ? at : round - at;
    };
    switch (s.order) {
    case S::down: return count - 1 - note % count;
    case S::up_and_down: return there_and_back();
    case S::down_and_up: return count - 1 - there_and_back();
    case S::random:
        if (!again) {
            const std::size_t last = std::min(place_, count - 1);
            const std::size_t drawn = draw(first || count == 1 ? count : count - 1);
            place_ = drawn + (!first && count > 1 && drawn >= last ? 1 : 0);
        }
        break;
    case S::walk:
        if (first) {
            place_ = 0;
        } else if (!again && count > 1) {
            const std::size_t last = std::min(place_, count - 1);
            const bool up = last == 0 || (last + 1 < count && draw(2) == 1);
            place_ = up ? last + 1 : last - 1;
        }
        break;
    default: return note % count;
    }
    return place_ = std::min(place_, count - 1);
}

void ArpeggiatorEffect::play(const Step& step, std::uint32_t frame, const Settings& s,
                             const NoteTime& time, NoteWriter& out) noexcept EVENFLOW_REALTIME
{
    std::size_t index = step_++;
    std::size_t after = index + 1;
    if (clock_ == Clock::bars) {
        last_tick_ = step.tick;
        last_index_ = step.index;
        if (with_bars(s, time)) {
            if (step.index == 0) {
                played_ = 0;
            }
            index = static_cast<std::size_t>(step.index);
            after = step.last_of_bar ? 0 : index + 1;
        }
    } else {
        next_ += step.lasts;
        second_of_two_ = !second_of_two_;
    }

    const PatternStep now = pattern_step(s, index);
    const bool tied_on = pattern_step(s, after).tie;
    const bool in_ticks = clock_ != Clock::seconds;
    const double length = s.gate * step.lasts;
    const double left = frame * per_frame(time) + length;
    if (now.tie) {
        for (Sounding& note : sounding_) {
            if (note.on && note.open) {
                note.open = tied_on;
                note.in_ticks = in_ticks;
                note.left = left;
            }
        }
        return;
    }
    end_open(frame, out);
    if (!now.on) {
        return;
    }
    const auto start = [&](const Key& key, std::size_t octave) noexcept EVENFLOW_REALTIME {
        int pitch = key.pitch + 12 * (static_cast<int>(octave) + now.octave);
        while (pitch > MidiNote::max_pitch) {
            pitch -= 12;
        }
        while (pitch < 0) {
            pitch += 12;
        }
        const auto velocity = static_cast<std::uint8_t>(
            std::clamp<long>(std::lround(key.velocity * now.velocity), 1, 127));
        const auto its = static_cast<std::size_t>(pitch);
        end(its, frame, out);
        if (out.start(static_cast<std::uint8_t>(pitch), velocity, frame, key.tune,
                      in_ticks && !tied_on ? length : 0.0)) {
            sounding_[its] = {.on = true, .open = tied_on, .in_ticks = in_ticks, .left = left};
        }
    };
    if (s.order == S::together) {
        const std::size_t octave = next_place(s.octaves, s);
        for (std::size_t n = 0; n < key_count_; ++n) {
            start(keys_[n], octave);
        }
        return;
    }
    const std::size_t place = next_place(key_count_ * s.octaves, s);
    const std::size_t which = place % key_count_;
    start(keys_[s.order == S::as_played ? which : by_pitch_[which]], place / key_count_);
}

void ArpeggiatorEffect::process(std::span<const LiveMidiEvent> in, const NoteTime& time,
                                std::span<const double> settings,
                                NoteWriter& out) noexcept EVENFLOW_REALTIME
{
    const Settings s = read(settings, time);
    const Clock clock = whole(settings[S::unit]) != S::by_note ? Clock::seconds
                        : time.playing                         ? Clock::bars
                                                               : Clock::ticks;
    if (time.halts) {
        for (std::size_t pitch = 0; pitch < pitches; ++pitch) {
            end(pitch, 0, out);
        }
        random_ = seed; // the same from there every time (NEXT-14)
    }
    if (time.halts || !s.hold) {
        // Those that only Hold keeps go with it, and as the transport stops.
        for (std::size_t n = key_count_; n-- > 0;) {
            if (!keys_[n].down && (!s.hold || !time.playing)) {
                remove_key(n);
            }
        }
        if (key_count_ == 0) {
            end_open(0, out);
        }
    }
    if (time.halts || clock != clock_) {
        clock_ = clock;
        last_tick_ = -never;
        start_again(0, time);
    }
    const auto bar = static_cast<double>(time.ticks_per_bar);
    if (time.playing) {
        if (std::abs(time.tick - expected_tick_) > 1.0) {
            last_tick_ = -never; // the transport went round, or was moved
        }
        const auto origin = static_cast<double>(time.first_bar);
        next_bar_ =
            origin
            + std::ceil((time.tick - origin) / bar - hair * time.ticks_per_frame / bar) * bar;
    }

    for (const LiveMidiEvent& event : in) {
        run_until(event.frame, s, time, out);
        if (event.message.is_controller()) {
            out.control(event.message, event.frame);
        } else if (starts_note(event)) {
            press(event, s, time);
        } else {
            release(event.message.data1, event.frame, s, out);
        }
    }
    run_until(time.frames, s, time, out);

    next_ -= time.frames * per_frame(time);
    for (Sounding& note : sounding_) {
        note.left -=
            time.frames * (note.in_ticks ? time.ticks_per_frame : time.seconds_per_frame);
    }
    expected_tick_ = time.tick + time.frames * time.ticks_per_frame;
}

} // namespace evenflow::engine
