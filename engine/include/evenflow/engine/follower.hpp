// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The follower (FOL-1 to FOL-8): a kind of Modulator (modulator.hpp), unipolar,
// whose output is how loud a track's sound is at one of its tap points. Its
// settings, as the document holds them; it runs as a FollowerPlayer, and its delay
// is DestinationValues'.

#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/settings.hpp>
#include <evenflow/engine/tap_point.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace evenflow::engine {

// FOL-3: what it measures.
enum class FollowerDetect : std::uint8_t {
    peak, // the louder side's peak
    rms,  // over 10 ms, the louder side's
};
inline constexpr std::array<SettingWord<FollowerDetect>, 2> follower_detect_words{
    {{FollowerDetect::peak, "peak"}, {FollowerDetect::rms, "rms"}}};

// FOL-5: how what it measures becomes its output.
enum class FollowerScale : std::uint8_t {
    linear,   // 0 dBFS gives 1
    decibels, // its range gives 0 to 1
};
inline constexpr std::array<SettingWord<FollowerScale>, 2> follower_scale_words{
    {{FollowerScale::linear, "linear"}, {FollowerScale::decibels, "decibels"}}};

// FOL-6: a synced delay, from 1/64 note to 1 bar: the LFO's cycles up to that.
inline constexpr std::array<SettingWord<LfoCycle>, 19> follower_delay_words = [] {
    std::array<SettingWord<LfoCycle>, 19> words{};
    std::copy_n(lfo_cycle_words.begin(), words.size(), words.begin());
    return words;
}();

struct Follower {
    // FOL-2.
    static constexpr double min_gain_db = -24.0;
    static constexpr double max_gain_db = 48.0;
    static constexpr double min_cut_hz = 20.0;
    static constexpr double max_cut_hz = 20000.0;
    // FOL-4.
    static constexpr double max_time_s = 5.0;
    // FOL-5: the range of the Decibels scale can be set anywhere in these.
    static constexpr double min_level_db = -96.0;
    static constexpr double max_level_db = 0.0;
    // FOL-6.
    static constexpr double max_delay_s = 2.0;

    // FOL-1: the track it listens to; none for its own, or Main for one on the
    // Project. Main's own id names Main.
    std::optional<TrackId> source{};
    TapPoint tap = TapPoint::before_effects;
    // FOL-2: before it measures.
    double gain_db = 0.0;
    bool low_cut = false;
    double low_cut_hz = 100.0;
    bool high_cut = false;
    double high_cut_hz = 10000.0;
    // FOL-3.
    FollowerDetect detect = FollowerDetect::peak;
    // FOL-4: the time to get 90 % of the way to a steady level.
    double rise_s = 0.005;
    double fall_s = 0.150;
    // FOL-5: in Decibels, `floor_db` gives 0 and `ceiling_db` gives 1.
    FollowerScale scale = FollowerScale::linear;
    double floor_db = -48.0;
    double ceiling_db = 0.0;
    // FOL-6: in step with the transport, or a time of its own. Each is kept while
    // the other is used.
    bool delay_synced = false;
    double delay_s = 0.0;
    LfoCycle delay_note{.bars = 0, .note = 16};

    template <typename Self, typename Settings>
    static void describe(Self& follower, Settings& settings)
    {
        settings.track("source", follower.source);
        settings.word("tap", follower.tap, tap_point_words);
        settings.number("gain_db", follower.gain_db, min_gain_db, max_gain_db);
        settings.flag("low_cut", follower.low_cut, false);
        settings.number("low_cut_hz", follower.low_cut_hz, min_cut_hz, max_cut_hz);
        settings.flag("high_cut", follower.high_cut, false);
        settings.number("high_cut_hz", follower.high_cut_hz, min_cut_hz, max_cut_hz);
        settings.word("detect", follower.detect, follower_detect_words);
        settings.number("rise_s", follower.rise_s, 0.0, max_time_s);
        settings.number("fall_s", follower.fall_s, 0.0, max_time_s);
        settings.word("scale", follower.scale, follower_scale_words);
        settings.number("floor_db", follower.floor_db, min_level_db, max_level_db);
        settings.number("ceiling_db", follower.ceiling_db, min_level_db, max_level_db);
        settings.flag("delay_synced", follower.delay_synced, false);
        settings.number("delay_s", follower.delay_s, 0.0, max_delay_s);
        settings.word("delay_note", follower.delay_note, follower_delay_words);
    }

    friend bool operator==(const Follower&, const Follower&) = default;
};

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const Follower& follower);

// FOL-5: the output for a level, as a gain where 1 is 0 dBFS: from 0 to 1.
[[nodiscard]] double follower_scaled(const Follower& follower, double level) noexcept
    EVENFLOW_REALTIME;

} // namespace evenflow::engine
