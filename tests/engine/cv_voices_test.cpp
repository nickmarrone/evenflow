// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_envelope.hpp>
#include <evenflow/engine/cv_voices.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::size_t block = 480;

// Each voice's note into an envelope, which goes from 0 to 10 V in 10 ms and back in 20 if
// nothing else is said, and the one followed.
struct Voices {
    Envelope envelope;
    std::array<CvVoiceNote*, NoteVoices::count> notes{};
    std::array<CvEnvelope*, NoteVoices::count> envelopes{};
    CvFollowedVoice* followed = nullptr;
    std::unique_ptr<CvGraph> graph;
    NoteVoices voices{7};

    Voices() : Voices(Envelope{.attack_s = 0.01, .decay_s = 0.0, .release_s = 0.02,
                               .sustain = 1.0, .release_curve = 0.0})
    {
    }
    explicit Voices(const Envelope& shape) : envelope(shape)
    {
        graph = build();
        for (std::size_t n = 0; n < NoteVoices::count; ++n) {
            let_sleep(n, true);
        }
    }
    std::unique_ptr<CvGraph> build()
    {
        Built built;
        followed = &built.add<CvFollowedVoice>({}, cv_unipolar);
        for (std::size_t n = 0; n < NoteVoices::count; ++n) {
            notes[n] = &built.add<CvVoiceNote>({}, n);
            envelopes[n] = &built.add<CvEnvelope>(cv_inputs_of(envelope), cv_unipolar);
            built.join(1 + 2 * n, 2 + 2 * n);
            built.patch.cables.back().input = CvEnvelope::gate;
            built.join(2 + 2 * n, 0);
            built.patch.cables.back().input = n;
        }
        return built.graph(block);
    }
    // As after an edit: another graph goes on from where this one is.
    void swap_graph()
    {
        std::unique_ptr<CvGraph> next = build();
        next->take_over_from(*graph);
        graph = std::move(next);
    }
    void let_sleep(std::size_t voice, bool sleeps)
    {
        graph->sleep(1 + 2 * voice, sleeps);
        graph->sleep(2 + 2 * voice, sleeps);
    }
    // A block of what happened since voices.begin_block(); the one followed.
    std::vector<double> runs()
    {
        for (const NoteVoices::Event& event : voices.events()) {
            let_sleep(event.voice, false);
            notes[event.voice]->hear(voices.events(), voices.moved(), graph->now());
        }
        followed->hear(voices, graph->now());
        graph->run(block, graph->now());
        std::bitset<NoteVoices::count> sounding;
        for (std::size_t n = 0; n < NoteVoices::count; ++n) {
            sounding[n] = !envelopes[n]->idle();
        }
        voices.end_block(static_cast<double>(block) / 48000.0, sounding);
        for (std::size_t n = 0; n < NoteVoices::count; ++n) {
            let_sleep(n, !voices.voice(n).in_use);
        }
        std::vector<double> all(block);
        graph->read(0, 0, all);
        voices.begin_block();
        return all;
    }
    [[nodiscard]] std::vector<double> of(std::size_t module, std::size_t output = 0) const
    {
        std::vector<double> all(block);
        graph->read(module, output, all);
        return all;
    }
};

} // namespace

TEST_CASE("Each voice has its note's gate, pitch, velocity and random value from its frame",
          "[engine][cv][VOX-1][VOX-2][TOOL-3]")
{
    Voices all;
    const auto low = all.voices.note_on(1, 48, 127, 100);
    const auto high = all.voices.note_on(1, 67, 64, 200);
    all.voices.note_off(1, 48, 300);
    (void)all.runs();
    REQUIRE(low);
    REQUIRE(high);
    const std::size_t one = 1U + 2U * low->voice;
    const std::size_t other = 1U + 2U * high->voice;
    CHECK(all.of(one, CvVoiceNote::gate)[99] == 0.0);
    CHECK(all.of(one, CvVoiceNote::gate)[100] == 10.0);
    CHECK(all.of(one, CvVoiceNote::gate)[299] == 10.0);
    CHECK(all.of(one, CvVoiceNote::gate)[300] == 0.0);
    CHECK_THAT(all.of(one, CvVoiceNote::pitch)[100], WithinAbs(-1.0, 1e-12));
    CHECK_THAT(all.of(one, CvVoiceNote::velocity)[100], WithinAbs(10.0, 1e-12));
    CHECK(all.of(other, CvVoiceNote::gate)[199] == 0.0);
    CHECK(all.of(other, CvVoiceNote::gate)[479] == 10.0);
    CHECK_THAT(all.of(other, CvVoiceNote::pitch)[200], WithinAbs(7.0 / 12.0, 1e-12));
    CHECK_THAT(all.of(other, CvVoiceNote::random)[200],
               WithinAbs(5.0 * all.voices.voice(high->voice).random, 1e-12));
}

