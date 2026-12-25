// SPDX-License-Identifier: AGPL-3.0-or-later

// Plays the oscillator of a modular synthesizer: test_oscillator <pitch port> <sound port>.
// A JACK client that follows the voltage on the first at almost 1 V per octave, and sends
// what that sounds like to the second. It joins itself to them, and again if they were gone.
// With `cable <from> <to>` it is but a cable: it sends on what it hears.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <numbers>
#include <string_view>
#include <thread>

#include <jack/jack.h>

namespace {

// Out of tune by this at 0 V, and by 1 % more with each octave away from there.
constexpr double hz_at_0_volts = 261.625'565 * 1.007; // C4, 12 cents too high
constexpr double octaves_per_volt = 1.01;
constexpr double volts_of_full_scale = 10.0;

struct Oscillator {
    bool cable = false;
    jack_port_t* pitch = nullptr;
    jack_port_t* sound = nullptr;
    double rate = 48'000.0;
    double phase = 0.0;
};

int process(jack_nframes_t frames, void* data)
{
    auto& oscillator = *static_cast<Oscillator*>(data);
    const auto* const in =
        static_cast<const float*>(jack_port_get_buffer(oscillator.pitch, frames));
    auto* const out = static_cast<float*>(jack_port_get_buffer(oscillator.sound, frames));
    if (oscillator.cable) {
        std::copy_n(in, frames, out);
        return 0;
    }
    for (jack_nframes_t n = 0; n < frames; ++n) {
        const double volts = static_cast<double>(in[n]) * volts_of_full_scale;
        oscillator.phase +=
            hz_at_0_volts * std::exp2(volts * octaves_per_volt) / oscillator.rate;
        oscillator.phase -= std::floor(oscillator.phase);
        out[n] = static_cast<float>(0.4 * std::sin(2.0 * std::numbers::pi * oscillator.phase));
    }
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    const bool cable = argc == 4 && std::string_view(argv[1]) == "cable";
    if (argc != 3 && !cable) {
        std::cerr << "usage: test_oscillator <pitch port> <sound port> | cable <from> <to>\n";
        return EXIT_FAILURE;
    }
    const std::unique_ptr<jack_client_t, decltype(&jack_client_close)> client(
        jack_client_open("oscillator", JackNoStartServer, nullptr), &jack_client_close);
    if (!client) {
        std::cerr << "no JACK server\n";
        return EXIT_FAILURE;
    }
    Oscillator oscillator;
    oscillator.cable = cable;
    const char* const from = argv[cable ? 2 : 1];
    const char* const to = argv[cable ? 3 : 2];
    oscillator.rate = jack_get_sample_rate(client.get());
    oscillator.pitch = jack_port_register(client.get(), "1 V per octave",
                                          JACK_DEFAULT_AUDIO_TYPE, JackPortIsInput, 0);
    oscillator.sound = jack_port_register(client.get(), "Out", JACK_DEFAULT_AUDIO_TYPE,
                                          JackPortIsOutput, 0);
    if (oscillator.pitch == nullptr || oscillator.sound == nullptr
        || jack_set_process_callback(client.get(), process, &oscillator) != 0
        || jack_activate(client.get()) != 0) {
        std::cerr << "could not start\n";
        return EXIT_FAILURE;
    }
    // Until the test kills it.
    for (;;) {
        if (jack_port_connected(oscillator.pitch) == 0) {
            (void)jack_connect(client.get(), from, jack_port_name(oscillator.pitch));
        }
        if (jack_port_connected(oscillator.sound) == 0) {
            (void)jack_connect(client.get(), jack_port_name(oscillator.sound), to);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}
