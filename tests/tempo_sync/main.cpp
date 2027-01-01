// SPDX-License-Identifier: AGPL-3.0-or-later

// Two Evenflows, and one with a program that has nothing but the Link library, keep time over
// the network (TEST-29, SYNC-19 to 22). For a network of its own: tests/engine/tempo_sync_test.cpp
// starts it there, so that it never joins what the computer is connected to.
//
// evenflow_tempo_sync_peers [seconds], of playing together. Says what failed and returns 1.
// evenflow_tempo_sync_peers beside <program> [argument]...: runs the program, with one that
// has nothing but the library beside it, at 97 BPM.

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/engine.hpp>

#include <ableton/Link.hpp>

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::engine;
using namespace std::chrono_literals;
using Clock = ableton::Link::Clock;

namespace {

int failures = 0;

void check(bool good, const std::string& what)
{
    std::printf("%s %s\n", good ? "ok  " : "FAIL", what.c_str());
    (void)std::fflush(stdout);
    failures += good ? 0 : 1;
}

bool wait_for(const std::function<bool()>& condition, std::chrono::milliseconds most = 10s)
{
    const auto end = std::chrono::steady_clock::now() + most;
    while (!condition()) {
        if (std::chrono::steady_clock::now() > end) {
            return false;
        }
        std::this_thread::sleep_for(5ms);
    }
    return true;
}

// Where a program's beat is at a time: what it is heard to play.
struct Heard {
    bool playing = false;
    std::chrono::microseconds at{};
    double quarters = 0.0;
    double per_second = 2.0;

    [[nodiscard]] double quarters_at(std::chrono::microseconds time) const
    {
        return quarters + static_cast<double>((time - at).count()) * 1e-6 * per_second;
    }
};

// An Evenflow with a device that asks for each block when it is due, and for the sound of it
// `latency` seconds before it is heard.
class Evenflow {
public:
    Evenflow(std::uint32_t rate, std::uint32_t frames, double latency)
        : rate_(rate), frames_(frames), latency_(latency), left_(frames), right_(frames)
    {
        engine.prepare({.sample_rate = static_cast<double>(rate), .max_block_frames = frames, .output_channels = 2});
        engine.tempo_sync().set_latency(latency);
        device_ = std::thread([this] { run(); });
    }
    ~Evenflow()
    {
        stops_.store(true);
        device_.join();
    }
    Evenflow(const Evenflow&) = delete;
    Evenflow& operator=(const Evenflow&) = delete;
    Evenflow(Evenflow&&) = delete;
    Evenflow& operator=(Evenflow&&) = delete;

    [[nodiscard]] Heard place() const
    {
        const std::scoped_lock lock(mutex_);
        return place_;
    }
    [[nodiscard]] bool playing() const { return place().playing; }
    [[nodiscard]] double tempo() const { return engine.transport().state().tempo.bpm(); }

    mutable Engine engine;

private:
    void run()
    {
        const Clock clock;
        const auto begun = clock.micros();
        for (std::int64_t block = 0; !stops_.load(); ++block) {
            const auto due = begun
                             + std::chrono::microseconds(
                                 std::llround(1e6 * static_cast<double>(block * frames_) / rate_));
            if (const auto early = due - clock.micros(); early > 0us) {
                std::this_thread::sleep_for(early);
            }
            float* const outputs[] = {left_.data(), right_.data()};
            const TransportState before = engine.transport().state();
            engine.process({.inputs = {}, .outputs = outputs, .frames = frames_});
            const TransportState after = engine.transport().state();
            const std::scoped_lock lock(mutex_);
            place_ = {.playing = before.playing && after.playing,
                      .at = due + std::chrono::microseconds(std::llround(latency_ * 1e6)),
                      .quarters = static_cast<double>(before.tick) / ticks_per_quarter_note,
                      .per_second = after.tempo.bpm() / 60.0};
        }
    }