TEST_CASE("What has one value for all notes follows the most recent note to its end, and then "
          "goes back to one that is held",
          "[engine][cv][VOX-4][VOX-7]")
{
    Voices all;
    (void)all.voices.note_on(1, 60, 100, 0);
    std::vector<double> out = all.runs();
    CHECK_THAT(out[240], WithinAbs(5.0, 1e-6)); // at once, with the note
    out = all.runs();
    CHECK_THAT(out[479], WithinAbs(10.0, 1e-9));
    // Another: over to it in 5 ms.
    (void)all.voices.note_on(1, 64, 100, 100);
    out = all.runs();
    CHECK_THAT(out[99], WithinAbs(10.0, 1e-9));
    CHECK_THAT(out[100], WithinAbs(10.0, 0.05));
    CHECK_THAT(out[220], WithinAbs(0.5 * 10.0 + 2.5, 0.01));
    CHECK_THAT(out[340], WithinAbs(5.0, 1e-6));
    // What plays by it has the new one at once.
    CHECK_THAT(all.of(0, CvFollowedVoice::at_once)[99], WithinAbs(10.0, 1e-9));
    CHECK_THAT(all.of(0, CvFollowedVoice::at_once)[100], WithinAbs(0.0, 1e-9));
    CHECK_THAT(all.of(0, CvFollowedVoice::at_once)[220], WithinAbs(2.5, 0.01));
    out = all.runs();
    // It ends: down with its release, then back to the first.
    all.voices.note_off(1, 64, 0);
    out = all.runs();
    CHECK_THAT(out[240], WithinAbs(7.5, 1e-6));
    out = all.runs();
    CHECK_THAT(out[240], WithinAbs(2.5, 1e-6));
    (void)all.runs();
    out = all.runs();
    CHECK_THAT(out[479], WithinAbs(10.0, 1e-9));
    // With none it stays where it was.
    all.voices.note_off(1, 60, 0);
    for (int n = 0; n < 6; ++n) {
        out = all.runs();
    }
    CHECK_THAT(out[479], WithinAbs(0.0, 1e-9));
}

TEST_CASE("A voice that another note takes starts again on that frame", "[engine][cv][VOX-8]")
{
    Voices all;
    for (std::uint8_t n = 0; n < NoteVoices::count; ++n) {
        (void)all.voices.note_on(1, n, 100, 0);
    }
    (void)all.runs();
    (void)all.runs();
    const auto taken = all.voices.note_on(1, 100, 100, 50);
    REQUIRE(taken);
    (void)all.runs();
    const std::size_t envelope = 2U + 2U * taken->voice;
    // Struck again: from where it is, which is the top.
    CHECK_THAT(all.of(envelope)[60], WithinAbs(10.0, 1e-9));
    CHECK_THAT(all.of(envelope - 1, CvVoiceNote::pitch)[49],
               WithinAbs((static_cast<double>(taken->voice) - 60.0) / 12.0, 1e-9));
    CHECK_THAT(all.of(envelope - 1, CvVoiceNote::pitch)[50], WithinAbs(40.0 / 12.0, 1e-12));
}

