// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_kept_settings.hpp>
#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/cv_slopes.hpp>
#include <evenflow/engine/envelope.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace evenflow::engine {

// The envelope as a CV module (ENV-1 to ENV-7, TOOL-67). A gate starts it and lets it go. Its
// outputs are those of SlopeOutput.
class CvEnvelope final : public CvModule {
public:
    enum Input : std::size_t {
        delay, attack, hold, decay, sustain, release,
        attack_curve, decay_curve, release_curve,
        mode, loop, from_zero, velocity_amount, legato,
        gate,
        velocity, // of what starts it, in volts: 10 is the whole
        level, bias,
        inputs
    };

    explicit CvEnvelope(CvRange range);

    // The settings as its inputs have them.
    [[nodiscard]] static std::vector<double> settings_of(const Envelope& envelope,
                                                         double level = 1.0, double bias = 0.0);

    // It is through, or has not started: nothing of it is heard (VOX-7).
    [[nodiscard]] bool idle() const noexcept EVENFLOW_REALTIME { return stage_ == Stage::idle; }

    [[nodiscard]] CvPorts ports() const noexcept override;
    void prepare(double sample_rate, std::size_t /*max_frames*/) override
    {
        sample_rate_ = sample_rate;
        ended_.prepare(sample_rate);
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    enum class Stage : std::uint8_t { idle, delay, attack, hold, decay, sustain, release };

    // How long a stage lasts, in frames; one that waits for something, for ever.
    [[nodiscard]] double length(const Envelope& envelope, Stage stage) const noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] static Stage first(const Envelope& envelope) noexcept EVENFLOW_REALTIME;
    // All its stages but the one that waits, in frames.
    [[nodiscard]] double round(const Envelope& envelope) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] Stage after(const Envelope& envelope, Stage stage, bool held) const noexcept
        EVENFLOW_REALTIME;
    // Where the stage ends.
    [[nodiscard]] double end_of(const Envelope& envelope, Stage stage) const noexcept
        EVENFLOW_REALTIME;
    // The output, from 0 to 1, that many frames into the stage it is in.
    [[nodiscard]] double at(const Envelope& envelope, double frames) const noexcept
        EVENFLOW_REALTIME;
    void go_to(Stage stage) noexcept EVENFLOW_REALTIME;

    std::array<CvRange, SlopeOutput::count> ranges_;
    CvKeptSettings<Envelope> settings_{};
    double sample_rate_ = 48000.0;

    Stage stage_ = Stage::idle;
    double into_ = 0.0; // frames into the stage
    double from_ = 0.0; // where the stage started
    double peak_ = 1.0; // where the attack goes
    // It has been let go for no time at all: struck again, with Legato, it goes on.
    bool struck_ = false;
    CvPulse ended_{}; // a cycle
};

} // namespace evenflow::engine
