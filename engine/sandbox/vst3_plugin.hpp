// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// VST3 plugins in the Sandbox (PLG-24), hosted with the VST3 SDK's interfaces
// and its module loading.
//
// The engine drives every plugin the same way, so a VST3 plugin's parameters
// are given in a form that needs no call into the plugin to convert: a
// continuous parameter's value is its normalised one, 0 to 1; a stepped one's
// is its step, 0 to its number of steps. Notes go as note events with their
// note ids; a MIDI note on or off goes as a note with no id, and other MIDI
// messages and modulation are left out (VST3 has neither). Only the main
// buses are activated: a stereo output, a stereo input for an effect and an
// event input for an instrument.

#include "plugin_instance.hpp"

#include <filesystem>
#include <memory>
#include <string>

namespace evenflow::sandbox {

// Makes VST3 plugin instances. Each module is loaded once and kept until the
// process ends, as CLAP libraries are.
class Vst3Host {
public:
    Vst3Host();
    ~Vst3Host();
    Vst3Host(const Vst3Host&) = delete;
    Vst3Host& operator=(const Vst3Host&) = delete;

    // Creates and initialises the plugin whose class id, in 32 hexadecimal
    // digits, is `id`, from the `.vst3` bundle (or, on Windows, file) `file`:
    // its component and its controller, connected; not yet activated. Throws
    // std::runtime_error, saying why.
    std::unique_ptr<PluginInstance> create(const std::filesystem::path& file,
                                           const std::string& id);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace evenflow::sandbox
