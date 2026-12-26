// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Keyframes (TOOL-21 to TOOL-25): a kind of module (modulator.hpp).

#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::engine {

// How a channel's level gets from one keyframe to the next.
enum class KeyframeMove : std::uint8_t {
    step, // it stays until the next
    straight,
    smooth, // slow at either end
    bend,
};
inline constexpr std::array<SettingWord<KeyframeMove>, 4> keyframe_move_words{
    {{KeyframeMove::step, "step"}, {KeyframeMove::straight, "straight"},
     {KeyframeMove::smooth, "smooth"}, {KeyframeMove::bend, "bend"}}};

// Channels whose levels move together, from keyframe to keyframe as Position does.
struct Keyframes {
    static constexpr ModuleWords words{"keyframes", "Keyframes", "KEY", 'Y'};
    static constexpr double max_volts = 10.0;
    static constexpr std::size_t max_channels = 16;
    static constexpr std::size_t max_keyframes = 64;
    static constexpr double same_place = 0.001; // nearer than that it is on a keyframe

    enum Setting : std::size_t { place, channel };

    struct Channel {
        enum Setting : std::size_t { signal, amount, way, curve, count };

        std::string name{}; // none: its number
        double input = 0.0; // in volts; with nothing patched there it is as if it were 10 V
        // What its control says: heard with no keyframes, and while it is a try.
        double level = 0.0;
        KeyframeMove move = KeyframeMove::straight;
        double bend = 0.0; // from -1 to +1 (MOD-4)

        template <typename Self, typename Settings>
        static void describe(Self& channel, Settings& settings)
        {
            settings.text("name", channel.name);
            settings.number("input", channel.input, -max_volts, max_volts);
            settings.number("level", channel.level, 0.0, 1.0);
            settings.word("move", channel.move, keyframe_move_words);
            settings.number("bend", channel.bend, -1.0, 1.0);
        }

        friend bool operator==(const Channel&, const Channel&) = default;
    };

    // The levels at one place, those of channels that there are not yet among them.
    struct Keyframe {
        double position = 0.0;
        std::array<double, max_channels> levels{};

        template <typename Self, typename Settings>
        static void describe(Self& keyframe, Settings& settings)
        {
            constexpr std::array<std::string_view, max_channels> keys{
                "level_1",  "level_2",  "level_3",  "level_4",  "level_5",  "level_6",
                "level_7",  "level_8",  "level_9",  "level_10", "level_11", "level_12",
                "level_13", "level_14", "level_15", "level_16"};
            settings.number("position", keyframe.position, 0.0, 1.0);
            for (std::size_t n = 0; n < max_channels; ++n) {
                settings.number(keys[n], keyframe.levels[n], 0.0, 1.0);
            }
        }

        friend bool operator==(const Keyframe&, const Keyframe&) = default;
    };

    double position = 0.0;
    std::vector<Channel> channels = std::vector<Channel>(4); // 1 to max_channels
    bool trying = false; // the levels of the controls are heard, and not those of the keyframes
    std::vector<Keyframe> keyframes{}; // in the order of their positions, no two at one

    // What a turn of a control does (TOOL-24). Elsewhere than on a keyframe it is a try, until a
    // keyframe is made of it or Position moves on.
    void turn(std::size_t of_channel, double level);
    void move_to(double to);
    // The keyframe at that place, and the levels there.
    [[nodiscard]] std::optional<std::size_t> keyframe_at(double where) const noexcept;
    [[nodiscard]] std::array<double, max_channels> levels_at(double where) const noexcept;
    // Makes one at Position of the levels that are heard. False if there is one, or no room.
    bool add();
    // Moves one, or a copy of it, there: past others too. False if there is one, or no room.
    bool move(std::size_t keyframe, double to);
    bool copy(std::size_t keyframe, double to);
    void remove(std::size_t keyframe);

    template <typename Self, typename Settings>
    static void describe(Self& tool, Settings& settings)
    {
        settings.number("position", tool.position, 0.0, 1.0);
        settings.each("channels", tool.channels, max_channels);
        settings.flag("trying", tool.trying, false);
        settings.any("keyframes", tool.keyframes, max_keyframes);
    }

    // The channels, then Mix and the gate.
    [[nodiscard]] std::size_t mix() const noexcept { return channels.size(); }
    [[nodiscard]] std::size_t gate() const noexcept { return channels.size() + 1; }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return channels.size() + 2; }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] bool one_way(std::size_t output) const noexcept { return is_gate(output); }
    [[nodiscard]] bool is_gate(std::size_t output) const noexcept { return output == gate(); }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const Keyframes&, const Keyframes&) = default;

private:
    bool put(const Keyframe& keyframe);
};
void check_settings(const Keyframes& tool);

} // namespace evenflow::engine
