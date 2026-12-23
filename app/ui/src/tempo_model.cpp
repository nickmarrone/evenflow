// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/tempo_model.hpp>

#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/timeline_layout.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string_view>
#include <utility>

namespace evenflow::app {

using engine::SignatureChange;
using engine::Tempo;
using engine::TempoChange;
using engine::Tick;
using engine::TimeSignature;

namespace {

std::string text_of(Tempo tempo)
{
    std::array<char, 16> text{};
    std::snprintf(text.data(), text.size(), "%d.%02d", tempo.hundredths_of_bpm() / 100,
                  tempo.hundredths_of_bpm() % 100);
    return text.data();
}

std::string text_of(const TempoChange& change)
{
    return text_of(change.tempo);
}

std::string text_of(const SignatureChange& change)
{
    return time_signature_name(change.signature);
}

std::string_view trimmed(std::string_view text)
{
    const auto first = text.find_first_not_of(' ');
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(' ') - first + 1);
}

std::optional<std::int32_t> whole(std::string_view text)
{
    text = trimmed(text);
    std::int32_t number = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    return error == std::errc{} && end == text.data() + text.size() && !text.empty()
               ? std::optional(number)
               : std::nullopt;
}

// "124", "124.5" or "124,25".
std::optional<Tempo> read_tempo(std::string_view text)
{
    text = trimmed(text);
    const auto dot = text.find_first_of(".,");
    const auto bpm = whole(text.substr(0, dot));
    if (!bpm || *bpm < 0 || *bpm > 9999) {
        return std::nullopt;
    }
    std::int32_t hundredths = 0;
    if (dot != std::string_view::npos && dot + 1 < text.size()) {
        std::string digits(text.substr(dot + 1));
        digits.resize(2, '0');
        const auto part = whole(digits);
        if (!part || *part < 0) {
            return std::nullopt;
        }
        hundredths = *part;
    }
    const std::int32_t all = *bpm * 100 + hundredths;
    if (all < Tempo::min_hundredths_of_bpm || all > Tempo::max_hundredths_of_bpm) {
        return std::nullopt;
    }
    return Tempo::from_hundredths_of_bpm(all);
}

std::optional<TimeSignature> read_signature(std::string_view text)
{
    const auto over = text.find('/');
    if (over == std::string_view::npos) {
        return std::nullopt;
    }
    const auto beats = whole(text.substr(0, over));
    const auto length = whole(text.substr(over + 1));
    if (!beats || !length) {
        return std::nullopt;
    }
    const TimeSignature signature{.numerator = *beats, .denominator = *length};
    return signature.valid() ? std::optional(signature) : std::nullopt;
}

// The one that begins on `tick`, or the end.
template <class Changes>
auto at_tick(Changes& changes, Tick tick)
{
    return std::ranges::find_if(changes, [tick](const auto& each) { return each.tick == tick; });
}

} // namespace

TempoModel::TempoModel(ProjectEditor& editor, engine::Engine& engine)
    : editor_(editor), project_(editor.project()), engine_(engine)
{
}

std::vector<TempoModel::Change> TempoModel::changes(Row row) const
{
    std::vector<Change> changes;
    if (row == Row::tempo) {
        for (const TempoChange& each : song().tempos()) {
            changes.push_back({.tick = each.tick,
                               .text = text_of(each),
                               .value = each.tempo.bpm(),
                               .ramps = each.ramps && &each != &song().tempos().back()});
        }
    } else {
        for (const SignatureChange& each : song().signatures()) {
            changes.push_back({.tick = each.tick, .text = text_of(each)});
        }
    }
    return changes;
}

TempoModel::State TempoModel::state(Row row) const
{
    const engine::TransportState state = engine_.transport().state();
    if (row == Row::time_signature) {
        return state.time_signature_held ? State::held : State::counts;
    }
    return engine_.follows_clock() ? State::rests
           : state.tempo_held      ? State::held
                                   : State::counts;
}

std::string TempoModel::heard(Row row) const
{
    const engine::TransportState state = engine_.transport().state();
    if (this->state(row) == State::counts) {
        return row == Row::tempo ? text_of(song().tempo_at(state.tick))
                                 : time_signature_name(song().meter_at(state.tick).signature);
    }
    return row == Row::tempo ? text_of(state.tempo) : time_signature_name(state.meter.signature);
}

void TempoModel::release(Row row)
{
    if (row == Row::tempo) {
        engine_.transport().release_tempo();
    } else {
        engine_.transport().release_time_signature();
    }
}

Tick TempoModel::to_bar(Tick tick) const
{
    return timeline_layout::to_line(tick, bar_at(tick), song());
}

Tick TempoModel::bar_at(Tick tick) const
{
    return song().meter_at(std::max<Tick>(tick, 0)).signature.ticks_per_bar();
}

Tick TempoModel::position() const
{
    return engine_.transport().state().tick;
}

