// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/control_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/project.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// What the modulation area of the detail area shows and does (LFO-1, MOD-10,
// UI-5), without widgets: the selected track's LFOs, the mapping workflow, and
// the modulation panel, which lists the selected LFO's Amounts.
//
// To map (MOD-10), the user picks a Source with start_mapping() and then clicks
// a parameter; the view of that parameter calls the click function for it
// (click_track_volume()) while mapping() is true, instead of moving it. The
// click makes an Offset of ModulationAmount::default_strength and ends the
// workflow, whether or not it mapped.
//
// Every edit goes to the Project (an unsaved change, UI-20) and to the engine
// at once, and is a step of the undo history (PRJ-30); a strength's drag, passed
// with its Gesture, is one. Strength changes reach the engine at most every
// strength_interval, as each compiles the Project; poll() hands over the last
// of a drag. Each edit returns an empty string, or a message for the user
// saying why it did nothing; none throws.
//
// UI thread only. The session and the engine must outlive it.
class ModulationModel {
public:
    using Clock = std::function<std::chrono::steady_clock::time_point()>;

    ModulationModel(ProjectSession& session, engine::Engine& engine,
                    Clock clock = [] { return std::chrono::steady_clock::now(); });

    // A track, by identity, in the Project that was open when it was made.
    struct Target {
        std::uint64_t project = 0;
        engine::TrackId track{};
        friend bool operator==(const Target&, const Target&) noexcept = default;
    };

    struct LfoView {
        engine::ModulatorId id{};
        // "LFO 1", "LFO 2", ... by its place on the track.
        std::string name;
        std::string waveform;
        double rate_hz = engine::Lfo::default_rate_hz;
    };

    // A row of the modulation panel (UI-5).
    struct AmountView {
        engine::AmountId id{};
        // Where it goes, such as "Bass: Volume".
        std::string destination;
        // -1 to +1 (MOD-2).
        double strength = 0.0;
        std::string curve;
        std::string mode;
    };

    struct View {
        // False when no track is selected.
        bool shown = false;
        Target target;
        std::string track_name;
        std::vector<LfoView> lfos;
        // The LFO the panel is for, if one of the track's is selected.
        std::optional<engine::ModulatorId> selected;
        std::vector<AmountView> amounts;
        // A Source is picked and the next parameter clicked maps it.
        bool mapping = false;
    };

    // The selected track's LFOs (of the clip's or Slot's track too), and the
    // selected one's Amounts.
    [[nodiscard]] View view() const;

    // ---- LFOs (LFO-1) -------------------------------------------------------

    // Adds a sine LFO at 1 Hz after the track's others, and selects it.
    std::string add_lfo(const Target& target);
    // Removes the LFO and its Amounts, as one step.
    std::string remove_lfo(const Target& target, engine::ModulatorId lfo);
    // Clamped to what an LFO takes.
    std::string set_lfo_rate(const Target& target, engine::ModulatorId lfo, double rate_hz,
                             Gesture gesture = {});
    // The LFO the panel lists the Amounts of.
    void select(engine::ModulatorId lfo) { selected_ = Picked{session_.generation(), lfo}; }

    // ---- Mapping (MOD-10) ---------------------------------------------------

    // Picks the LFO as the Source of the next mapping, and selects it.
    void start_mapping(engine::ModulatorId lfo);
    void cancel_mapping() noexcept { mapping_.reset(); }
    // A Source is picked and its LFO is still there.
    [[nodiscard]] bool mapping() const;
    // The click on a track's volume while mapping: an Offset from the Source
    // to it. Ends the workflow either way.
    std::string click_track_volume(engine::TrackId track);

    // ---- The panel (UI-5) ---------------------------------------------------

    // Clamped to -1 to +1.
    std::string set_strength(engine::AmountId amount, double strength, Gesture gesture = {});
    std::string remove_amount(engine::AmountId amount);
    static constexpr std::chrono::milliseconds strength_interval{50};

    // Call regularly. Hands the engine what set_strength() held back.
    void poll();

    // The controls (UI-21). A strength control's value is in percent, -100 to
    // +100; a rate control's in Hz.
    [[nodiscard]] static ControlSpec strength_control();
    [[nodiscard]] static double strength_from_control(double value) noexcept { return value / 100.0; }
    [[nodiscard]] static double control_from_strength(double strength) noexcept
    {
        return strength * 100.0;
    }
    [[nodiscard]] static ControlSpec rate_control();

private:
    struct Picked {
        std::uint64_t project = 0;
        engine::ModulatorId lfo{};
    };

    [[nodiscard]] const engine::Track* find(const Target& target) const;
    // The LFO, if it is in the open Project.
    [[nodiscard]] const engine::Lfo* lfo(const Picked& picked) const;
    // Runs `make`, which returns a message (nothing changed) or an empty
    // string, and may throw; on success hands the Project to the engine and
    // records the step `name`.
    template <class Make>
    std::string edit(std::string name, Make&& make, Gesture gesture = {});
    void hand_over();

    ProjectSession& session_;
    engine::Engine& engine_;
    Clock clock_;
    std::optional<Picked> selected_;
    std::optional<Picked> mapping_;
    std::optional<std::chrono::steady_clock::time_point> handed_over_;
    bool held_back_ = false;
};

} // namespace evenflow::app
