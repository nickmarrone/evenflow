// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/envelope_player.hpp>

#include <evenflow/engine/lfo.hpp>

#include "setting_limits.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace evenflow::engine {

void check_settings(const Envelope& envelope)
{
    const detail::SettingLimits limits([](std::string_view, const std::string& message) {
        throw std::invalid_argument("Project: " + message);
    });
    Envelope::describe(envelope, limits);
}

EnvelopePlayer::EnvelopePlayer(const Envelope& envelope) noexcept : envelope_(envelope) {}

void EnvelopePlayer::start_block(const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    seconds_per_frame_ = time.seconds_per_frame;
}

void EnvelopePlayer::start(double velocity) noexcept EVENFLOW_REALTIME
{
    running_.peak = 1.0 - envelope_.velocity * (1.0 - velocity);
    running_.from = envelope_.from_zero ? 0.0 : running_.value;
    running_.stage = Stage::delay;
    running_.elapsed = 0.0;
}

void EnvelopePlayer::let_go() noexcept EVENFLOW_REALTIME
{
    if (envelope_.mode == EnvelopeMode::once || running_.stage == Stage::idle
        || running_.stage == Stage::release) {
        return;
    }
    running_.from = running_.value;
    running_.stage = Stage::release;
    running_.elapsed = 0.0;
}

double EnvelopePlayer::length(Stage stage) const noexcept EVENFLOW_REALTIME
{
    switch (stage) {
    case Stage::delay: return envelope_.delay_s;
    case Stage::attack: return envelope_.attack_s;
    case Stage::hold: return envelope_.hold_s;
    case Stage::decay: return envelope_.decay_s;
    case Stage::release: return envelope_.release_s;
    case Stage::idle:
    case Stage::sustain: break;
    }
    return std::numeric_limits<double>::infinity();
}

EnvelopePlayer::Stage EnvelopePlayer::after(Stage stage) const noexcept EVENFLOW_REALTIME
{
    switch (stage) {
    case Stage::delay: return Stage::attack;
    case Stage::attack: return Stage::hold;
    case Stage::hold: return Stage::decay;
    case Stage::decay:
        switch (envelope_.mode) {
        case EnvelopeMode::once: return Stage::release;
        case EnvelopeMode::loop:
            // A round that takes no time would never end: it waits as Held does.
            return envelope_.attack_s + envelope_.hold_s + envelope_.decay_s > 0.0
                       ? Stage::attack
                       : Stage::sustain;
        case EnvelopeMode::held: break;
        }
        return Stage::sustain;
    case Stage::release: return Stage::idle;
    case Stage::idle:
    case Stage::sustain: break;
    }
    return stage;
}

double EnvelopePlayer::end(Stage stage) const noexcept EVENFLOW_REALTIME
{
    switch (stage) {
    case Stage::attack:
    case Stage::hold: return running_.peak;
    case Stage::decay:
    case Stage::sustain: return envelope_.sustain * running_.peak;
    case Stage::release:
    case Stage::idle: return 0.0;
    case Stage::delay: break;
    }
    return running_.from;
}

double EnvelopePlayer::at(double done) const noexcept EVENFLOW_REALTIME
{
    const double from = running_.from;
    switch (running_.stage) {
    case Stage::delay: return from;
    case Stage::attack:
        return from + (running_.peak - from) * bent(done, envelope_.attack_curve);
    case Stage::hold: return running_.peak;
    case Stage::decay:
        return from + (end(Stage::decay) - from) * bent(done, envelope_.decay_curve);
    case Stage::sustain: return end(Stage::sustain);
    case Stage::release: return from * (1.0 - bent(done, envelope_.release_curve));
    case Stage::idle: break;
    }
    return 0.0;
}

void EnvelopePlayer::pass_stages() noexcept EVENFLOW_REALTIME
{
    Running& now = running_;
    // Past the end of its stage, it goes on into the next by as much: a stage that
    // takes no time is passed over.
    for (double stage_length = length(now.stage); now.elapsed >= stage_length;
         stage_length = length(now.stage)) {
        now.elapsed -= stage_length;
        now.from = end(now.stage);
        now.stage = after(now.stage);
    }
}

double EnvelopePlayer::next() noexcept EVENFLOW_REALTIME
{
    pass_stages();
    Running& now = running_;
    const double stage_length = length(now.stage);
    now.value = at(stage_length > 0.0 && stage_length < std::numeric_limits<double>::infinity()
                       ? now.elapsed / stage_length
                       : 0.0);
    if (now.stage != Stage::idle) {
        now.elapsed += seconds_per_frame_;
    }
    return now.value;
}

void EnvelopePlayer::run(std::span<double> outputs) noexcept EVENFLOW_REALTIME
{
    Running& now = running_;
    for (std::size_t n = 0; n < outputs.size();) {
        pass_stages();
        const double stage_length = length(now.stage);
        if (stage_length == std::numeric_limits<double>::infinity()) {
            // It waits. How long it has does not matter.
            now.value = at(0.0);
            std::fill(outputs.begin() + static_cast<std::ptrdiff_t>(n), outputs.end(), now.value);
            return;
        }
        const Running stage = now;
        double elapsed = now.elapsed;
        const std::size_t first = n;
        for (; n < outputs.size() && elapsed < stage_length; ++n) {
            outputs[n] = elapsed / stage_length;
            elapsed += seconds_per_frame_;
        }
        const auto frames = outputs.subspan(first, n - first);
        // As at() does it, with what stays the same worked out once.
        const auto curved = [&](double from, double by, double curve) noexcept EVENFLOW_REALTIME {
            const Bend bend(curve);
            for (double& output : frames) {
                output = from + by * bend.of(output);
            }
        };
        switch (stage.stage) {
        case Stage::attack:
            curved(stage.from, stage.peak - stage.from, envelope_.attack_curve);
            break;
        case Stage::decay:
            curved(stage.from, end(Stage::decay) - stage.from, envelope_.decay_curve);
            break;
        case Stage::release: {
            const Bend bend(envelope_.release_curve);
            for (double& output : frames) {
                output = stage.from * (1.0 - bend.of(output));
            }
            break;
        }
        case Stage::delay:
        case Stage::hold:
        case Stage::sustain:
        case Stage::idle: std::ranges::fill(frames, at(0.0)); break;
        }
        now.elapsed = elapsed;
        now.value = frames.back();
    }
}

} // namespace evenflow::engine