std::string TempoModel::add(Row row, Tick tick)
{
    tick = std::max<Tick>(tick, 0);
    if (tick > engine::last_tempo_tick) {
        return "That is too far along the Timeline.";
    }
    const engine::TransportState state = engine_.transport().state();
    // What is held is what is heard at the position.
    const bool here = state.tick == tick || to_bar(state.tick) == tick;
    if (row == Row::tempo) {
        auto changes = song().tempos();
        if (at_tick(changes, tick) != changes.end()) {
            return "There is a tempo change there already.";
        }
        const auto next = std::ranges::upper_bound(changes, tick, {}, &TempoChange::tick);
        const TempoChange change{
            .tick = tick,
            .tempo = here && this->state(row) != State::counts ? state.tempo
                                                               : song().tempo_at(tick),
            .ramps = next != changes.end() && std::prev(next)->ramps};
        changes.insert(next, change);
        return editor_.edit("Add Tempo Change",
                            [&] { project_.set_tempo_changes(std::move(changes)); }, {},
                            Delivery::tempo_changes());
    }
    auto changes = song().signatures();
    if (at_tick(changes, tick) != changes.end()) {
        return "There is a time signature there already.";
    }
    const SignatureChange change{.tick = tick,
                                 .signature = here && this->state(row) == State::held
                                                  ? state.meter.signature
                                                  : song().meter_at(tick).signature};
    changes.insert(std::ranges::upper_bound(changes, tick, {}, &SignatureChange::tick), change);
    return editor_.edit("Add Time Signature",
                        [&] { project_.set_signature_changes(std::move(changes)); });
}

Tick TempoModel::move(Row row, Tick from, Tick to, Gesture gesture)
{
    const auto moved = [from, to](auto changes) -> std::optional<decltype(changes)> {
        const auto change = at_tick(changes, from);
        if (change == changes.end() || from == 0 || to == from || to > engine::last_tempo_tick
            || to <= std::prev(change)->tick
            || (std::next(change) != changes.end() && to >= std::next(change)->tick)) {
            return std::nullopt;
        }
        change->tick = to;
        return changes;
    };
    std::string refused;
    bool went = false;
    if (row == Row::tempo) {
        if (auto changes = moved(song().tempos())) {
            refused = editor_.edit("Move Tempo Change",
                                   [&] { project_.set_tempo_changes(std::move(*changes)); },
                                   gesture, Delivery::tempo_changes());
            went = true;
        }
    } else if (auto changes = moved(song().signatures())) {
        refused = editor_.edit("Move Time Signature",
                               [&] { project_.set_signature_changes(std::move(*changes)); },
                               gesture);
        went = true;
    }
    return went && refused.empty() ? to : from;
}

std::string TempoModel::set_text(Row row, Tick tick, const std::string& text)
{
    if (row == Row::tempo) {
        const auto tempo = read_tempo(text);
        if (!tempo) {
            return "Type a tempo from 20 to 999 BPM.";
        }
        auto changes = song().tempos();
        const auto change = at_tick(changes, tick);
        if (change == changes.end() || change->tempo == *tempo) {
            return {};
        }
        change->tempo = *tempo;
        return editor_.edit("Change Tempo",
                            [&] { project_.set_tempo_changes(std::move(changes)); }, {},
                            Delivery::tempo_changes());
    }
    const auto signature = read_signature(text);
    if (!signature) {
        return "Type a time signature such as 7/8.";
    }
    auto changes = song().signatures();
    const auto change = at_tick(changes, tick);
    if (change == changes.end() || change->signature == *signature) {
        return {};
    }
    change->signature = *signature;
    return editor_.edit("Change Time Signature",
                        [&] { project_.set_signature_changes(std::move(changes)); });
}

std::string TempoModel::set_ramps(Tick tick, bool ramps)
{
    auto changes = song().tempos();
    const auto change = at_tick(changes, tick);
    if (change == changes.end() || std::next(change) == changes.end()) {
        return "A ramp goes to the next tempo change, and there is none after this one.";
    }
    if (change->ramps == ramps) {
        return {};
    }
    change->ramps = ramps;
    return editor_.edit("Ramp Tempo", [&] { project_.set_tempo_changes(std::move(changes)); }, {},
                            Delivery::tempo_changes());
}

std::string TempoModel::remove(Row row, Tick tick)
{
    if (tick == 0) {
        return row == Row::tempo ? "The first tempo is the Project's, and stays."
                                 : "The first time signature is the Project's, and stays.";
    }
    if (row == Row::tempo) {
        auto changes = song().tempos();
        const auto change = at_tick(changes, tick);
        if (change == changes.end()) {
            return {};
        }
        changes.erase(change);
        changes.back().ramps = false; // there is nothing left to go to
        return editor_.edit("Delete Tempo Change",
                            [&] { project_.set_tempo_changes(std::move(changes)); }, {},
                            Delivery::tempo_changes());
    }
    auto changes = song().signatures();
    const auto change = at_tick(changes, tick);
    if (change == changes.end()) {
        return {};
    }
    changes.erase(change);
    return editor_.edit("Delete Time Signature",
                        [&] { project_.set_signature_changes(std::move(changes)); });
}

} // namespace evenflow::app
