// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/tempo_sync_model.hpp>

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/tempo_sync.hpp>

#include <cstdio>

namespace evenflow::app {

namespace {

std::string beats_text(double beats)
{
    char text[32];
    (void)std::snprintf(text, sizeof text, "%g", beats);
    return std::string(text) + (beats == 1.0 ? " beat" : " beats");
}

} // namespace

TempoSyncModel::TempoSyncModel(ProjectSession& session, engine::Engine& engine)
    : session_(session), engine_(engine)
{
}

bool TempoSyncModel::on() const
{
    return engine_.tempo_sync().on();
}

std::string TempoSyncModel::set_on(bool on)
{
    if (!on) {
        engine_.tempo_sync().switch_off();
        return {};
    }
    std::string said;
    if (engine_.follows_clock() && clock_off) {
        clock_off();
        said = "The clock is not followed any more: Tempo sync is on.";
    }
    const engine::TransportState now = engine_.transport().state();
    engine_.tempo_sync().switch_on(now.tempo, now.playing);
    return said;
}

std::string TempoSyncModel::state() const
{
    if (!on()) {
        return "Off";
    }
    const std::size_t others = engine_.tempo_sync().others();
    return others == 0   ? "Alone"
           : others == 1 ? "1 other"
                         : std::to_string(others) + " others";
}

std::string TempoSyncModel::about() const
{
    if (!on()) {
        return "Shares the tempo and the beat with others on the network that speak Link";
    }
    return engine_.tempo_sync().others() == 0 ? "Nobody else is there yet" : "with " + state();
}

bool TempoSyncModel::together() const
{
    return engine_.tempo_sync().starts_and_stops_together();
}

void TempoSyncModel::set_together(bool together)
{
    engine_.tempo_sync().start_and_stop_together(together);
}

std::vector<TempoSyncModel::Quantum> TempoSyncModel::quanta() const
{
    const double bar =
        static_cast<double>(session_.project().time_signature().ticks_per_bar())
        / static_cast<double>(engine::ticks_per_quarter_note);
    std::vector<Quantum> all{{.name = "Bar, " + beats_text(bar)}};
    for (const int beats : {1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 24, engine::TempoSync::most_beats}) {
        all.push_back({.beats = beats, .name = beats_text(beats)});
    }
    return all;
}

std::optional<int> TempoSyncModel::quantum() const
{
    return engine_.tempo_sync().quantum();
}

void TempoSyncModel::set_quantum(std::optional<int> beats)
{
    engine_.tempo_sync().set_quantum(beats);
}

std::string TempoSyncModel::tempo_from_others() const
{
    const auto given = engine_.tempo_sync().given();
    if (!on() || !given) {
        return {};
    }
    char text[64];
    (void)std::snprintf(text, sizeof text, "One of the others changed the tempo to %.2f",
                        given->tempo.bpm());
    return text;
}

bool TempoSyncModel::held() const
{
    return on() && engine_.transport().state().tempo_held;
}

void TempoSyncModel::release()
{
    engine_.transport().release_tempo();
}

std::string TempoSyncModel::follow(std::uint64_t latency)
{
    if (!on()) {
        return {};
    }
    if (engine_.follows_clock()) {
        engine_.tempo_sync().switch_off();
        return "Tempo sync is off: a clock is followed now.";
    }
    if (const std::uint32_t rate = engine_.device_rate(); rate > 0) {
        engine_.tempo_sync().set_latency(
            static_cast<double>(latency + engine_.compensated_latency()) / rate);
    }
    return {};
}

} // namespace evenflow::app