    std::uint32_t rate_;
    std::uint32_t frames_;
    double latency_;
    std::vector<float> left_;
    std::vector<float> right_;
    mutable std::mutex mutex_;
    Heard place_;
    std::atomic<bool> stops_{false};
    std::thread device_;
};

// The most that the two are apart within a shared bar, in seconds, for so long.
double apart(const std::function<Heard()>& one, const std::function<Heard()>& other,
             double quarters_in_bar, std::chrono::milliseconds length)
{
    const Clock clock;
    double most = 0.0;
    const auto end = std::chrono::steady_clock::now() + length;
    while (std::chrono::steady_clock::now() < end) {
        const Heard a = one();
        const Heard b = other();
        if (!a.playing || !b.playing) {
            return 1.0;
        }
        const auto now = clock.micros();
        const double off =
            std::remainder(a.quarters_at(now) - b.quarters_at(now), quarters_in_bar);
        most = std::max(most, std::abs(off) / a.per_second);
        std::this_thread::sleep_for(3ms);
    }
    return most;
}

std::string milliseconds(double seconds)
{
    return std::to_string(seconds * 1'000.0) + " ms";
}

int beside(char** program)
{
    const pid_t child = fork(); // before the library has its thread
    if (child == 0) {
        (void)execv(program[0], program);
        _exit(127);
    }
    ableton::Link other(97.0);
    other.enable(true);
    int status = 0;
    (void)waitpid(child, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc > 2 && std::string(argv[1]) == "beside") {
        return beside(argv + 2);
    }
    const auto together = std::chrono::milliseconds(
        static_cast<std::int64_t>(1'000.0 * (argc > 1 ? std::atof(argv[1]) : 5.0)));

    Evenflow one(48'000, 256, 0.012);
    Evenflow two(44'100, 512, 0.047);
    TempoSync& first = one.engine.tempo_sync();
    TempoSync& second = two.engine.tempo_sync();
    one.engine.transport().set_tempo(Tempo::from_bpm(113.37));
    (void)one.engine.transport().play();
    check(wait_for([&] { return one.playing(); }), "one plays by itself");
    first.switch_on(Tempo::from_bpm(113.37), true);
    // Of two that began within half a second, either may be taken for the first.
    std::this_thread::sleep_for(2s);
    second.switch_on(Tempo{}, false);
    check(wait_for([&] { return first.others() == 1 && second.others() == 1; }),
          "they find each other");
    check(wait_for([&] { return two.tempo() == 113.37; }), "the second takes the first's tempo");
    check(one.tempo() == 113.37, "which stays");

    (void)two.engine.transport().play();
    check(wait_for([&] { return two.playing(); }), "the second plays");
    std::this_thread::sleep_for(3s); // the lines through the times of the blocks settle
    const auto place_of = [](const Evenflow& each) { return [&each] { return each.place(); }; };
    double off = apart(place_of(one), place_of(two), 1.0, together);
    check(off < 0.001, "they are at most " + milliseconds(off) + " apart");

    two.engine.transport().set_tempo(Tempo::from_bpm(97.01));
    check(wait_for([&] { return one.tempo() == 97.01; }), "a tempo goes from one to the other");
    check(first.given() && first.given()->tempo.bpm() == 97.01, "which knows of it");
    std::this_thread::sleep_for(2s);
    off = apart(place_of(one), place_of(two), 1.0, 3s);
    check(off < 0.001, "then they are at most " + milliseconds(off) + " apart");

    // Both from standing, on a bar they share.
    first.start_and_stop_together(true);
    second.start_and_stop_together(true);
    std::this_thread::sleep_for(500ms);
    (void)one.engine.transport().stop();
    check(wait_for([&] { return !one.playing() && !two.playing(); }), "Stop stops both");
    (void)one.engine.transport().locate(0);
    (void)two.engine.transport().locate(0);
    (void)two.engine.transport().play();
    check(wait_for([&] { return one.playing() && two.playing(); }), "Play starts both");
    std::this_thread::sleep_for(1s);
    off = apart(place_of(one), place_of(two), 4.0, 3s);
    check(off < 0.001, "on the same bar, at most " + milliseconds(off) + " apart");

    // The library by itself.
    ableton::Link other(60.0);
    other.enable(true);
    check(wait_for([&] { return other.numPeers() == 2 && first.others() == 2; }),
          "a program with the library alone joins them");
    std::this_thread::sleep_for(2s);
    const auto place_of_other = [&other] {
        const auto state = other.captureAppSessionState();
        const auto now = other.clock().micros();
        return Heard{.playing = true,
                     .at = now,
                     .quarters = state.beatAtTime(now, 4.0),
                     .per_second = state.tempo() / 60.0};
    };
    off = apart(place_of(one), place_of_other, 4.0, together);
    check(off < 0.001, "and is at most " + milliseconds(off) + " from them, in the bar");
    auto state = other.captureAppSessionState();
    state.setTempo(140.0, other.clock().micros());
    other.commitAppSessionState(state);
    check(wait_for([&] { return one.tempo() == 140.0 && two.tempo() == 140.0; }),
          "its tempo is theirs");

    // One that has them before it is asked for its first block.
    TempoSync late;
    late.switch_on(Tempo::from_bpm(100.0), false);
    check(wait_for([&] { return late.others() == 3; }), "one more finds them all");
    std::this_thread::sleep_for(2s);
    (void)late.hear(256, 48'000, 4 * ticks_per_quarter_note);
    check(late.given() && late.given()->tempo.bpm() == 140.0,
          "and knows with its first block that the tempo is theirs");
    late.switch_off();
    check(wait_for([&] { return first.others() == 2; }), "then it is gone");

    // Without the others each goes on.
    first.switch_off();
    check(first.others() == 0, "switched off there is nobody");
    check(wait_for([&] { return second.others() == 1; }), "and the others know");
    std::this_thread::sleep_for(200ms);
    check(one.playing() && one.tempo() == 140.0, "it plays on");
    return failures == 0 ? 0 : 1;
}
