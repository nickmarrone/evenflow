// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/pitch_names.hpp>
#include <evenflow/app/scope_watch.hpp>

#include <evenflow/engine/project.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace evenflow::app {

ScopeWatch::ScopeWatch(ProjectEditor& editor, engine::Engine& engine)
    : editor_(editor), engine_(engine)
{
    follow_settings();
}

ScopeWatch::~ScopeWatch()
{
    open(false);
}

void ScopeWatch::open(bool on)
{
    if (on == open_) {
        return;
    }
    open_ = on;
    if (on) {
        // What came last time is no longer next to what comes now.
        while (engine_.read_scope(part_)) {}
        for (std::size_t trace = 0; trace < anew_.size(); ++trace) {
            picture_.forget(trace);
        }
        picture_.hold(false);
        follow_settings();
    } else {
        watched_ = {};
        engine_.watch({});
    }
}

const engine::ScopeGroups& ScopeWatch::groups() const
{
    return editor_.project().scope();
}

const engine::ScopeSettings& ScopeWatch::settings() const
{
    return groups().all.at(groups().shown).settings;
}

void ScopeWatch::show_group(std::size_t group)
{
    engine::ScopeGroups changed = groups();
    if (group >= changed.all.size()) {
        return;
    }
    changed.shown = group;
    engine::ScopeSettings& now = changed.all[group].settings;
    if (now.follows && selected_) {
        now.signals[*now.follows] = selected_;
    }
    picture_.hold(false);
    change(std::move(changed));
}

void ScopeWatch::add_group(bool copy)
{
    engine::ScopeGroups changed = groups();
    if (changed.all.size() >= engine::ScopeGroups::most) {
        return;
    }
    const engine::ScopeGroup& now = changed.all[changed.shown];
    engine::ScopeGroup made{.name = copy ? now.name + " copy" : std::string(),
                            .settings = copy ? now.settings : engine::ScopeSettings{}};
    // The first number that no group has.
    for (std::size_t number = 1; made.name.empty(); ++number) {
        const std::string name = "Group " + std::to_string(number);
        if (std::ranges::find(changed.all, name, &engine::ScopeGroup::name) == changed.all.end()) {
            made.name = name;
        }
    }
    const auto next = changed.all.begin() + static_cast<std::ptrdiff_t>(changed.shown) + 1;
    changed.shown = copy ? changed.shown + 1 : changed.all.size();
    changed.all.insert(copy ? next : changed.all.end(), std::move(made));
    picture_.hold(false);
    change(std::move(changed));
}

void ScopeWatch::rename_group(const std::string& name)
{
    if (name.empty()) {
        return;
    }
    engine::ScopeGroups changed = groups();
    changed.all[changed.shown].name = name;
    change(std::move(changed));
}

void ScopeWatch::remove_group()
{
    engine::ScopeGroups changed = groups();
    if (changed.all.size() < 2) {
        return;
    }
    changed.all.erase(changed.all.begin() + static_cast<std::ptrdiff_t>(changed.shown));
    changed.shown = std::min(changed.shown, changed.all.size() - 1);
    picture_.hold(false);
    change(std::move(changed));
}

bool ScopeWatch::shows(std::size_t trace) const
{
    const std::optional<engine::ScopeSignal>& signal = settings().signals[trace];
    return signal && editor_.project().has_signal(*signal);
}

void ScopeWatch::follow_settings()
{
    const engine::ScopeSettings& now = settings();
    if (now.span != picture_.span()) {
        picture_.set_span(now.span);
    }
    if (now.trigger != picture_.trigger()) {
        picture_.set_trigger(now.trigger);
    }
    if (!open_) {
        return;
    }
    engine::ScopeSignals signals;
    for (std::size_t trace = 0; trace < signals.size(); ++trace) {
        if (shows(trace)) {
            signals[trace] = now.signals[trace];
        }
        anew_[trace] = anew_[trace] || signals[trace] != watched_[trace];
    }
    if (signals != watched_) {
        number_ = engine_.watch(signals);
        watched_ = signals;
    }
}

