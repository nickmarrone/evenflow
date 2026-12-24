// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Drums made by the tests, whose hits are known (TEST-21).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace evenflow::test {

struct DrumHit {
    std::size_t frame = 0;
    double level_db = 0.0;  // against the loudest a hit can be
    std::size_t until = 0;  // where the last begins of those that sound together
};
struct DrumLoop {
    std::string name;
    std::uint32_t sample_rate = 48'000;
    std::vector<std::vector<float>> channels;
    // Those that sound together are one, as loud as the loudest of them.
    std::vector<DrumHit> hits;
    double bpm = 120.0;
    std::vector<double> beats{}; // the frames of the quarter notes
};

// Loops of 4 bars or 8: kicks, snares, closed and open hats, claps, toms and shakers, from
// straight to swung and played by hand, from 70 to 174 BPM, dry, in a room, and over a bass
// or a pad. The same every time and everywhere.
[[nodiscard]] std::vector<DrumLoop> drum_loops();

// Pieces of 30 s and more with a steady beat: the same drums and others, also in three and in
// triplets, at tempos that are no round numbers, some with an intro or a break without drums,
// or silence before, or played by hand.
[[nodiscard]] std::vector<DrumLoop> pieces();

// A drummer without a click, for that many bars of 4/4, whose tempo goes evenly from the one
// to the other. What is struck together strays together by up to `stray_ms`.
[[nodiscard]] DrumLoop drummer(double from_bpm, double to_bpm, int bars,
                               double stray_ms = 4.0);

} // namespace evenflow::test
