// SPDX-License-Identifier: AGPL-3.0-or-later

// The waveform as columns of pixels, filling in as the overview does (AUD-4,
// UI-4): no window, and no background thread, so the steps are the test's own.

#include <evenflow/app/waveform_trace.hpp>
#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/waveform_overview.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <vector>

using evenflow::app::WaveformTrace;
using evenflow::engine::AudioData;
using evenflow::engine::Peak;
using evenflow::engine::WaveformOverview;
using Columns = WaveformTrace::Columns;

namespace {

// Peak n of channel c is the single value (n + 1) + 1000 c, so every read says
// where it came from; the lowest is its negative.
Peak peak_value(std::size_t channel, std::size_t index)
{
    const auto v = static_cast<float>(index + 1 + 1000 * channel);
    return Peak{-v, v};
}

} // namespace

TEST_CASE("Nothing is drawn before any peak is ready", "[app][AUD-4]")
{
    WaveformTrace trace;
    trace.reset(1, 100, 10);
    CHECK(trace.width() == 10);
    CHECK(trace.drawn() == 0);
    CHECK_FALSE(trace.complete());
    CHECK_FALSE(trace.update(0, peak_value));
}

TEST_CASE("A column holds the extremes of the peaks it stands for", "[app][AUD-4]")
{
    WaveformTrace trace;
    trace.reset(1, 100, 10); // ten peaks to a column
    const auto changed = trace.update(100, peak_value);
    REQUIRE(changed);
    CHECK(*changed == Columns{0, 10});
    CHECK(trace.drawn() == 10);
    CHECK(trace.complete());
    CHECK(trace.columns()[0] == Peak{-10.0f, 10.0f});
    CHECK(trace.columns()[9] == Peak{-100.0f, 100.0f});

    // Nothing new: nothing changed.
    CHECK_FALSE(trace.update(100, peak_value));
}

TEST_CASE("A column takes the lowest and highest of every channel", "[app][AUD-4]")
{
    WaveformTrace trace;
    trace.reset(2, 20, 2);
    (void)trace.update(20, [](std::size_t channel, std::size_t index) {
        // Left runs positive, right negative: together they fill the column.
        const auto v = static_cast<float>(index + 1);
        return channel == 0 ? Peak{0.0f, v} : Peak{-v, 0.0f};
    });
    CHECK(trace.columns()[0] == Peak{-10.0f, 10.0f});
    CHECK(trace.columns()[1] == Peak{-20.0f, 20.0f});
}

TEST_CASE("As the overview fills in only the columns that changed are reported", "[app][AUD-4]")
{
    WaveformTrace trace;
    trace.reset(1, 100, 10);

    // 25 of 100 peaks: columns 0 and 1 are whole, column 2 has half its peaks.
    auto changed = trace.update(25, peak_value);
    REQUIRE(changed);
    CHECK(*changed == Columns{0, 3});
    CHECK(trace.drawn() == 3);
    CHECK(trace.columns()[1] == Peak{-20.0f, 20.0f});
    CHECK(trace.columns()[2] == Peak{-25.0f, 25.0f}); // so far
    CHECK_FALSE(trace.complete());

    // 55: the half-filled column 2 is read again and finishes; 3 and 4 are
    // whole; 5 is half. Columns 0 and 1 are not touched.
    changed = trace.update(55, peak_value);
    REQUIRE(changed);
    CHECK(*changed == Columns{2, 6});
    CHECK(trace.columns()[2] == Peak{-30.0f, 30.0f});
    CHECK(trace.columns()[5] == Peak{-55.0f, 55.0f});

    // Whole columns at a boundary leave no half-filled one behind.
    changed = trace.update(60, peak_value);
    REQUIRE(changed);
    CHECK(*changed == Columns{5, 6});
    changed = trace.update(100, peak_value);
    REQUIRE(changed);
    CHECK(*changed == Columns{6, 10});
    CHECK(trace.complete());
}

TEST_CASE("Peaks already read are not read again", "[app][AUD-4]")
{
    WaveformTrace trace;
    trace.reset(1, 100, 10);
    std::size_t reads = 0;
    const auto counting = [&reads](std::size_t channel, std::size_t index) {
        ++reads;
        return peak_value(channel, index);
    };
    (void)trace.update(50, counting);
    CHECK(reads == 50);
    reads = 0;
    (void)trace.update(100, counting);
    CHECK(reads == 50); // the second half; column 4 ended at a whole column
}

TEST_CASE("A file with fewer peaks than columns gives each column a peak", "[app][AUD-4]")
{
    WaveformTrace trace;
    trace.reset(1, 3, 12);
    const auto changed = trace.update(3, peak_value);
    REQUIRE(changed);
    CHECK(*changed == Columns{0, 12});
    for (std::size_t column = 0; column < 12; ++column) {
        CHECK(trace.columns()[column] == peak_value(0, column * 3 / 12));
    }
}

TEST_CASE("An empty overview or no width draws nothing", "[app][AUD-4]")
{
    WaveformTrace trace;
    trace.reset(1, 0, 10);
    CHECK(trace.width() == 10);
    CHECK_FALSE(trace.update(0, peak_value));
    CHECK_FALSE(trace.complete());
    trace.reset(1, 10, 0);
    CHECK_FALSE(trace.update(10, peak_value));
}

TEST_CASE("A trace follows a real overview, and starts over for another", "[app][AUD-4]")
{
    std::vector<float> samples(1000);
    for (std::size_t n = 0; n < samples.size(); ++n) {
        samples[n] = static_cast<float>(n) / 1000.0f;
    }
    const AudioData audio(44100, {samples});
    WaveformOverview overview(1, audio.frames());
    WaveformTrace trace;
    trace.reset(1, overview.peak_count(), 4);
    CHECK_FALSE(trace.update(overview)); // nothing ready yet
    overview.compute(audio);
    REQUIRE(trace.update(overview));
    CHECK(trace.complete());
    CHECK(trace.columns()[0].min == 0.0f);
    CHECK(trace.columns()[3].max == 0.999f);

    // An overview of another shape: the trace is for that one now.
    WaveformOverview other(1, 600);
    other.compute(AudioData(44100, {std::vector<float>(600, 0.5f)}));
    const auto changed = trace.update(other);
    REQUIRE(changed);
    CHECK(trace.width() == 4);
    CHECK(trace.columns()[0] == Peak{0.5f, 0.5f});
}

TEST_CASE("A part of the file is drawn across the whole width", "[app][AUD-4][UI-171]")
{
    WaveformTrace trace;
    trace.reset(1, 100, 10, 0.5, 0.7); // two peaks to a column
    CHECK(trace.shows(0.5, 0.7));
    CHECK_FALSE(trace.shows(0.0, 1.0));
    CHECK_FALSE(trace.update(50, peak_value)); // none of them is ready
    const auto changed = trace.update(60, peak_value);
    REQUIRE(changed);
    CHECK(*changed == WaveformTrace::Columns{0, 5});
    REQUIRE(trace.update(100, peak_value));
    REQUIRE(trace.drawn() == 10);
    CHECK(trace.first_peak(0) == 50);
    CHECK(trace.end_peak(9) <= 71);
    CHECK(trace.columns()[3].max == std::max(peak_value(0, 56).max, peak_value(0, 57).max));

    // Nearer than one peak to a column: each is several columns wide.
    trace.reset(1, 100, 40, 0.9, 1.0);
    REQUIRE(trace.update(100, peak_value));
    CHECK(trace.first_peak(0) == 90);
    CHECK(trace.first_peak(39) == 99);
    CHECK(trace.columns()[39] == peak_value(0, 99));
}
