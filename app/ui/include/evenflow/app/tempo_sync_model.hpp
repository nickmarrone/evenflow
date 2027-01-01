// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::engine {
class Engine;
}

namespace evenflow::app {

class ProjectSession;

// *Tempo sync* as the window shows and works it (SYNC-19 to 23, UI-167). UI thread only.
class TempoSyncModel {
public:
    TempoSyncModel(ProjectSession& session, engine::Engine& engine);

    // Ends the following of a MIDI or CV clock in the settings.
    std::function<void()> clock_off;
    // Shows the window of it.
    std::function<void()> show_window;

    [[nodiscard]] bool on() const;
    // Returns what there is to say of it: that it took the place of a clock.
    std::string set_on(bool on);

    // "Off", "Alone", "1 other", "2 others".
    [[nodiscard]] std::string state() const;
    // The same in a sentence.
    [[nodiscard]] std::string about() const;

    [[nodiscard]] bool together() const;
    void set_together(bool together);

    // How long the shared bars are, in beats; none for the Project's bar.
    struct Quantum {
        std::optional<int> beats{};
        std::string name; // "Bar, 4 beats", "8 beats"
    };
    [[nodiscard]] std::vector<Quantum> quanta() const;
    [[nodiscard]] std::optional<int> quantum() const;
    void set_quantum(std::optional<int> beats);

    // What one of the others did to the tempo last; empty if none has. And whether it is held
    // against the Timeline's changes, until release().
    [[nodiscard]] std::string tempo_from_others() const;
    [[nodiscard]] bool held() const;
    void release();

    // Call it now and then. Returns what there is to say, mostly nothing: a clock that is
    // followed now has ended this. `latency` is that of the device, in frames.
    std::string follow(std::uint64_t latency);

private:
    ProjectSession& session_;
    engine::Engine& engine_;
};

} // namespace evenflow::app
