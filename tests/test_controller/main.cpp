// SPDX-License-Identifier: AGPL-3.0-or-later

// A MIDI controller for tests (TEST-26): test_controller <input port> <step>...
// A JACK client that joins itself to the port and then does its steps: a message as three
// numbers, such as 176,64,127, or a time to wait in milliseconds, such as 500ms. After the
// last it stays, as a controller does, until the test kills it. A step such as @/a/file has it
// do the steps in that file, one to a line, and those that the test adds to it later.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>

#include <jack/jack.h>
#include <jack/midiport.h>

namespace {

struct Controller {
    jack_port_t* out = nullptr;
    // The next message as one number, the status lowest; 0 for none.
    std::atomic<std::uint32_t> next{0};
};

int process(jack_nframes_t frames, void* data)
{
    auto& controller = *static_cast<Controller*>(data);
    void* const buffer = jack_port_get_buffer(controller.out, frames);
    jack_midi_clear_buffer(buffer);
    if (const std::uint32_t message = controller.next.exchange(0); message != 0) {
        const jack_midi_data_t bytes[3] = {
            static_cast<jack_midi_data_t>(message & 0xFFU),
            static_cast<jack_midi_data_t>((message >> 8U) & 0xFFU),
            static_cast<jack_midi_data_t>((message >> 16U) & 0xFFU)};
        (void)jack_midi_event_write(buffer, 0, bytes, 3);
    }
    return 0;
}

void wait(int milliseconds)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

void take(Controller& controller, const std::string& step)
{
    if (step.ends_with("ms")) {
        wait(std::atoi(step.c_str()));
        return;
    }
    std::istringstream numbers(step);
    std::uint32_t message = 0;
    std::string number;
    for (unsigned shift = 0; shift < 24 && std::getline(numbers, number, ','); shift += 8) {
        message |= (static_cast<std::uint32_t>(std::atoi(number.c_str())) & 0xFFU) << shift;
    }
    controller.next = message;
    while (controller.next != 0) {
        wait(2);
    }
}

[[noreturn]] void follow(Controller& controller, const std::string& path)
{
    std::string rest; // of a line that is still being written
    for (std::streamoff read = 0;;) {
        std::ifstream file(path, std::ios::binary);
        file.seekg(read);
        for (char each = 0; file.get(each); ++read) {
            if (each != '\n') {
                rest += each;
                continue;
            }
            take(controller, rest);
            rest.clear();
        }
        wait(5);
    }
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::cerr << "usage: test_controller <input port> <step>...\n";
        return EXIT_FAILURE;
    }
    const std::unique_ptr<jack_client_t, decltype(&jack_client_close)> client(
        jack_client_open("controller", JackNoStartServer, nullptr), &jack_client_close);
    if (!client) {
        std::cerr << "no JACK server\n";
        return EXIT_FAILURE;
    }
    Controller controller;
    controller.out = jack_port_register(client.get(), "Out", JACK_DEFAULT_MIDI_TYPE,
                                        JackPortIsOutput, 0);
    if (controller.out == nullptr
        || jack_set_process_callback(client.get(), process, &controller) != 0
        || jack_activate(client.get()) != 0) {
        std::cerr << "could not start\n";
        return EXIT_FAILURE;
    }
    while (jack_port_connected(controller.out) == 0) {
        (void)jack_connect(client.get(), jack_port_name(controller.out), argv[1]);
        wait(50);
    }
    wait(200); // the server takes a moment until it carries the first message
    for (int n = 2; n < argc; ++n) {
        const std::string step = argv[n];
        if (step.starts_with('@')) {
            follow(controller, step.substr(1));
        }
        take(controller, step);
    }
    for (;;) {
        wait(1000);
    }
}
