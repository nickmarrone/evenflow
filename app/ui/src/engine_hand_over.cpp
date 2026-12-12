// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/engine_hand_over.hpp>

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include <utility>

namespace evenflow::app {

EngineHandOver::EngineHandOver(std::function<void()> hand_over, Clock clock)
    : hand_over_(std::move(hand_over)), clock_(std::move(clock))
{
}

EngineHandOver::EngineHandOver(ProjectSession& session, engine::Engine& engine, Clock clock)
    : EngineHandOver([&session, &engine] { engine.update(session.project()); }, std::move(clock))
{
}

void EngineHandOver::now()
{
    held_back_ = false;
    handed_over_ = clock_();
    hand_over_();
}

void EngineHandOver::soon(std::chrono::milliseconds interval, bool settle)
{
    const Time at = clock_();
    if (!settle && (!handed_over_ || at - *handed_over_ >= interval)) {
        now();
        return;
    }
    held_back_ = true;
    interval_ = interval;
    settle_ = settle;
    edited_ = at;
}

void EngineHandOver::poll() noexcept
{
    if (!held_back_) {
        return;
    }
    try {
        const Time since = settle_ ? edited_ : handed_over_.value_or(edited_);
        if (clock_() - since >= interval_) {
            now();
        }
    } catch (...) {
        held_back_ = false; // the next edit hands over the Project again
    }
}

} // namespace evenflow::app