TEST_CASE("What follows the most recent note is what that note's voice gives, however often and "
          "after however long it changes",
          "[engine][cv][VOX-4]")
{
    const unsigned seed = GENERATE(1U, 2U, 3U, 4U);
    CAPTURE(seed);
    std::mt19937 random(seed);
    const auto up_to = [&random](unsigned most) {
        return static_cast<unsigned>(random() % (most + 1U));
    };
    Voices all;
    std::vector<std::uint8_t> held;
    std::size_t changes = 0;
    double last = 0.0;
    for (int run = 0; run < 600; ++run) {
        CAPTURE(run);
        // Much at once, now and then so much that voices are taken; then nothing for long.
        const bool busy = run % 100 < 40;
        const unsigned notes = !busy ? (up_to(30) == 0 ? 1U : 0U) : run % 100 == 20 ? 80U : up_to(3);
        std::vector<std::uint32_t> frames(notes);
        for (std::uint32_t& frame : frames) {
            frame = up_to(static_cast<unsigned>(block) - 1U);
        }
        std::ranges::sort(frames);
        for (const std::uint32_t frame : frames) {
            if (!held.empty() && up_to(2) == 0) {
                const std::size_t which = up_to(static_cast<unsigned>(held.size()) - 1U);
                all.voices.note_off(1, held[which], frame);
                held.erase(held.begin() + static_cast<std::ptrdiff_t>(which));
            } else {
                const auto key = static_cast<std::uint8_t>(up_to(127));
                if (std::ranges::find(held, key) == held.end()) {
                    (void)all.voices.note_on(1, key, 100, frame);
                    held.push_back(key);
                }
            }
        }
        if (up_to(20) == 0) {
            all.swap_graph();
        }
        std::vector<std::optional<std::size_t>> followed(block, all.voices.followed_before());
        for (const NoteVoices::Event& event : all.voices.events()) {
            if (event.starts) {
                std::fill(followed.begin() + event.frame, followed.end(), event.voice);
                ++changes;
            }
        }
        (void)all.runs();
        const std::vector<double> out = all.of(0, CvFollowedVoice::at_once);
        std::map<std::size_t, std::vector<double>> envelopes;
        double worst = 0.0;
        for (std::size_t n = 0; n < block; ++n) {
            if (const auto voice = followed[n]) {
                auto& envelope = envelopes[*voice];
                if (envelope.empty()) {
                    envelope = all.of(2U + 2U * *voice);
                }
                last = envelope[n];
            }
            worst = std::max(worst, std::abs(out[n] - last));
        }
        REQUIRE(worst < 1e-9);
    }
    CHECK(changes > 300);
}

TEST_CASE("A voice that moved unheard for long is followed from the frame on which a note takes it",
          "[engine][cv][VOX-4][VOX-8]")
{
    // Slow enough to be moving all the time: of what it gives meanwhile not all is kept. And
    // bent, so that no piece of it goes on as the one before.
    Voices all(Envelope{.attack_s = 0.05, .decay_s = 10.0, .release_s = 0.05, .sustain = 0.1,
                        .attack_curve = 0.5, .decay_curve = 0.5});
    for (std::uint8_t key = 0; key < NoteVoices::count; ++key) {
        (void)all.voices.note_on(1, key, 100, 0);
    }
    (void)all.runs();
    for (std::uint32_t turn = 0; turn < 150; ++turn) {
        CAPTURE(turn);
        // For a different time in each turn, about as long as what is kept.
        for (std::uint32_t n = 0; n < 6 + turn % 5; ++n) {
            (void)all.runs();
        }
        const std::uint32_t frame = turn * 37 % 400;
        const auto key = static_cast<std::uint8_t>((NoteVoices::count + turn) % 128);
        const auto taken = all.voices.note_on(1, key, 100, frame);
        REQUIRE(taken);
        const std::size_t envelope = 2U + 2U * taken->voice;
        REQUIRE(all.of(envelope).back() > 1.0); // it sounds
        for (int n = 0; n < 2; ++n) {
            (void)all.runs();
            const std::vector<double> out = all.of(0, CvFollowedVoice::at_once);
            const std::vector<double> voice = all.of(envelope);
            double worst = 0.0;
            for (std::size_t at = n == 0 ? frame : 0; at < block; ++at) {
                worst = std::max(worst, std::abs(out[at] - voice[at]));
            }
            CHECK(worst < 1e-9);
        }
    }
}
