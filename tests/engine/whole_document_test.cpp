// SPDX-License-Identifier: AGPL-3.0-or-later

// Whatever is edited in whatever order, nothing in the document is of something that has gone:
// what is read from its file refuses that, and is the same as what was written.

#include "reopened.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

using evenflow::test::reopened;
using namespace evenflow::engine;

namespace {

// Edits a Project at random. An edit that is refused changes nothing.
class Editing {
public:
    explicit Editing(unsigned seed) : random_(seed) {}

    [[nodiscard]] const Project& project() const { return project_; }

    void step()
    {
        try {
            edits_[below(edits_.size())]();
        } catch (const std::invalid_argument&) { // NOLINT(bugprone-empty-catch): refused
        } catch (const std::out_of_range&) {     // NOLINT(bugprone-empty-catch): refused
        }
    }

private:
    std::size_t below(std::size_t count) { return random_() % count; }

    template <class T>
    T one_of(const std::vector<T>& found)
    {
        if (found.empty()) {
            throw std::invalid_argument("there is none");
        }
        return found[below(found.size())];
    }

    TrackId track()
    {
        std::vector<TrackId> found;
        for (const Track& each : project_.tracks()) {
            found.push_back(each.id);
        }
        return one_of(found);
    }

    struct Placed {
        TrackId track;
        DeviceId device;
    };
    std::vector<Placed> devices(bool only_stacks)
    {
        std::vector<Placed> found;
        for (const Track& each : project_.tracks()) {
            for (const Device& device : each.devices) {
                if (!only_stacks || std::holds_alternative<StackDevice>(device)) {
                    found.push_back({each.id, id_of(device)});
                }
            }
        }
        return found;
    }

    // Of all Stacks that are not in others.
    std::vector<const StackDevice*> stacks()
    {
        std::vector<const StackDevice*> found;
        for (const Track& each : project_.tracks()) {
            for (const Device& device : each.devices) {
                if (const auto* const stack = std::get_if<StackDevice>(&device)) {
                    found.push_back(stack);
                }
            }
        }
        return found;
    }
    LayerId layer()
    {
        std::vector<LayerId> found;
        for (const StackDevice* const stack : stacks()) {
            for (const Layer& each : stack->layers) {
                found.push_back(each.id);
            }
        }
        return one_of(found);
    }
    MacroId macro()
    {
        std::vector<MacroId> found;
        for (const StackDevice* const stack : stacks()) {
            for (const Macro& each : stack->macros) {
                found.push_back(each.id);
            }
        }
        return one_of(found);
    }
    ModulatorId modulator()
    {
        std::vector<ModulatorId> found;
        const auto add = [&found](const std::vector<Modulator>& modulators) {
            for (const Modulator& each : modulators) {
                found.push_back(each.id);
            }
        };
        add(project_.modulators());
        for (const Track& each : project_.tracks()) {
            add(each.modulators);
        }
        for (const StackDevice* const stack : stacks()) {
            add(stack->modulators);
        }
        return one_of(found);
    }
    ModulatorOwner owner()
    {
        switch (below(3)) {
        case 0:
            return {};
        case 1:
            return track();
        default: {
            const Placed stack = one_of(devices(true));
            return stack.device;
        }
        }
    }
    AmountId amount()
    {
        std::vector<AmountId> found;
        for (const ModulationAmount& each : project_.amounts()) {
            found.push_back(each.id);
        }
        return one_of(found);
    }
    ModulationSource source()
    {
        return below(4) == 0 ? ModulationSource(macro()) : ModulationSource(modulator());
    }
    ModulationDestination destination()
    {
        switch (below(8)) {
        case 0:
            return TrackVolumeDestination{track()};
        case 1:
            return SendLevelDestination{.track = track(), .to = track()};
        case 2:
            return EffectSettingDestination{.device = one_of(devices(false)).device, .setting = 0};
        case 3:
            return ModulatorSettingDestination{.modulator = modulator(), .setting = 0};
        case 4:
            return LayerSettingDestination{.layer = layer()};
        case 5:
            return MacroDestination{macro()};
        case 6:
            return AmountDestination{amount()};
        default:
            return TrackPanDestination{track()};
        }
    }

    std::minstd_rand random_;
    Project project_{std::filesystem::temp_directory_path()}; // nothing is written there
    std::vector<std::function<void()>> edits_{
        [this] { project_.add_audio_track("Audio"); },
        [this] { project_.add_midi_track("MIDI"); },
        [this] { project_.add_return("Return"); },
        [this] { project_.group_tracks({track()}, "Group"); },
        [this] { project_.ungroup(track()); },
        [this] { project_.place_tracks({track()}, std::nullopt, std::nullopt); },
        [this] { project_.remove_track(track()); },
        [this] {
            if (project_.tracks().size() < 12) {
                project_.duplicate_track(track());
            }
        },
        [this] { project_.move_track(track(), below(6)); },
        [this] { project_.add_device(track(), EffectDevice{}); },
        [this] { project_.add_device_to_layer(layer(), EffectDevice{}); },
        [this] {
            const Placed at = one_of(devices(false));
            project_.remove_device(at.track, at.device);
        },
        [this] {
            const Placed at = one_of(devices(false));
            project_.stack_devices(at.track, at.device, at.device);
        },
        [this] {
            const Placed at = one_of(devices(true));
            project_.unstack(at.track, at.device);
        },
        [this] { project_.duplicate_stack(one_of(devices(true)).device); },
        [this] {
            const Placed at = one_of(devices(true));
            project_.add_layer(at.track, at.device);
        },
        [this] { project_.duplicate_layer(layer()); },
        [this] { project_.remove_layer(layer()); },
        [this] {
            const Placed at = one_of(devices(true));
            project_.add_macro(at.track, at.device);
        },
        [this] { project_.remove_macro(macro()); },
        [this] { project_.add_lfo(owner()); },
        [this] { project_.add_follower(owner()); },
        [this] { project_.duplicate_modulator(modulator(), true); },
        [this] { project_.move_modulator(modulator(), owner()); },
        [this] { project_.remove_modulator(modulator()); },
        [this] { project_.add_offset(source(), destination(), 0.5); },
        [this] { project_.add_offset(source(), destination(), 0.5); },
        [this] { project_.add_offset(source(), destination(), 0.5); },
        [this] { project_.remove_amount(amount()); },
        [this] { project_.set_automation(destination(), {{.tick = 0, .value = 0.5}}); },
        [this] { project_.show_in_perform(track(), destination()); },
    };
};

} // namespace

TEST_CASE("The document is whole after any edits, in any order",
          "[engine][MOD-12][MOD-23][SEND-2][PRJ-43]")
{
    const unsigned seed = GENERATE(range(1U, 21U));
    Editing editing(seed);
    for (int step = 0; step < 150; ++step) {
        editing.step();
        const std::string written = project_document(editing.project());
        INFO("seed " << seed << ", step " << step);
        REQUIRE(project_document(reopened(editing.project())) == written);
    }
}