void ScopeWatch::tick()
{
    if (!open_) {
        return;
    }
    follow_settings();
    while (engine_.read_scope(part_)) {
        for (std::size_t trace = 0; trace < anew_.size(); ++trace) {
            if (!anew_[trace]) {
                continue;
            }
            // Until then it is of the signal before.
            part_.volts[trace].resize(part_.number == number_ ? part_.volts[trace].size() : 0);
            if (!picture_.holds()) {
                picture_.forget(trace);
                anew_[trace] = part_.number != number_;
            }
        }
        picture_.set_sample_rate(part_.sample_rate);
        picture_.take(part_);
    }
}

void ScopeWatch::change(engine::ScopeSettings settings)
{
    engine::ScopeGroups changed = groups();
    changed.all[changed.shown].settings = std::move(settings);
    change(std::move(changed));
}

void ScopeWatch::change(engine::ScopeGroups groups)
{
    editor_.project().set_scope(std::move(groups));
    follow_settings();
}

std::size_t ScopeWatch::show(const engine::ScopeSignal& signal)
{
    const engine::ScopeSettings& now = settings();
    std::size_t trace = now.follows == engine::scope_traces - 1 ? engine::scope_traces - 2
                                                                : engine::scope_traces - 1;
    // From the last to the first, so that the first that will do is taken.
    bool had = false;
    for (std::size_t n = engine::scope_traces; n-- > 0;) {
        if (n == now.follows) {
            continue;
        }
        if (now.signals[n] == signal) {
            trace = n;
            had = true;
        } else if (!had && !shows(n)) {
            trace = n;
        }
    }
    show(trace, signal);
    return trace;
}

void ScopeWatch::show(std::size_t trace, const engine::ScopeSignal& signal)
{
    engine::ScopeSettings changed = settings();
    if (changed.signals[trace] != signal) {
        changed.as_notes[trace] = false;
    }
    changed.signals[trace] = signal;
    if (changed.follows == trace) {
        changed.follows.reset(); // it stays with what was put there
    }
    change(std::move(changed));
}

void ScopeWatch::clear(std::size_t trace)
{
    engine::ScopeSettings changed = settings();
    changed.signals[trace].reset();
    changed.as_notes[trace] = false;
    if (changed.follows == trace) {
        changed.follows.reset();
    }
    if (changed.trigger && changed.trigger->trace == trace) {
        changed.trigger.reset();
    }
    change(std::move(changed));
}

void ScopeWatch::follow(const std::optional<std::size_t>& trace)
{
    engine::ScopeSettings changed = settings();
    changed.follows = trace;
    if (trace && selected_) {
        changed.signals[*trace] = selected_;
    }
    change(std::move(changed));
}

void ScopeWatch::select(const std::optional<engine::ScopeSignal>& signal)
{
    if (!signal || signal == selected_) {
        return;
    }
    selected_ = signal;
    if (const std::optional<std::size_t> trace = settings().follows) {
        engine::ScopeSettings changed = settings();
        changed.signals[*trace] = signal;
        change(std::move(changed));
    }
}

void ScopeWatch::set_as_notes(std::size_t trace, bool on)
{
    engine::ScopeSettings changed = settings();
    changed.as_notes[trace] = on;
    change(std::move(changed));
}

void ScopeWatch::set_fitted(bool on)
{
    engine::ScopeSettings changed = settings();
    changed.fitted = on;
    change(std::move(changed));
}

void ScopeWatch::set_span(const engine::ScopeSpan& span)
{
    picture_.set_span(span); // which keeps it within what there is
    engine::ScopeSettings changed = settings();
    changed.span = picture_.span();
    change(std::move(changed));
}

void ScopeWatch::set_trigger(const std::optional<engine::ScopeTrigger>& trigger)
{
    engine::ScopeSettings changed = settings();
    changed.trigger = trigger;
    change(std::move(changed));
}

std::string note_of_volts(double volts)
{
    const double pitch = 60.0 + 12.0 * volts;
    const double nearest = std::round(pitch);
    if (!(nearest >= 0.0 && nearest <= 127.0)) {
        return {};
    }
    const auto cents = static_cast<int>(std::lround((pitch - nearest) * 100.0));
    return pitch_name(static_cast<int>(nearest))
           + (cents == 0 ? "" : (cents > 0 ? " +" : " ") + std::to_string(cents));
}

} // namespace evenflow::app
