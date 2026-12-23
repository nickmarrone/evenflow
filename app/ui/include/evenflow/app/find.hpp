// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::app {

// Something in the Project whose name holds what was typed (UI-77).
struct Found {
    enum class Kind { track, scene, clip, device, source };
    Kind kind = Kind::track;
    std::string name;
    std::string what;  // "Audio Track", "Clip", "Device", "Source L1"...
    std::string where{}; // the Groups it is in, its track and Scene or bar, or its track and Stacks
    // The track itself, or the one it is on: a Scene has none. main_track for Main.
    engine::TrackId track{};
    engine::ClipId clip{};
    engine::SceneId scene{};
    engine::DeviceId device{};
    engine::ModulatorId modulator{};
    // Of a clip on the Timeline: where it starts.
    std::optional<engine::Tick> position{};
    friend bool operator==(const Found&, const Found&) = default;
};

// Tracks, Groups, Returns and Main, Scenes, clips, and Devices and Modulators, those in
// Stacks too, whose name holds `text`, without regard to case. A Modulator is also found by
// its tag, such as L1, and one with an automatic name by its kind, such as "envelope". Those whose name begins with it come first,
// then those with a word that does; otherwise in the order of the kinds above, each as it
// stands in the Project. Nothing for no text.
[[nodiscard]] std::vector<Found> find_in(const engine::Project& project, std::string_view text);

// What a Device is called: by its kind, or as its plugin or its Stack is.
[[nodiscard]] std::string device_name(const engine::Device& device);

} // namespace evenflow::app
