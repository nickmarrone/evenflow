// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/hardware_outputs.hpp>
#include <evenflow/engine/outboard.hpp>
#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::app {

// Something in the Project, or in the browser, whose name holds what was typed (UI-77, UI-169).
struct Found {
    enum class Kind { track, scene, clip, take, device, source, outboard, place, browser };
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
    engine::PlaceId place{};
    // Of a clip on the Timeline, a take or a place: where it starts.
    std::optional<engine::Tick> position{};
    // In the browser: a BrowserModel::Section, and the key of its item there.
    std::size_t section = 0;
    std::string key{};
    friend bool operator==(const Found&, const Found&) = default;
};

// What was typed, to hold names against.
class NameMatch {
public:
    // Without the spaces around it.
    explicit NameMatch(std::string_view typed);
    [[nodiscard]] bool empty() const noexcept { return wanted_.empty(); }
    // 0 where the name begins with it, 1 where a word does, 2 anywhere; none if it is not there.
    [[nodiscard]] std::optional<int> rank(std::string_view name) const;
    // All of it, and nothing else.
    [[nodiscard]] bool is(std::string_view name) const;

private:
    std::string wanted_;
};

// What the device has, of which a Project knows the names only: for the Outboards.
struct FindHardware {
    std::span<const engine::Outboard> outboards{};
    std::span<const engine::HardwareInput> inputs{};
    std::span<const engine::HardwareOutput> outputs{};
    std::span<const engine::CvOutput> cv_outputs{};
};

// Tracks, Groups, Returns and Main, Scenes, clips, and Devices and Modulators, those in
// Stacks too, whose name holds `text`, without regard to case. A Modulator is also found by
// its tag, such as L1, and one with an automatic name by its kind, such as "envelope". Those whose name begins with it come first,
// then those with a word that does; otherwise in the order of the kinds above, each as it
// stands in the Project. An Outboard is found once for each track that hears it, by its input or
// by a Device (UI-155). Nothing for no text.
[[nodiscard]] std::vector<Found> find_in(const engine::Project& project, std::string_view text,
                                         const FindHardware& hardware = {});

// What a Device is called: as the user named it (DEV-9), or by what it is.
[[nodiscard]] std::string device_name(const engine::Device& device);
// What it is: its kind, or its plugin; a Stack is called by its name.
[[nodiscard]] std::string device_kind_name(const engine::Device& device);

} // namespace evenflow::app
